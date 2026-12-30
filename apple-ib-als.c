// SPDX-License-Identifier: GPL-2.0
/*
 * Apple Ambient Light Sensor Driver
 *
 * Copyright (c) 2017-2026 Ronald Tschalär
 */

/*
 * MacBookPro models with an iBridge chip (13,[23] and 14,[23]) have an
 * ambient light sensor that is exposed via one of the USB interfaces on
 * the iBridge as a standard HID light sensor. However, we cannot use the
 * existing hid-sensor-als driver, for two reasons:
 *
 * 1. The hid-sensor-als driver is part of the hid-sensor-hub which in turn
 *    is a hid driver, but you can't have more than one hid driver per hid
 *    device, which is a problem because the touch bar also needs to
 *    register as a driver for this hid device.
 *
 * 2. While the hid-sensors-als driver stores sensor readings received via
 *    interrupt in an iio buffer, reads on the sysfs
 *    .../iio:deviceX/in_illuminance_YYY attribute result in a get of the
 *    feature report; however, in the case of this sensor here the
 *    illuminance field of that report is always 0. Instead, the input
 *    report needs to be requested.
 */

#define dev_fmt(fmt) "als: " fmt

#include <linux/delay.h>
#include <linux/device.h>
#include <linux/hid.h>
#include <linux/hid-sensor-ids.h>
#include <linux/iio/buffer.h>
#include <linux/iio/iio.h>
#include <linux/iio/trigger_consumer.h>
#include <linux/iio/triggered_buffer.h>
#include <linux/iio/trigger.h>
#include <linux/math64.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/slab.h>

#include "apple-ibridge.h"

#define APPLEALS_DYN_SENS		0	/* our dynamic sensitivity */
#define APPLEALS_DEF_CHANGE_SENS	APPLEALS_DYN_SENS

struct appleals_device {
	struct appleib_device	*ib_dev;
	struct device		*log_dev;
	struct hid_device	*hid_dev;
	struct hid_report	*cfg_report;
	struct hid_field	*illum_field;
	struct iio_dev		*iio_dev;
	struct iio_trigger	*iio_trig;
	int			cur_sensitivity;
	int			cur_hysteresis;
	bool			events_enabled;
};

static struct hid_driver appleals_hid_driver;

/*
 * This is a primitive way to get a relative sensitivity, one where we get
 * notified when the value changes by a certain percentage rather than some
 * absolute value. MacOS somehow manages to configure the sensor to work this
 * way (with a 15% relative sensitivity), but I haven't been able to figure
 * out how so far. So until we do, this provides a less-than-perfect
 * simulation.
 *
 * When the brightness value is within one of the ranges, the sensitivity is
 * set to that range's sensitivity. But in order to reduce flapping when the
 * brightness is right on the border between two ranges, the ranges overlap
 * somewhat (by at least one sensitivity), and sensitivity is only changed if
 * the value leaves the current sensitivity's range.
 *
 * The values chosen for the map are somewhat arbitrary: a compromise of not
 * too many ranges (and hence changing the sensitivity) but not too small or
 * large of a percentage of the min and max values in the range (currently
 * from 7.5% to 30%, i.e. within a factor of 2 of 15%), as well as just plain
 * "this feels reasonable to me".
 */
struct appleals_sensitivity_map {
	int	sensitivity;
	int	illum_low;
	int	illum_high;
};

static const struct appleals_sensitivity_map appleals_sensitivity_map[] = {
	{   1,    0,   14 },
	{   3,   10,   40 },
	{   9,   30,  120 },
	{  27,   90,  360 },
	{  81,  270, 1080 },
	{ 243,  810, 3240 },
	{ 729, 2430, 9720 },
};

static int appleals_compute_sensitivity(int cur_illum, int cur_sens)
{
	const struct appleals_sensitivity_map *entry;
	int i;

	/* see if we're still in current range */
	for (i = 0; i < ARRAY_SIZE(appleals_sensitivity_map); i++) {
		entry = &appleals_sensitivity_map[i];

		if (entry->sensitivity == cur_sens &&
		    entry->illum_low <= cur_illum &&
		    entry->illum_high >= cur_illum)
			return cur_sens;
		else if (entry->sensitivity > cur_sens)
			break;
	}

	/* not in current range, so find new sensitivity */
	for (i = 0; i < ARRAY_SIZE(appleals_sensitivity_map); i++) {
		entry = &appleals_sensitivity_map[i];

		if (entry->illum_low <= cur_illum &&
		    entry->illum_high >= cur_illum)
			return entry->sensitivity;
	}

	/* hmm, not in table, so assume we are above highest range */
	i = ARRAY_SIZE(appleals_sensitivity_map) - 1;
	return appleals_sensitivity_map[i].sensitivity;
}

static int appleals_get_field_value_for_usage(struct hid_field *field,
					      unsigned int usage, __s32 *value)
{
	int u;

	if (!field)
		return -ENOENT;

	for (u = 0; u < field->maxusage; u++) {
		if (field->usage[u].hid == usage) {
			*value = u + field->logical_minimum;
			return 0;
		}
	}

	return -ENOENT;
}

/*
 * GET or SET a report and wait for it, so that transport errors reach the
 * caller (hid_hw_request() and hid_hw_wait() return void). Sleeps, so it must
 * not be used from the input-event path.
 */
static int appleals_sync_report(struct appleals_device *als_dev,
				struct hid_field *field, int reqtype,
				__s32 value)
{
	struct hid_device *hdev = als_dev->hid_dev;
	struct hid_report *report = field->report;
	__s32 old = 0;
	/* raw requests keep byte 0 for the report ID even if there is none */
	int skip = !report->id;
	size_t len = DIV_ROUND_UP(report->size, 8) + 1;
	u8 *buf;
	int rc;

	buf = hid_alloc_report_buf(report, GFP_KERNEL);
	if (!buf)
		return -ENOMEM;

	/* wake the device if it is autosuspended */
	rc = hid_hw_power(hdev, PM_HINT_FULLON);
	if (rc < 0)
		goto free_buf;

	if (reqtype == HID_REQ_SET_REPORT) {
		/*
		 * Store the value only now: GETs and sensor events share the
		 * report's fields, and waking the device takes a while.
		 */
		old = field->value[0];
		if (hid_set_field(field, 0, value)) {
			rc = -EINVAL;
			goto power_normal;
		}
		hid_output_report(report, buf + skip);
	}

	rc = hid_hw_raw_request(hdev, report->id, buf, len, report->type,
				reqtype);
	/* don't let the next write send a value that failed */
	if (rc < 0 && reqtype == HID_REQ_SET_REPORT && field->value[0] == value)
		field->value[0] = old;
	if (rc >= 0 && reqtype == HID_REQ_GET_REPORT) {
		int size = rc - skip;
		int tries;

		/* byte 0 alone is no data */
		rc = rc > 1 ? -EBUSY : -EIO;
		/*
		 * Store the reply in the report's fields. hid_input_report()
		 * fails instead of waiting while another report is processed.
		 */
		for (tries = 0; rc == -EBUSY && tries < 10; tries++) {
			if (tries)
				usleep_range(100, 200);
			rc = hid_input_report(hdev, report->type, buf + skip,
					      size, 0);
		}
	}

power_normal:
	hid_hw_power(hdev, PM_HINT_NORMAL);
free_buf:
	kfree(buf);

	return rc < 0 ? rc : 0;
}

static int appleals_get_field_value(struct appleals_device *als_dev,
				    struct hid_field *field, __s32 *value)
{
	int rc;

	rc = appleals_sync_report(als_dev, field, HID_REQ_GET_REPORT, 0);
	if (!rc)
		*value = field->value[0];

	return rc;
}

static int appleals_set_field_value(struct appleals_device *als_dev,
				    struct hid_field *field, __s32 value)
{
	/* hid_set_field() only range-checks signed fields */
	if (field->logical_minimum >= 0 && field->report_size < 32 &&
	    (u32)value >> field->report_size)
		return -EINVAL;

	return appleals_sync_report(als_dev, field, HID_REQ_SET_REPORT, value);
}

static int appleals_get_config(struct appleals_device *als_dev,
			       unsigned int field_usage, __s32 *value)
{
	struct hid_field *field;

	field = appleib_find_report_field(als_dev->cfg_report, field_usage);
	if (!field)
		return -EINVAL;

	return appleals_get_field_value(als_dev, field, value);
}

static int appleals_set_config(struct appleals_device *als_dev,
			       unsigned int field_usage, __s32 value)
{
	struct hid_field *field;

	field = appleib_find_report_field(als_dev->cfg_report, field_usage);
	if (!field)
		return -EINVAL;

	return appleals_set_field_value(als_dev, field, value);
}

static int appleals_set_enum_config(struct appleals_device *als_dev,
				    unsigned int field_usage,
				    unsigned int value_usage)
{
	struct hid_field *field;
	__s32 value;
	int rc;

	field = appleib_find_report_field(als_dev->cfg_report, field_usage);
	if (!field)
		return -EINVAL;

	rc = appleals_get_field_value_for_usage(field, value_usage, &value);
	if (rc)
		return rc;

	return appleals_set_field_value(als_dev, field, value);
}

static void appleals_update_dyn_sensitivity(struct appleals_device *als_dev,
					    __s32 value)
{
	struct hid_field *field;
	int new_sens;

	new_sens = appleals_compute_sensitivity(value,
						als_dev->cur_sensitivity);
	if (new_sens == als_dev->cur_sensitivity)
		return;

	field = appleib_find_report_field(als_dev->cfg_report,
		HID_USAGE_SENSOR_LIGHT_ILLUM |
		HID_USAGE_SENSOR_DATA_MOD_CHANGE_SENSITIVITY_ABS);
	if (!field || hid_set_field(field, 0, new_sens))
		return;

	/* queued, not waited for: this runs from the input-event path */
	hid_hw_request(als_dev->hid_dev, field->report, HID_REQ_SET_REPORT);
	als_dev->cur_sensitivity = new_sens;
}

static void appleals_push_new_value(struct appleals_device *als_dev,
				    __s32 value)
{
	__s32 buf[2] = { value, value };

	iio_push_to_buffers(als_dev->iio_dev, buf);

	if (als_dev->cur_hysteresis == APPLEALS_DYN_SENS)
		appleals_update_dyn_sensitivity(als_dev, value);
}

static int appleals_hid_event(struct hid_device *hdev, struct hid_field *field,
			      struct hid_usage *usage, __s32 value)
{
	struct appleals_device *als_dev =
		appleib_get_drvdata(hid_get_drvdata(hdev),
				    &appleals_hid_driver);
	int rc = 0;

	if (field != als_dev->illum_field)
		return 0;

	if ((usage->hid & HID_USAGE_PAGE) != HID_UP_SENSOR)
		return 0;

	if (usage->hid == HID_USAGE_SENSOR_LIGHT_ILLUM) {
		appleals_push_new_value(als_dev, value);
		rc = 1;
	}

	return rc;
}

static int appleals_enable_events(struct iio_trigger *trig, bool enable)
{
	struct appleals_device *als_dev = iio_trigger_get_drvdata(trig);
	__s32 value;
	int rc;

	rc = appleals_set_enum_config(als_dev, HID_USAGE_SENSOR_PROP_REPORT_STATE,
		enable ? HID_USAGE_SENSOR_PROP_REPORTING_STATE_ALL_EVENTS_ENUM :
			 HID_USAGE_SENSOR_PROP_REPORTING_STATE_NO_EVENTS_ENUM);
	if (rc) {
		if (enable)
			return rc;
		/* IIO skips its detach cleanup if disabling fails */
		dev_warn(als_dev->log_dev, "Failed to disable events: %d\n",
			 rc);
	}
	als_dev->events_enabled = enable;

	/* if the sensor was enabled, push an initial value */
	if (enable && !appleals_get_field_value(als_dev, als_dev->illum_field,
						&value))
		appleals_push_new_value(als_dev, value);

	return 0;
}

static int appleals_read_raw(struct iio_dev *iio_dev,
			     struct iio_chan_spec const *chan,
			     int *val, int *val2, long mask)
{
	struct appleals_device **priv = iio_priv(iio_dev);
	struct appleals_device *als_dev = *priv;
	__s32 value;
	int rc;

	switch (mask) {
	case IIO_CHAN_INFO_PROCESSED:
		rc = appleals_get_field_value(als_dev, als_dev->illum_field,
					      val);
		return rc ? rc : IIO_VAL_INT;

	case IIO_CHAN_INFO_SAMP_FREQ:
		rc = appleals_get_config(als_dev,
					 HID_USAGE_SENSOR_PROP_REPORT_INTERVAL,
					 &value);
		if (rc)
			return rc;
		if (value <= 0)
			return -EIO;

		/* interval is in ms, so 1e9 / ms is µHz; val in Hz, val2 in µHz */
		value = 1000000000 / value;
		*val = value / 1000000;
		*val2 = value - (*val * 1000000);

		return IIO_VAL_INT_PLUS_MICRO;

	case IIO_CHAN_INFO_HYSTERESIS:
		if (als_dev->cur_hysteresis == APPLEALS_DYN_SENS) {
			*val = als_dev->cur_hysteresis;
			return IIO_VAL_INT;
		}

		rc = appleals_get_config(als_dev,
			HID_USAGE_SENSOR_LIGHT_ILLUM |
			HID_USAGE_SENSOR_DATA_MOD_CHANGE_SENSITIVITY_ABS,
			val);
		if (!rc) {
			als_dev->cur_sensitivity = *val;
			als_dev->cur_hysteresis = *val;
		}
		return rc ? rc : IIO_VAL_INT;

	default:
		return -EINVAL;
	}
}

static int appleals_write_raw(struct iio_dev *iio_dev,
			      struct iio_chan_spec const *chan,
			      int val, int val2, long mask)
{
	struct appleals_device **priv = iio_priv(iio_dev);
	struct appleals_device *als_dev = *priv;
	__s32 illum;
	s64 freq_uhz;
	int sens;
	int old;
	int rc;

	switch (mask) {
	case IIO_CHAN_INFO_SAMP_FREQ:
		/* 1e9 / µHz gives the interval in ms */
		freq_uhz = (s64)val * 1000000 + val2;
		if (freq_uhz <= 0 || freq_uhz > 1000000000)
			return -EINVAL;
		rc = appleals_set_config(als_dev,
					 HID_USAGE_SENSOR_PROP_REPORT_INTERVAL,
					 div64_s64(1000000000LL, freq_uhz));
		return rc;

	case IIO_CHAN_INFO_HYSTERESIS:
		if (val == APPLEALS_DYN_SENS) {
			if (als_dev->cur_hysteresis != APPLEALS_DYN_SENS) {
				rc = appleals_get_field_value(als_dev,
						als_dev->illum_field, &illum);
				if (rc)
					return rc;

				sens = appleals_compute_sensitivity(illum,
						als_dev->cur_sensitivity);
				if (sens != als_dev->cur_sensitivity) {
					rc = appleals_set_config(als_dev,
						HID_USAGE_SENSOR_LIGHT_ILLUM |
						HID_USAGE_SENSOR_DATA_MOD_CHANGE_SENSITIVITY_ABS,
						sens);
					if (rc)
						return rc;
					als_dev->cur_sensitivity = sens;
				}
				als_dev->cur_hysteresis = val;
			}

			return 0;
		}

		/*
		 * Leave dynamic mode before the SET, so that sensor events
		 * can't queue a sensitivity on top of the user's value.
		 */
		old = als_dev->cur_hysteresis;
		als_dev->cur_hysteresis = val;
		rc = appleals_set_config(als_dev,
			HID_USAGE_SENSOR_LIGHT_ILLUM |
			HID_USAGE_SENSOR_DATA_MOD_CHANGE_SENSITIVITY_ABS,
			val);
		if (!rc)
			als_dev->cur_sensitivity = val;
		else
			als_dev->cur_hysteresis = old;

		return rc;

	default:
		return -EINVAL;
	}
}

static const struct iio_chan_spec appleals_channels[] = {
	{
		.type = IIO_INTENSITY,
		.modified = 1,
		.channel2 = IIO_MOD_LIGHT_BOTH,
		.info_mask_separate = BIT(IIO_CHAN_INFO_PROCESSED),
		.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SAMP_FREQ) |
			BIT(IIO_CHAN_INFO_HYSTERESIS),
		.scan_type = {
			.sign = 'u',
			.realbits = 32,
			.storagebits = 32,
		},
		.scan_index = 0,
	},
	{
		.type = IIO_LIGHT,
		.info_mask_separate = BIT(IIO_CHAN_INFO_PROCESSED),
		.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SAMP_FREQ) |
			BIT(IIO_CHAN_INFO_HYSTERESIS),
		.scan_type = {
			.sign = 'u',
			.realbits = 32,
			.storagebits = 32,
		},
		.scan_index = 1,
	}
};

static const struct iio_trigger_ops appleals_trigger_ops = {
	.set_trigger_state = &appleals_enable_events,
};

static const struct iio_info appleals_info = {
	.read_raw = &appleals_read_raw,
	.write_raw = &appleals_write_raw,
};

static void appleals_config_sensor(struct appleals_device *als_dev,
				   bool events_enabled, int sensitivity)
{
	struct hid_field *field;
	__s32 val;

	/*
	 * We're (often) in a probe here, so need to enable input processing
	 * in that case, but only in that case.
	 */
	if (appleib_needs_io_start(als_dev->ib_dev, als_dev->hid_dev))
		hid_device_io_start(als_dev->hid_dev);

	field = appleib_find_report_field(als_dev->cfg_report,
					  HID_USAGE_SENSOR_PROY_POWER_STATE);
	if (!appleals_get_field_value_for_usage(field,
			HID_USAGE_SENSOR_PROP_POWER_STATE_D0_FULL_POWER_ENUM, &val))
		hid_set_field(field, 0, val);

	field = appleib_find_report_field(als_dev->cfg_report,
					  HID_USAGE_SENSOR_PROP_REPORT_STATE);
	if (!appleals_get_field_value_for_usage(field,
		events_enabled ?
			HID_USAGE_SENSOR_PROP_REPORTING_STATE_ALL_EVENTS_ENUM :
			HID_USAGE_SENSOR_PROP_REPORTING_STATE_NO_EVENTS_ENUM, &val))
		hid_set_field(field, 0, val);

	field = appleib_find_report_field(als_dev->cfg_report,
					 HID_USAGE_SENSOR_PROP_REPORT_INTERVAL);
	if (field)
		hid_set_field(field, 0, field->logical_minimum);

	/*
	 * Set initial change sensitivity; if dynamic, enabling trigger will set
	 * it instead.
	 */
	if (sensitivity != APPLEALS_DYN_SENS) {
		field = appleib_find_report_field(als_dev->cfg_report,
			HID_USAGE_SENSOR_LIGHT_ILLUM |
			HID_USAGE_SENSOR_DATA_MOD_CHANGE_SENSITIVITY_ABS);

		if (field)
			hid_set_field(field, 0, sensitivity);
	}

	hid_hw_request(als_dev->hid_dev, als_dev->cfg_report,
		       HID_REQ_SET_REPORT);

	if (appleib_needs_io_start(als_dev->ib_dev, als_dev->hid_dev))
		hid_device_io_stop(als_dev->hid_dev);
}

static int appleals_config_iio(struct appleals_device *als_dev)
{
	struct iio_dev *iio_dev;
	struct iio_trigger *iio_trig;
	struct appleals_device **priv;
	int rc;

	iio_dev = iio_device_alloc(&als_dev->hid_dev->dev, sizeof(als_dev));
	if (!iio_dev)
		return -ENOMEM;

	priv = iio_priv(iio_dev);
	*priv = als_dev;

	iio_dev->channels = appleals_channels;
	iio_dev->num_channels = ARRAY_SIZE(appleals_channels);
	iio_dev->info = &appleals_info;
	iio_dev->name = "als";
	iio_dev->modes = INDIO_DIRECT_MODE;

	rc = iio_triggered_buffer_setup(iio_dev, &iio_pollfunc_store_time, NULL,
					NULL);
	if (rc) {
		dev_err(als_dev->log_dev,
			"Failed to set up iio triggered buffer: %d\n", rc);
		goto free_iio_dev;
	}

	iio_trig = devm_iio_trigger_alloc(&iio_dev->dev, "%s-dev", iio_dev->name);
	if (!iio_trig) {
		rc = -ENOMEM;
		goto clean_trig_buf;
	}

	/* Trigger registers before the iio device, so parent it on the HID
	 * device (as before); otherwise kobject_add fails with -ENOENT. */
	iio_trig->dev.parent = &als_dev->hid_dev->dev;
	iio_trig->ops = &appleals_trigger_ops;
	iio_trigger_set_drvdata(iio_trig, als_dev);

	rc = iio_trigger_register(iio_trig);
	if (rc) {
		dev_err(als_dev->log_dev,
			"Failed to register iio trigger: %d\n",
			rc);
		goto clean_trig_buf;
	}

	rc = iio_device_register(iio_dev);
	if (rc) {
		dev_err(als_dev->log_dev, "Failed to register iio device: %d\n",
			rc);
		goto unreg_iio_trig;
	}

	als_dev->iio_trig = iio_trig;
	als_dev->iio_dev = iio_dev;

	return 0;

unreg_iio_trig:
	iio_trigger_unregister(iio_trig);
clean_trig_buf:
	iio_triggered_buffer_cleanup(iio_dev);
free_iio_dev:
	iio_device_free(iio_dev);

	return rc;
}

static int appleals_probe(struct hid_device *hdev,
			  const struct hid_device_id *id)
{
	struct appleals_device *als_dev =
		appleib_get_drvdata(hid_get_drvdata(hdev),
				    &appleals_hid_driver);
	struct hid_field *state_field;
	struct hid_field *illum_field;

	/* find als fields and reports */
	state_field = appleib_find_hid_field(hdev, HID_USAGE_SENSOR_ALS,
					    HID_USAGE_SENSOR_PROP_REPORT_STATE);
	illum_field = appleib_find_hid_field(hdev, HID_USAGE_SENSOR_ALS,
					     HID_USAGE_SENSOR_LIGHT_ILLUM);
	if (!state_field || !illum_field)
		return -ENODEV;

	if (als_dev->hid_dev) {
		dev_warn(als_dev->log_dev,
			 "Found duplicate ambient light sensor - ignoring\n");
		return -EBUSY;
	}

	dev_dbg(als_dev->log_dev, "Found ambient light sensor\n");

	/* initialize device */
	als_dev->hid_dev = hdev;
	als_dev->cfg_report = state_field->report;
	als_dev->illum_field = illum_field;

	als_dev->cur_hysteresis = APPLEALS_DEF_CHANGE_SENS;
	als_dev->cur_sensitivity = APPLEALS_DEF_CHANGE_SENS;
	appleals_config_sensor(als_dev, false, als_dev->cur_sensitivity);

	return appleals_config_iio(als_dev);
}

static void appleals_remove(struct hid_device *hdev)
{
	struct appleals_device *als_dev =
		appleib_get_drvdata(hid_get_drvdata(hdev),
				    &appleals_hid_driver);

	iio_device_unregister(als_dev->iio_dev);

	iio_trigger_unregister(als_dev->iio_trig);

	iio_triggered_buffer_cleanup(als_dev->iio_dev);
	iio_device_free(als_dev->iio_dev);

	als_dev->hid_dev = NULL;
	als_dev->cfg_report = NULL;
	als_dev->illum_field = NULL;
}

#ifdef CONFIG_PM
static int appleals_reset_resume(struct hid_device *hdev)
{
	struct appleals_device *als_dev =
		appleib_get_drvdata(hid_get_drvdata(hdev),
				    &appleals_hid_driver);

	appleals_config_sensor(als_dev, als_dev->events_enabled,
			       als_dev->cur_sensitivity);

	return 0;
}
#endif

static struct hid_driver appleals_hid_driver = {
	.name = "apple-ib-als",
	.probe = appleals_probe,
	.remove = appleals_remove,
	.event = appleals_hid_event,
#ifdef CONFIG_PM
	.reset_resume = appleals_reset_resume,
#endif
};

static int appleals_platform_probe(struct platform_device *pdev)
{
	struct appleib_device_data *ddata = pdev->dev.platform_data;
	struct appleib_device *ib_dev;
	struct appleals_device *als_dev;
	int rc;

	if (!ddata || !ddata->ib_dev)
		return -EINVAL;
	ib_dev = ddata->ib_dev;

	als_dev = kzalloc(sizeof(*als_dev), GFP_KERNEL);
	if (!als_dev)
		return -ENOMEM;

	als_dev->ib_dev = ib_dev;
	als_dev->log_dev = ddata->log_dev;

	rc = appleib_register_hid_driver(ib_dev, &appleals_hid_driver, als_dev);
	if (rc)
		goto error;

	platform_set_drvdata(pdev, als_dev);

	return 0;

error:
	kfree(als_dev);
	return rc;
}

static void appleals_platform_remove(struct platform_device *pdev)
{
	struct appleib_device_data *ddata = pdev->dev.platform_data;
	struct appleib_device *ib_dev = ddata->ib_dev;
	struct appleals_device *als_dev = platform_get_drvdata(pdev);

	appleib_unregister_hid_driver(ib_dev, &appleals_hid_driver);
	kfree(als_dev);
}

static const struct platform_device_id appleals_platform_ids[] = {
	{ .name = PLAT_NAME_IB_ALS },
	{ }
};
MODULE_DEVICE_TABLE(platform, appleals_platform_ids);

static struct platform_driver appleals_platform_driver = {
	.id_table = appleals_platform_ids,
	.driver = {
		.name	= "apple-ib-als",
	},
	.probe = appleals_platform_probe,
	.remove = appleals_platform_remove,
};

module_platform_driver(appleals_platform_driver);

MODULE_AUTHOR("Ronald Tschalär");
MODULE_DESCRIPTION("Apple iBridge ALS driver");
MODULE_LICENSE("GPL v2");

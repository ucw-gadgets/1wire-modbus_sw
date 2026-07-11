
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/sensor.h>

#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(sht30, LOG_LEVEL_DBG);

#include "sht30.h"

static const struct device *const sht30_dev = DEVICE_DT_GET(DT_NODELABEL(sht30));

struct sht30_result sht30_result;

int sht30_fetch(void)
{
	struct sensor_value temp, hum;
	int ret;

	if (!device_is_ready(sht30_dev)) {
		LOG_ERR("SHT30 device not ready");
		return -ENODEV;
	}

	ret = sensor_sample_fetch(sht30_dev);
	if (ret < 0) {
		LOG_ERR("Failed to fetch sample from SHT30");
		return ret;
	}

	ret = sensor_channel_get(sht30_dev, SENSOR_CHAN_AMBIENT_TEMP, &temp);
	if (ret < 0) {
		LOG_ERR("Failed to get temperature from SHT30");
		return ret;
	}

	ret = sensor_channel_get(sht30_dev, SENSOR_CHAN_HUMIDITY, &hum);
	if (ret < 0) {
		LOG_ERR("Failed to get humidity from SHT30");
		return ret;
	}

	sht30_result.temperature_centi = sensor_value_to_centi(&temp);
	sht30_result.humidity_centi = sensor_value_to_centi(&hum);
	sht30_result.timestamp = k_uptime_seconds();

	LOG_INF("SHT30 temperature: %d cC, humidity: %u c%%RH",
			sht30_result.temperature_centi, sht30_result.humidity_centi);

	return 0;
}

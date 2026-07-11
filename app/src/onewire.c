
#include <zephyr/drivers/sensor/w1_sensor.h>
#include <zephyr/drivers/w1.h>
#include <zephyr/device.h>

#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(onewire, LOG_LEVEL_DBG);

#include "onewire.h"

const struct device const * dev_ds18b20_0 = DEVICE_DT_GET(DT_NODELABEL(ds18b20_0));
//const struct device const * dev_ds18b20_1 = DEVICE_DT_GET(DT_NODELABEL(ds18b20_1));
const struct device const * dev_ds18b20_2 = DEVICE_DT_GET(DT_NODELABEL(ds18b20_2));
 
const struct device *ow1 = DEVICE_DT_GET(DT_NODELABEL(w1_1));
const struct device *ow2 = DEVICE_DT_GET(DT_NODELABEL(w1_2));

K_MSGQ_DEFINE(ds18b20_msgq, sizeof(struct ds18b20_result), 10, 1);

struct ds18b20_sensor collected_sensors_onewire[] = {
	{
		.dev = DEVICE_DT_GET(DT_NODELABEL(ds18b20_0)),
		.valid = false
	},
/*	{
		.dev = DEVICE_DT_GET(DT_NODELABEL(ds18b20_1)),
		.valid = false
	},*/
	{
		.dev = DEVICE_DT_GET(DT_NODELABEL(ds18b20_2)),
		.valid = false
	},
};

const size_t num_collected_sensors_onewire = ARRAY_SIZE(collected_sensors_onewire);

static char ds18b20_names[][17] = {
	"",
	"",
};

static const struct device *ds18b20_devices[] = {
	DEVICE_DT_GET(DT_NODELABEL(ds18b20_0)),
//	DEVICE_DT_GET(DT_NODELABEL(ds18b20_1)),
	DEVICE_DT_GET(DT_NODELABEL(ds18b20_2)),
};

int trigger_sensors(struct ds18b20_sensor *sensors, size_t num_sensors)
{
	int total_ret = 0;
	int ret = 0;

	LOG_INF("Fetching sensors");


	for (size_t i = 0; i < num_sensors; i++) {
		ret = sensor_sample_fetch(sensors[i].dev);
		if (ret < 0) {
			LOG_ERR("Failed to fetch sample from %s", sensors[i].dev->name);
			total_ret = ret;
			sensors[i].valid = false;
		} else {
			sensors[i].valid = true;
		}
	}

	for (size_t i = 0; i < num_sensors; i++) {
		if (sensors[i].valid == false) {
			continue;
		}
		struct sensor_value temp_value;
		ret = sensor_channel_get(sensors[i].dev, SENSOR_CHAN_AMBIENT_TEMP, &temp_value);
		if (ret < 0) {
			LOG_ERR("Failed to get temperature from %s", sensors[i].dev->name);
			total_ret = ret;
			sensors[i].valid = false;
		} else {
			sensors[i].temperature_centi = sensor_value_to_centi(&temp_value);
			struct ds18b20_result result = {
				.timestamp = k_uptime_seconds(),
				.id = {0},
				.temperature_centi = sensors[i].temperature_centi,
				.idx = i
			};
			memcpy(result.id, sensors[i].id, sizeof(sensors[i].id));
			k_msgq_put(&ds18b20_msgq, &result, K_NO_WAIT);
			sensors[i].valid = true;
			LOG_INF("Sensor %s temperature: %d cC, addr: %04lx %04lx %04lx %04lx",
					sensors[i].dev	->name,
					sensors[i].temperature_centi,
					result.id[0],
					result.id[1],
					result.id[2],
					result.id[3]);
		}
	}

	return total_ret;
}

static void onewire_search_callback(struct w1_rom rom, void *user_data)
{
	LOG_INF("Found thermometer");
	if (rom.family != 0x28) {
//		LOG_WRN("Found 1-wire device with unknown family %02x, skipping", rom.family);
		return;
	}

	// Find an empty slot to configure this address
	size_t i = 0;
	for (; i < ARRAY_SIZE(ds18b20_names); i++) {
		if (ds18b20_names[i][0] == '\0') {
			break;
		}
	}

	if (i == ARRAY_SIZE(ds18b20_names)) {
		LOG_ERR("Found more than %d DS18B20 sensors, skipping", ARRAY_SIZE(ds18b20_names));
		return;
	}

	// Mark the slot as occupied; the ROM itself is stored below.
	// (No hex name string: keeping printf out of the image saves >1 KB.)
	ds18b20_names[i][0] = 'x';
	ds18b20_names[i][1] = '\0';
	struct sensor_value rom_value;
	w1_rom_to_sensor_value(&rom, &rom_value);
	uint64_t rom_uint64 = w1_rom_to_uint64(&rom);
	memcpy(collected_sensors_onewire[i].id, &rom_uint64, sizeof(collected_sensors_onewire[i].id));
	LOG_INF("Sensor addr: %04lx,%04lx,%04lx,%04lx", collected_sensors_onewire[i].id[0],
			collected_sensors_onewire[i].id[1],
			collected_sensors_onewire[i].id[2],
			collected_sensors_onewire[i].id[3]);

	if (sensor_attr_set(collected_sensors_onewire[i].dev, SENSOR_CHAN_ALL,
					(enum sensor_attribute)SENSOR_ATTR_W1_ROM,
					&rom_value) < 0) {
//		LOG_ERR("Failed to set ROM for sensor %s", collected_sensors_onewire[i].dev->name);
	}
}

int prepare_rescan(void){
	// TODO: We should be able to cache the ROMs and only rescan if we 
	// fail to read from a sensor. This is needlessly slow.


	// First, we clear the currently assigned addresses
	for (size_t i = 0; i < ARRAY_SIZE(ds18b20_names); i++) {
		struct w1_rom blank_rom = W1_ROM_INIT_ZERO;
		struct sensor_value rom_value;
		w1_rom_to_sensor_value(&blank_rom, &rom_value);

		ds18b20_names[i][0] = '\0';
		sensor_attr_set(ds18b20_devices[i], SENSOR_CHAN_ALL,
						(enum sensor_attribute)SENSOR_ATTR_W1_ROM,
						&rom_value);
	}
}

int rescan_onewire(const struct device *onewire)
{
	LOG_DBG("Rescanning the 1-wire bus %s", onewire->name);
	int ret;

	// Next, we rescan the bus
	ret = w1_lock_bus(onewire);
	if (ret < 0) {
		LOG_ERR("Failed to lock the 1-wire bus");
		return ret;
	}
	ret = w1_search_rom(onewire, onewire_search_callback, NULL);
	w1_unlock_bus(onewire);

	if (ret < 0) {
		LOG_ERR("Failed to search for 1-wire devices");
		return ret;
	}

	return 0;
}

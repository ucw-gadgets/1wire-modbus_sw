/*
 * DS18B20 readout over the raw Zephyr 1-Wire (w1) API.
 *
 * Up to DS18B20_MAX_SENSORS thermometers are supported in total, spread in
 * any way over the two 1-Wire buses. The Zephyr "maxim,ds18b20" sensor
 * driver is deliberately not used: it binds every sensor to a fixed
 * devicetree node on one bus, and its sample_fetch() serialises one
 * 750 ms conversion per sensor. Here all sensors on a bus convert in
 * parallel (Skip ROM + Convert T), so one scan cycle costs a single
 * conversion wait regardless of the sensor count.
 *
 * Slot semantics (see doc/modbus-registers.md):
 *  - Every call to ds18b20_scan() rebuilds the slot table from scratch in
 *    discovery order: sensors found on bus 1 first, then bus 2, each in
 *    1-Wire search order. Slot order can therefore change when a sensor
 *    is plugged or unplugged; consumers must identify sensors by ROM.
 *  - Slots after the last found sensor are empty (rom == 0). The first
 *    empty slot means "all present sensors have been listed".
 *  - A sensor that answers the search but fails its scratchpad read keeps
 *    its slot with the last good value and timestamp carried over, so a
 *    transient CRC error does not blank the reading. The Modbus layer
 *    reports it stale once the timestamp is older than MODBUS_TEMP_MAX_AGE.
 */
#ifndef DS18B20_H
#define DS18B20_H

#include <stdint.h>
#include <stdbool.h>
#include <zephyr/device.h>

#define DS18B20_MAX_SENSORS 8

struct ds18b20_slot {
	uint64_t rom;			/* 64-bit ROM, family code in the top byte; 0 = empty */
	const struct device *bus;	/* 1-Wire bus the sensor was found on */
	uint32_t timestamp;		/* k_uptime_seconds() of the last good read; 0 = never */
	int16_t temperature_centi;	/* last good temperature in centi-degrees C */
};

/*
 * Copy slot `idx` into `out` consistently (the table is rebuilt from
 * another thread). Returns false for an out-of-range or empty slot.
 */
bool ds18b20_get_slot(size_t idx, struct ds18b20_slot *out);

/*
 * Search both buses, convert all sensors in parallel, read every scratchpad
 * and publish the new slot table. Blocks for the conversion time (750 ms at
 * 12-bit resolution) plus bus traffic. Returns the number of sensors found.
 */
int ds18b20_scan(void);

#endif /* DS18B20_H */

/*
 * DS18B20 readout over the raw Zephyr 1-Wire API. See ds18b20.h for the
 * slot semantics and the reasoning behind not using the Zephyr driver.
 *
 * One ds18b20_scan() cycle:
 *   1. Search ROM on bus 1 then bus 2; record every family-0x28 ROM in
 *      discovery order into a scratch table (at most DS18B20_MAX_SENSORS).
 *   2. For every ROM not present in the previous table, write the
 *      scratchpad once to force 12-bit resolution (power-on default of a
 *      fresh chip, but the EEPROM may have been changed).
 *   3. On each bus that has at least one sensor: Skip ROM + Convert T, so
 *      all sensors on that bus convert simultaneously. Wait 750 ms once.
 *   4. Per sensor: Match ROM + Read Scratchpad, check the CRC, store the
 *      temperature. On failure carry over the previous value for that ROM.
 *   5. Publish the scratch table as the live table under a spinlock.
 *
 * Bus-level calls are wrapped in w1_lock_bus()/w1_unlock_bus() so that one
 * logical transaction (reset + ROM command + data) is never interleaved.
 * Nothing touches the bus from inside the search callback: the search is a
 * bit-level state machine and any other traffic would corrupt it.
 */
#include <zephyr/kernel.h>
#include <zephyr/drivers/w1.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/byteorder.h>
#include <string.h>

#include "ds18b20.h"

#define DS18B20_FAMILY		0x28
#define DS18B20_CMD_CONVERT_T	0x44
#define DS18B20_CMD_WRITE_SP	0x4E
#define DS18B20_CMD_READ_SP	0xBE
#define DS18B20_SCRATCHPAD_LEN	9
#define DS18B20_CONFIG_12BIT	0x7F
#define DS18B20_CONVERT_MS	750	/* 12-bit conversion time */

static const struct device *const buses[] = {
	DEVICE_DT_GET(DT_NODELABEL(w1_1)),
	DEVICE_DT_GET(DT_NODELABEL(w1_2)),
};

/* Live table served to Modbus; scratch table being built by the scan. */
static struct ds18b20_slot live[DS18B20_MAX_SENSORS];
static struct ds18b20_slot scratch[DS18B20_MAX_SENSORS];
static struct k_spinlock live_lock;

struct search_ctx {
	const struct device *bus;
	size_t count;	/* next free index in scratch[] */
};

static void search_cb(struct w1_rom rom, void *user_data)
{
	struct search_ctx *ctx = user_data;

	if (rom.family != DS18B20_FAMILY || ctx->count >= DS18B20_MAX_SENSORS) {
		return;
	}
	scratch[ctx->count].rom = w1_rom_to_uint64(&rom);
	scratch[ctx->count].bus = ctx->bus;
	ctx->count++;
}

static const struct ds18b20_slot *find_live(uint64_t rom)
{
	for (size_t i = 0; i < DS18B20_MAX_SENSORS; i++) {
		if (live[i].rom == rom) {
			return &live[i];
		}
	}
	return NULL;
}

static void slave_config_from_rom(struct w1_slave_config *cfg, uint64_t rom)
{
	memset(cfg, 0, sizeof(*cfg));
	w1_uint64_to_rom(rom, &cfg->rom);
}

/* Match ROM + Write Scratchpad: TH, TL, config (12-bit). */
static int write_scratchpad(const struct ds18b20_slot *s)
{
	struct w1_slave_config cfg;
	const uint8_t sp[3] = { 0x7F, 0x80, DS18B20_CONFIG_12BIT };
	int ret;

	slave_config_from_rom(&cfg, s->rom);
	w1_lock_bus(s->bus);
	ret = w1_match_rom(s->bus, &cfg);
	if (ret == 0) {
		ret = w1_write_byte(s->bus, DS18B20_CMD_WRITE_SP);
	}
	if (ret == 0) {
		ret = w1_write_block(s->bus, sp, sizeof(sp));
	}
	w1_unlock_bus(s->bus);
	return ret;
}

/* Skip ROM + Convert T: every sensor on the bus starts converting. */
static int convert_all(const struct device *bus)
{
	struct w1_slave_config cfg = { 0 };
	int ret;

	w1_lock_bus(bus);
	ret = w1_skip_rom(bus, &cfg);
	if (ret == 0) {
		ret = w1_write_byte(bus, DS18B20_CMD_CONVERT_T);
	}
	w1_unlock_bus(bus);
	return ret;
}

/* Match ROM + Read Scratchpad; validates the CRC and fills *temp_centi. */
static int read_temperature(const struct ds18b20_slot *s, int16_t *temp_centi)
{
	struct w1_slave_config cfg;
	uint8_t sp[DS18B20_SCRATCHPAD_LEN];
	int ret;

	slave_config_from_rom(&cfg, s->rom);
	w1_lock_bus(s->bus);
	ret = w1_match_rom(s->bus, &cfg);
	if (ret == 0) {
		ret = w1_write_byte(s->bus, DS18B20_CMD_READ_SP);
	}
	if (ret == 0) {
		ret = w1_read_block(s->bus, sp, sizeof(sp));
	}
	w1_unlock_bus(s->bus);
	if (ret < 0) {
		return ret;
	}

	/* CRC over all 9 bytes is zero when valid; an absent sensor reads 0xFF. */
	if (sp[0] == 0xFF && sp[1] == 0xFF) {
		return -ENODEV;
	}
	if (w1_crc8(sp, sizeof(sp)) != 0) {
		return -EIO;
	}

	/* Raw value is 1/16 degC in two's complement: centi = raw * 100 / 16. */
	int16_t raw = (int16_t)sys_get_le16(sp);
	*temp_centi = (int16_t)(((int32_t)raw * 25) / 4);
	return 0;
}

bool ds18b20_get_slot(size_t idx, struct ds18b20_slot *out)
{
	k_spinlock_key_t key;

	if (idx >= DS18B20_MAX_SENSORS) {
		return false;
	}
	key = k_spin_lock(&live_lock);
	*out = live[idx];
	k_spin_unlock(&live_lock, key);
	return out->rom != 0;
}

int ds18b20_scan(void)
{
	struct search_ctx ctx = { .count = 0 };
	bool bus_has_sensor[ARRAY_SIZE(buses)] = { 0 };
	k_spinlock_key_t key;

	memset(scratch, 0, sizeof(scratch));

	/* 1. Discover, bus 1 first then bus 2. */
	for (size_t b = 0; b < ARRAY_SIZE(buses); b++) {
		size_t before = ctx.count;

		ctx.bus = buses[b];
		(void)w1_search_rom(buses[b], search_cb, &ctx);
		bus_has_sensor[b] = ctx.count > before;
	}

	/* 2. Configure newcomers; carry over previous readings for the rest. */
	for (size_t i = 0; i < ctx.count; i++) {
		const struct ds18b20_slot *prev = find_live(scratch[i].rom);

		if (prev == NULL) {
			(void)write_scratchpad(&scratch[i]);
		} else {
			scratch[i].timestamp = prev->timestamp;
			scratch[i].temperature_centi = prev->temperature_centi;
		}
	}

	/* 3. Start all conversions, one wait for everyone. */
	if (ctx.count > 0) {
		for (size_t b = 0; b < ARRAY_SIZE(buses); b++) {
			if (bus_has_sensor[b]) {
				(void)convert_all(buses[b]);
			}
		}
		k_msleep(DS18B20_CONVERT_MS);
	}

	/* 4. Read back. */
	for (size_t i = 0; i < ctx.count; i++) {
		int16_t t;

		if (read_temperature(&scratch[i], &t) == 0) {
			scratch[i].temperature_centi = t;
			scratch[i].timestamp = k_uptime_seconds();
		}
	}

	/* 5. Publish. */
	key = k_spin_lock(&live_lock);
	memcpy(live, scratch, sizeof(live));
	k_spin_unlock(&live_lock, key);

	return ctx.count;
}

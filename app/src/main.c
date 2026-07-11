/*
 * Copyright (c) 2021 Nordic Semiconductor ASA
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/logging/log.h>

#include <zephyr/drivers/gpio.h>
#include <zephyr/modbus/modbus.h>

#include <app_version.h>

#include "onewire.h"
#include "modbus_cb.h"
#include "config.h"
#include "sht30.h"
#include "adc.h"

LOG_MODULE_REGISTER(main, CONFIG_APP_LOG_LEVEL);

#define BLINK_PERIOD_MS_STEP 100U
#define BLINK_PERIOD_MS_MAX  1000U


/* 1000 msec = 1 sec */
#define SLEEP_TIME_MS   1000

/* The devicetree node identifier for the "led0" alias. */
#define LED0_NODE DT_ALIAS(led0)

/*
 * A build error on this line means your board is unsupported.
 * See the sample documentation for information on how to fix this.
 */
static const struct gpio_dt_spec led = GPIO_DT_SPEC_GET(LED0_NODE, gpios);
static const struct gpio_dt_spec rs485_rw = GPIO_DT_SPEC_GET(DT_ALIAS(rs485), gpios);


uint8_t coils_state = 0;
const static struct modbus_iface_param server_param = {
	.mode = MODBUS_MODE_RTU,
	.server = {
		.user_cb = &mbs_cbs,
		.unit_id = MODBUS_ADDR,
	},
	.serial = {
		.baud = 115200,
		.parity = UART_CFG_PARITY_NONE,
	},
};

#define MODBUS_NODE DT_COMPAT_GET_ANY_STATUS_OKAY(zephyr_modbus_serial)

static int init_modbus_server(void)
{
	const char iface_name[] = {DEVICE_DT_NAME(MODBUS_NODE)};
	int iface;

	iface = modbus_iface_get_by_name(iface_name);

	if (iface < 0) {
		LOG_ERR("Failed to get iface index for %s", iface_name);
		return iface;
	}

	return modbus_init_server(iface, server_param);
}


int main(void)
{
	int ret;
	unsigned int period_ms = BLINK_PERIOD_MS_MAX;
	const struct device *sensor, *blink;
	struct sensor_value last_val = { 0 }, val;


	bool led_state = true;

	if (!gpio_is_ready_dt(&led)) {
		return 0;
	}

	if (init_modbus_server()) {
		LOG_ERR("Modbus RTU server initialization failed");
	}

	if (init_adc()) {
		LOG_ERR("ADC initialization failed");
	}

	ret = gpio_pin_configure_dt(&led, GPIO_OUTPUT_ACTIVE);
	if (ret < 0) {
		return 0;
	}
/*
	ret = gpio_pin_configure_dt(&rs485_rw, GPIO_OUTPUT_ACTIVE);
	if (ret < 0) {
		return 0;
	}
	k_msleep(10);*/
	
//	printk("Zephyr Example Application %s\n", APP_VERSION_STRING);

	while (1) {
//		ret = gpio_pin_toggle_dt(&led);
		if (ret < 0) {
			return 0;
		}

		led_state = !led_state;
//		printf("LED state: %s\n", led_state ? "ON" : "OFF");
		prepare_rescan();
		rescan_onewire(ow1);
		rescan_onewire(ow2);
		trigger_sensors(collected_sensors_onewire, num_collected_sensors_onewire);
		sht30_fetch();
		read_adc();
		k_msleep(SLEEP_TIME_MS);
	}
	return 0;


	return 0;
}


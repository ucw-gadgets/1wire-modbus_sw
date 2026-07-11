# 1-Wire / SHT30 to Modbus RTU bridge

Zephyr-based firmware for a custom STM32G030F6 board that reads temperature
from DS18B20 1-Wire thermometers and a SHT30 temperature/humidity sensor, and
exposes the values as a Modbus RTU server on RS485.

## Hardware

- MCU: STM32G030F6P6 (TSSOP-20, 32 KB flash, 8 KB RAM), custom board
  definition in `boards/jethro/1wire_modbus/`
- Two 1-Wire buses (PA6, PA7), one DS18B20 expected per bus; buses are
  rescanned every loop, so thermometers can be hot-plugged
- SHT30 temperature/humidity sensor on I2C2 (PA11/PA12, package pins 16/17),
  address 0x44
- RS485 Modbus RTU on USART2 (PA2/PA3), driver-enable PA1, receiver-enable
  PA0; UART RX/TX is DMA-driven so 1-Wire bit-banging cannot drop characters
- User LED on PB6

## Modbus interface

Unit ID **101**, **115200 baud, 8N2**. The register map is described in
[doc/modbus-registers.md](doc/modbus-registers.md).

## Building

The project is a west workspace application. One-time setup:

```shell
mkdir workspace && cd workspace
west init -m git@github.com:ucw-gadgets/1wire-modbus_sw.git
west update
python3 -m venv .venv && source .venv/bin/activate
pip install west -r zephyr/scripts/requirements-base.txt
```

Build (from the workspace root):

```shell
west build -b 1wire_modbus 1wire-modbus_sw/app
```

Flash over SWD (ST-LINK, openocd runner):

```shell
west flash -r openocd
```

The Zephyr revision in `west.yml` tracks `main`. Note that the checked-out
Zephyr tree currently carries a local fix in `subsys/modbus/modbus_serial.c`
(the async-API Modbus server never enables UART RX at init, so it would not
receive anything). Re-apply it after `west update` until it is upstreamed.

## Debugging notes

- There is **no console**: USART2 is the Modbus line, so `CONFIG_CONSOLE`,
  `CONFIG_PRINTK` and the boot banner are disabled. Use SWD instead.
- `west debug`/GDB attach **resets the board** (`reset halt` in
  `boards/jethro/1wire_modbus/support/openocd.cfg`).
- With an ST-LINK/V2, background memory reads while the core is running
  return garbage (zeros) — halt the target before inspecting memory.
- Quick liveness check without a Modbus master: halt and read `curr_tick`
  (advances 10000/s), `collected_sensors_onewire` (DS18B20 ROMs, centi-°C
  temperatures and `valid` flags) and `sht30_result`.
- `CONFIG_STACK_SENTINEL` is enabled; a stack overflow raises a fatal error
  and halts the board (no auto-reset), preserving the crash site for GDB.

## Flash budget

The 32 KB part is nearly full (~95 % with LTO enabled). The cheap tricks are
already spent: printf is kept out of the image entirely, Modbus FP/FC08
extensions are off, and the die-temp/VREFINT ADC channels are read directly
in `app/src/adc.c` instead of building the stm32_temp/stm32_vref sensor
drivers.

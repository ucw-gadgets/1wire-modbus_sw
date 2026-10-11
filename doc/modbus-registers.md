# Modbus register map

Modbus RTU server, unit ID **101**, 115200 baud, 8 data bits, no parity,
2 stop bits. Register numbers below are the raw protocol addresses
(0-based), as configured in `app/src/config.h`.

Any access to an unmapped register, or to a sensor register whose data is
stale, returns Modbus exception 02 (illegal data address). Note that a
multi-register read fails as a whole if *any* register in the range fails —
poll only mapped, valid ranges.

## Coils (FC01 read / FC05, FC15 write)

| Address | Access | Description |
|---------|--------|-------------|
| 0 | R/W | User LED (PB6) |

## Holding registers (FC03 read / FC06, FC16 write)

| Address | Access | Description |
|---------|--------|-------------|
| 1 | R | Status, currently always 0 |
| 2 | R | Uptime in seconds (uint16, wraps every 18.2 h) |

No holding register writes are currently accepted.

Debug aid: every holding-register read toggles the user LED.

## Input registers (FC04)

### Board measurements

Sampled once per main-loop cycle from the internal ADC.

| Address | Description |
|---------|-------------|
| 5 | Input voltage in mV (47k/4k7 divider on PB7/ADC1_IN11) |
| 6 | Input current — no current sense on this board, always 0 |
| 7 | 3.3 V rail (VDDA) in mV, from calibrated VREFINT |
| 8 | MCU die temperature in °C, from calibrated sensor |

### SHT30 (temperature/humidity)

Stale (exception 02) when the last successful reading is older than 10 s.

| Address | Description |
|---------|-------------|
| 40 | Temperature in centi-°C (int16, e.g. 2754 = 27.54 °C) |
| 41 | Relative humidity in centi-%RH (uint16, 0–10000) |

### DS18B20 thermometers

Eight slots of five registers each, starting at 200 (slot *n* starts at
200 + 5·*n*). Sensors may be spread in any way over the two 1-Wire buses;
the limit of 8 is for the board as a whole.

**Slot assignment.** The buses are rescanned every main-loop cycle (about
2 s) and the slot table is rebuilt from scratch in *discovery order*: all
sensors found on bus 1 (PA6) first, then all sensors on bus 2 (PA7), each in
1-Wire search-ROM order. Slot numbers are therefore not stable: plugging or
unplugging a sensor can move the others to different slots. Always identify
a sensor by its ROM (registers +0..+3), never by slot number.

**Empty slots.** Slots after the last found sensor are empty and answer
exception 02 immediately. Hence: read slots upward from 0 and the first
exception-02 slot normally means every present sensor has been listed.

**Stale slots.** A sensor that answers the search but fails its scratchpad
read (bad CRC, bus glitch) keeps its slot and its last good value. Once that
value is older than 10 s the slot answers exception 02 even though sensors
after it may still be valid, so a strict poller should read all 8 slots.

**Measurement.** All sensors on a bus convert simultaneously (Skip ROM +
Convert T), 12-bit resolution, one 750 ms wait per cycle regardless of the
sensor count. A newly discovered sensor has its scratchpad written once to
force 12-bit resolution.

| Offset | Description |
|--------|-------------|
| +0 | ROM ID bits 63–48 (family code 0x28 in the high byte) |
| +1 | ROM ID bits 47–32 |
| +2 | ROM ID bits 31–16 |
| +3 | ROM ID bits 15–0 (CRC in the low byte) |
| +4 | Temperature in centi-°C (int16) |

| Slot | Addresses |
|------|-----------|
| 0 | 200–204 |
| 1 | 205–209 |
| 2 | 210–214 |
| 3 | 215–219 |
| 4 | 220–224 |
| 5 | 225–229 |
| 6 | 230–234 |
| 7 | 235–239 |

## Diagnostics

Function code 08 (diagnostics) is disabled to save flash
(`CONFIG_MODBUS_FC08_DIAGNOSTIC=n`).

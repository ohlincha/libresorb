# SmartPrep: the serial link

Our own description of the degasser's serial protocol, as LibreSorb uses it. Untested on the instrument so far:
it was worked out with the manufacturer's software talking to a simulator.

## Port

RS-232, 19200 baud, 8 data bits, no parity, 1 stop bit. Plain ASCII.

## Frames

The PC sends `;0` + command + `;`. The degasser answers `0` + answer + `;`. Stations are numbered 0–5 on the wire
(1–6 on screen).

## Commands

| Command | Answer / effect |
|---|---|
| `GSN` | serial number |
| `QRY` | versions |
| `STT` | status: six records, one per station: `temperature setpoint O|C heater M mode` |
| `DEG<st><n><t r s >…` | starts a degas programme on station `st`: `n` stages of temperature `t` (°C), ramp `r` (°C/min) and soak `s` (min) |
| `SKP<st>` | skips to the next stage |
| `CAN<st>` | stops the programme |
| `TMP<st><t>` | sets a temperature |
| `VAL<st>O` / `VAL<st>C` | opens or closes the station's gas valve |

The heater field of the status record: `I` idle, `D<stage>R` ramping in stage (0-based), `D<stage>S<minutes>`
soaking with the minutes left, `C` cooling.

The manufacturer's software sends `GSN`, then `QRY`, then polls `STT` about once a second.

## What LibreSorb sends

Version 0.1 is read-only on the real degasser: `GSN`, `QRY` and `STT` only (an allow-list in
`src/core/smartprep.cpp`). Heating, gas and programme commands are refused until they have been tested on the
instrument.

Since 0.8.0 the degas commands are built and logged, not sent (traffic log `"dir": "shadow"`):
`DEG<station><n>` then for each stage `<°C> <°C/min> <soak min> ` (station 0–5, n ≤ 5, a space after each number,
e.g. `;0DEG0260 10 150 120 5 45 ;`), `SKP<station>` (skip the stage), `CAN<station>` (cancel). Seen from the
manufacturer's software in a virtual machine; not yet on the real degasser.

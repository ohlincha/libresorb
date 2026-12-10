# SmartPrep: the serial link

Our own description of the degasser's serial protocol, as LibreSorb uses it. Worked out with the manufacturer's
software talking to a simulator, then checked on the degasser on 2026-12-10.

## Port

RS-232, 19200 baud, 8 data bits, no parity, 1 stop bit. Plain ASCII.

## Frames

The PC sends `;0` + command + `;`. The degasser answers `0` + answer + `;`. Stations are numbered 0–5 on the wire
(1–6 on screen).

## Commands

| Command | Answer / effect |
|---|---|
| `GSN` | serial number |
| `QRY` | versions: `Boot=…:App=…`; `App=` empty after switching on: the degasser's program is not started |
| `EXE` | starts the degasser's program (about 4 s) |
| `STT` | status: six records, one per station: `temperature setpoint O|C heater M flag` |
| `DEG<st><n><t r s >…` | starts a degas programme on station `st`: `n` stages of temperature `t` (°C), ramp `r` (°C/min) and soak `s` (min), a space after each number, e.g. `;0DEG0260 10 150 120 5 45 ;` |
| `CLR<st>` | clears the station's flag |
| `SKP<st>` | skips to the next stage |
| `CAN<st>` | stops the programme |
| `TMP<st><t>` | holds a free station at a temperature (heats); 20 °C is the set-point after a degas |
| `VAL<st>O` / `VAL<st>C` | opens or closes the station's gas valve |

Stations are 0–5 on the wire (1–6 on screen). The heater field of the status record: `I` idle, `D<stage>R` ramping in
stage (0-based), `D<stage>S<minutes>` soaking with the minutes left, `C` cooling. The flag after `M`: `0` none,
`S0 0` after `DEG` (the manufacturer's software then sends `CLR`), `K0 3` after `SKP` or `CAN`, `F1` at the end of a
programme (then `CLR`). A programme that ran to its end shows `F1` in one poll.

The manufacturer's software sends `GSN`, then `QRY` (and `EXE` if `App=` is empty), then polls `STT` about once a
second.

## What LibreSorb sends

Without *Control* (Administration ▸ Settings): `GSN`, `QRY`, `EXE` and `STT` only (an allow-list in
`src/core/smartprep.cpp`); the other commands are written to the traffic log as `"dir": "shadow"`. With *Control*:
also `DEG`, `CLR`, `SKP`, `CAN`, `TMP` and `VAL`, as the manufacturer's software sends them. A lost link never stops a
degas: it goes on in the degasser and LibreSorb follows it again when the link is back.

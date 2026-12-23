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
`S0 0` after `DEG` (the manufacturer's software then sends `CLR`), `K0 3` after `SKP` or `CAN`, `F<number>` at the end
of the heating (`F128` after a full programme, `F1` seen after a short one; then `CLR`).

## How a degas ends

Recorded on three stations on 2026-12-11 (150 °C, 20 °C/min, 120 min):

- The soak time counts from 5 °C below the stage's temperature.
- The minutes left are rounded up: `S120` stands for the first whole minute of a 120 min soak, `S1` for the last one, and
  `S0` for less than a second before the heater field becomes `C`. A poll once a second can miss `S0`.
- When the last soak is over the degasser turns the heating off by itself: set-point 20, heater field `C`, and the flag
  `F<number>` for one poll.
- While cooling, 150 °C falls to 122, 103, 88, 76 and 67 °C after 10, 20, 30, 40 and 50 min. At 61 °C, 56–58 min after
  the end of the heating, the field becomes `I`: the station is free.
- The gas valve stays open (`O`) through the cooling and after it, until `VAL<st>C`. The manufacturer's software lets the
  operator turn the gas off and on while the station cools.
- `K0 3` from an earlier `SKP` or `CAN` is not cleared by a new `DEG` and hides `S` and `F` through the whole degas. The
  manufacturer's software sends no `CLR` for it, and neither does LibreSorb. The end of the heating is therefore read
  from the heater field (`D` to `C`), not from the flag.

The manufacturer's software sends `GSN`, then `QRY` (and `EXE` if `App=` is empty), then polls `STT` about once a
second.

## What LibreSorb sends

Without *Control* (Administration ▸ Settings): `GSN`, `QRY`, `EXE` and `STT` only (an allow-list in
`src/core/smartprep.cpp`); the other commands are written to the traffic log as `"dir": "shadow"`. With *Control*:
also `DEG`, `CLR`, `SKP`, `CAN`, `TMP` and `VAL`, as the manufacturer's software sends them. A lost link never stops a
degas: it goes on in the degasser and LibreSorb follows it again when the link is back.

A degas counts as complete when the heater goes off after the last soak without a `CAN` from LibreSorb and without a `K`
flag that was not there while it heated. After a time without the link, the time passed must cover the heating that was
left; after a `SKP` that is the heating of the stages after the skipped one. From then on *Stop* sends nothing. `VAL` is
sent while a station cools or is free, never while it heats; `DEG` only to a free station (`I`).

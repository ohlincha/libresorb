# TriStar 3000: the serial link

Our own description of the analyser's serial protocol, as LibreSorb uses it. Untested on the instrument so far:
it was worked out from recorded traffic and checked against a simulator. The controller program that the PC
loads into the analyser is the manufacturer's; it is not part of LibreSorb.

## Port

RS-232, 8 data bits, no parity, 1 stop bit. LibreSorb opens the port named in Administration ▸ Settings.

## Frames

A frame is `10 02`, the body, the CRC, then `10 03`. Inside a frame every `10` byte is sent as `10 32`.

The body starts with a 16-bit word (little-endian):

| Bits | Meaning |
|---|---|
| 0–4 | NR: the number of the next frame expected from the other side |
| 5–9 | NS: this frame's number (0–30, then 0 again) |
| 10–14 | channel |
| 15 | the data are compressed |

The rest of the body is the message: a type byte, then its data. The CRC is CRC-16/XMODEM (polynomial 0x1021,
start 0) over the word and the message, sent low byte first.

Special words: `03E0` resets the link (both sides start again at frame 0); the answer is `03FF`. A frame with no
message acknowledges the frames received so far.

### Compression

A compressed message starts with the number of passes, then the data. Each pass is a byte-oriented predictor: a
flag byte says, for each of the next eight bytes, whether it is the predicted byte or a literal that follows. The
decoder stops when a literal is needed and the data are used up.

### Long messages

A message longer than 1024 bytes goes in parts: the first part has the type, the total length (32 bits) and the
first 1024 bytes; the following parts carry the rest.

## Start-up

1. Reset the link (`03E0` → `03FF`).
2. Channel 0, type `04`: the analyser answers type `05`: its state, whether the controller program is loaded, the
   BIOS version (text) and the controller program's version.
3. If the controller program is not loaded (after the analyser is switched on), the PC loads it. LibreSorb does not:
   start the manufacturer's software once to load it. When the program is loaded, the manufacturer's software does not
   load it again (seen 2026-12-10).
4. Channel 1, type `0E`: the calibration, 67 bytes (answer `65`). The bytes are the calibration file's record that
   starts 19 bytes after the last `SUBSET1024` in the file (`<serial>.CAL`, or the software's current copy
   `hardware\cal<serial>.dat`); checked identical to a recorded `0E`. LibreSorb sends it after every connect when a
   calibration file is set (Administration ▸ Settings) and *Control* is on; when *Control* is switched on or the file
   changes while connected, at the next status that shows the instrument idle (never during a run).
5. Channel 1, type `00`, polled: the status (answer `64`, 276 bytes), below.

### Whose run it is

Another program may have ended LibreSorb's run and started its own while LibreSorb was closed or the link was down.
Nothing the instrument sends names the run or the sample; the port, the method's table and the free space can be the
same. What tells runs apart, and what LibreSorb does at the first status of a run after each new link:

1. Points held that were received before the run was ever in doubt: the last one is read again (`1E`). The same pressure
   and gas dosed is the same run; others are another run (the record is closed with the points it has, nothing more is
   fetched, no `11`).
2. No such point: the start by the instrument's count (offset 108) against the start in the sample's record. The same
   within 60 s (plus 0.05 % of the time gone): the sample's own run, running or finished.
3. Another start: another run, or the PC's clock was changed in between. It cannot be decided. The points are fetched and
   saved, marked as uncertain, and `11` is not sent until the operator answers *Whose points?*. The same when one port's
   point says ours and another's, started with it, does not.

All ports of a run start together, so what is found for one port holds for the records started with it.

A reconnection repeats 1, 2 and 4. A lost link never ends a run: the analysis goes on in the instrument and its points
are fetched when the link is back.

## Status (type `64`)

| Offset | What |
|---|---|
| 100 | run state: 0 idle, 1 running, 3 terminating, 4 finished (waits for the PC's `11`, then 0) |
| 108 | u32 seconds since the last start (`10`). It goes on through suspend, skip, cancel, a restart of the PC's program and a pulled cable, and after the end and the sign-off, until the next start sets it to 0. In the recordings of 10, 11 and 21 December 2026 (11 starts) it agrees with the PC's clock at the start to within 2 s (5 s right after a link reset); over 22 h the two clocks drifted 17 s apart. Not seen: the instrument switched off and on during a run |
| 124 | u16 log count |
| 126 + 40·k | port k (0–2), 40 bytes: state (3 running, 4 finished, 0 idle, cancelled, or ended while other ports go on), phase (low nibble `E` isotherm, `C` terminating; bit `10` once P0 is measured: `12`, `1E`, `1C`), step (21–31 evacuation, 18 end of evacuation, 27 leak test). A port that ends while others go on: state 0 with phase `1C` when it finished, phase 0 when it was cancelled. At the end of the run (byte 100 = 3, then 4) every port of the run is in state 4, with phase `0C` or `1C` when the instrument ended it itself and phase 0 when it was cancelled (eight cancelled runs of 10 December 2026, three normal ends; a cancel on the isotherm not recorded) |
| 264 + 4·k | u16 points measured on port k; +2 the adsorption points |

All three ports' fields were seen in a real three-port run (11 Dec 2026): ports 3 and 2 finished before port 1.

## Read-backs (channel 1)

| PC | Answer |
|---|---|
| `1E <k> <u16 n>` | `72 <k> <u16 n>` f32 pressure (mmHg), f32 quantity dosed (cm³ STP), u16 minutes since the start, u16 (not the time, see below): point n of port k |
| `12 <u16 n>` | `66 <u16 n> <u16 a> <u16 code> <u32 time, 0.01 s>` 4 × f32: log entry n. Codes: `0F` free space, `11` cancel, `12` suspend, `13` resume, `14` skip. `a` is not yet understood. |
| `15 <k>` | `69 <k>` f32 warm free space, u16, f32 cold free space, u16 |
| `1C <k> 00 00` | `70 <k> 00 00` f32 P0 (mmHg) measured in the P0 tube, u16 (40; not understood): asked once per port when the port's status phase gains bit `10` (P0 measured: phase `12`, then `1E` on the isotherm), before its first point (real LN2 run, 11 Dec 2026: 769.82 mmHg, the value the manufacturer's report shows) |

A run can end with fewer points than its table has: the instrument passes over a target when the pressure is already beyond
it. In a real three-port run (21 December 2026, 77 targets) the ports measured 75, 77 and 76 points; the desorption dose
overshot targets close together near saturation. All ended at the last target. LibreSorb calls a run complete when the
instrument ended it itself and its last point belongs to the last target.

The two bytes after a point's minutes are not understood: 0 in the one-port run of 10 December 2026, but 47, 32, 608 and
64 in turn, the same on all ports, in the three-port run of 11 December. The minutes are the low 16 bits alone: in all 236
points recorded (8; 77, 76 and 75 on ports 1, 2 and 3) they equal the times in the manufacturer's sample files, and in
these and the 228 of LibreSorb's own run of 21 December the status's seconds since the start to the minute. LibreSorb up to 0.9.16 read all 32 bits; it corrects such times when it
opens a sample (the file itself is not rewritten).

The quantity adsorbed (cm³/g STP) is computed on the PC, as the manufacturer's software does (checked against its
files): n = (Q − P/760 · (cold + P · V · C)) / mass, with V = (cold − warm)/(1 − T/298), T the bath temperature
and C the gas's non-ideality.

## Control messages

| Bytes | Action |
|---|---|
| `0F` + script | the conditions for all ports of the run (below) |
| `10` | start |
| `1F <mask> 00` | skip the current step |
| `20 <mask> 00` | suspend |
| `21 <mask> 00` | resume |
| `22 <mask> 00` | cancel; nothing else is sent (no valve commands) |
| `11` | sign-off once the status shows 4 (finished): the run state returns to 0. LibreSorb sends it only for a run known to be its own (*Whose run it is*, above) or confirmed by the operator, once all its points are fetched and saved; again after 20 s if the status still shows 4 |

`<mask>`: 1, 2, 4 for ports 1–3. All ports of a run start together with one `0F` + `10`; no port can join a running
analysis.

### The analysis script (type `0F`)

Long messages: type, u32 total length, then the bytes in parts of 1024. The script is a list of records
`u16 op | u16 length | data`, run in order by the analyser after `10`. Little-endian; floats are 32-bit.

| op | data | what |
|---|---|---|
| `0A` | 3 × f32 | sample mass per port (g; 1.0 for unused ports) |
| `08` | 3 × u8 | port state: 3 = in analysis (start), 4 = finished (after the end) |
| `0B` | u8 port index (0–2), f32 warm, f32 cold | entered free space (the gas that fills the tube at 760 mmHg, cm³ STP), one per port |
| `0C` | u8 port index, f32 bath T (K), f32 non-ideality (1/mmHg), f32 0 | bath and gas, one per port |
| `0D` | u8 port index, f32 | P0 estimate (mmHg), one per port |
| `11` | 70 bytes: port mask (+0), rates f32 per port (+7), 50.0 (+19), unrestricted-from f32 per port (+23), time u32 s (+49), stage (+53) | evacuate |
| `18` | 28 bytes: port mask, u16 2, duration u16 per port (+4), limit f32 per port (+10; 0.15 leak, 0.025 outgas), 03, kind (1 leak, 9 outgas), `08 07 0a 00` | leak or outgas test |
| `1C` | 19 bytes | fill the P0 tube |
| `19` | 15 bytes, port index first | warm free space (helium), one per port |
| `0F` / `10` | — | raise / lower the dewar |
| `1A` | u8 port index, u16 30 | cold free space, one per port |
| `09` | — | synchronise ports |
| `1E` | 25 bytes: port mask, 1050.0 (+3), interval u16 min per port (+7), 760.0 (+13) | P0 at intervals |
| `20` | 6046 bytes: port index, f32 1050, u16 adsorption points (+10), u16 points (+12), f32 P/P0 × 1000 (+14), u16 calculation flags × 1000 (+4014), equilibration interval (u16 s, +6014), 0.995 and minimum delay (u16 s), first-dose flags and amounts × mass, relative and absolute tolerance | the isotherm, one per port |
| `7FF4` | — | end (skip and cancel continue after it) |
| `22` | 27 bytes, port mask (+ `08` with the P0 tube) at +1 | terminate |

Order, for the ports of the run: `0A 08 [0B 0C]×ports 0D×ports 11 18 1C [11 P0] 19×ports 09 0F 1A×ports 09 [10] 11
[0F] 18 1E 20×ports 09 7FF4 08 22` (the bracketed and test records as the method sets them). The per-port fields of
`11`, `18` and `1E` hold a value for each port; the slots of unused ports hold whatever was in the software's memory,
and LibreSorb writes zeros there.

Calculation flags per point: 1 BET, 2 Langmuir, 4 t-plot, 8 αs, 0x20 BJH adsorption, 0x40 BJH desorption,
0x80 Dubinin, 0x200 total pore volume. Port mask: 1, 2, 4 for ports 1–3, 8 the P0 tube, 0x10 the manifold.

Checked on 2026-12-10 against nine starts of the manufacturer's software on the instrument PC (one to three ports):
LibreSorb's script is the same byte for byte (a three-port start, 18 764 bytes) or the same apart from the unused
ports' slots. Not supported: "calculated" free space (from the sample density).

`LibreSorbCLI shadow compare --smp A.SMP [--smp B.SMP …] --recording SESSION` compares a recorded start with
LibreSorb's (one sample file per port, in port order).

## What LibreSorb sends

Without *Control* (Administration ▸ Settings): only the link reset, acknowledgements, `04` on channel 0 and the
status and read-back requests (`00`, `1E`, `12`, `15`, `1C`) on channel 1; control commands are written to the traffic log
as `"dir": "shadow"`. With *Control*: also `0E`, `0F`, `10`, `1F`, `20`, `21`, `22` and `11`. Valve, servo, elevator
and dewar commands are always refused (an allow-list in `src/core/tristar.cpp`). P0 at intervals: LibreSorb reads the
measured P0 (`1C`) as the manufacturer's software does, and again before a point once the method's interval has passed
(not yet recorded: the 11 Dec run was shorter than its 120 min interval). A real run with three ports (11 Dec 2026):
the conditions (`0F`) LibreSorb builds from the sample files are byte-identical to the manufacturer's, and for the
sample checked its results match the manufacturer's report to every printed digit.

## The software's report set as an Excel file

"Full Report Set" saved as .XLS is a BIFF2 stream (records of type, length, data; no container); saved again by Excel it
is the same sheet as .xlsx. The reader is `src/core/tristarreport.*`.

- The reports stand side by side, a column of `|` between them; each repeats the sample and the conditions above its
  title. Text and numbers are cells; values with a unit are texts (`8.0000 cm³ Measured`).
- "Isotherm Tabular Report": P/P0, pressure, quantity adsorbed, elapsed time (h:min), saturation pressure. **Its headings
  are empty cells.** The order is checked by pressure / (P/P0) = saturation pressure; the units come from the headings of
  the other tables of the file, which must agree. A P0 reading has a row with only time and saturation pressure.
- "Isotherm Linear Plot" gives the branches: its desorption begins with the last adsorption point.
- Stated results: the BET, Langmuir, t-Plot and Summary reports (a long name in the summary takes two lines).
- Dates are month/day/year with AM or PM; any other form is left out.

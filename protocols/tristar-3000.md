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
3. If the controller program is not loaded (after the analyser is switched on), the PC loads it. **LibreSorb does
   not do this yet.** It shows "The instrument's control program is not loaded" and stops; start the manufacturer's
   software once to load it. Whether the program is loaded again on every start, or only when the versions differ,
   is to be checked on the instrument.
4. Channel 1, type `0E`: the calibration (answer `65`). Not sent by LibreSorb 0.1.
5. Channel 1, type `00`, polled: the status (answer `64`, 276 bytes): valves, the analyser's temperature,
   manifold and port pressures, servo position, the log count and the analysis step.

## Control messages (built by LibreSorb, not sent)

Seen on the wire from the manufacturer's software (channel 1):

| Bytes | Action |
|---|---|
| `0F` + script | the analysis conditions for one port (below) |
| `10` | start the conditions just sent |
| `1F <port> 00` | skip the current step |
| `20 <port> 00` | suspend |
| `21 <port> 00` | resume (inferred, not yet seen) |
| `22 <port> 00` | cancel; the software then sent `11` and `01 ff 3f 00 00` (close all valves) |

`<port>` was 1 for port 1; ports 2 and 3 are assumed to be 2 and 3 (to be checked).

### The analysis script (type `0F`)

A list of records `u16 op | u16 length | data`, run in order by the analyser after `10`. Little-endian; floats are
32-bit. Records the manufacturer's software writes, in this order:

| op | data | what |
|---|---|---|
| `0A` | 3 × f32 | sample mass per port (g; 1.0 for unused ports) |
| `08` | 3 × u8 | port state: 3 = in analysis (start), 4 = finished (after the end) |
| `0B` | u8 port index (0–2), f32 warm, f32 cold | entered free space (cm³) |
| `0C` | u8 port index, f32 bath T (K), f32 non-ideality (1/mmHg), f32 0 | bath and gas |
| `0D` | u8 port index, f32 | P0 estimate (mmHg) |
| `11` | 70 bytes: port mask, evacuation rate, unrestricted-from, time (u32 s at +49), stage | evacuate |
| `18` | 28 bytes: port mask, port index, duration (u32 s at +8), limit (f32 at +18), kind (1 leak, 9 outgas) | leak or outgas test |
| `1C` | 19 bytes | fill the P0 tube |
| `19` | 15 bytes, port index first | warm free space (helium) |
| `0F` / `10` | — | raise / lower the dewar |
| `1A` | u8 port index, u16 30 | cold free space |
| `09` | — | synchronise ports |
| `1E` | 25 bytes: port mask, interval (u16 min) | P0 at intervals |
| `20` | 6046 bytes: port index, f32 1050, u16 adsorption points (+10), u16 points (+12), f32 P/P0 × 1000 (+14), u16 calculation flags × 1000 (+4014), equilibration interval (u16 s, +6014), 0.995 and minimum delay (u16 s), first-dose flags and amounts × mass, relative and absolute tolerance | the isotherm |
| `7FF4` | — | end (skip and cancel continue after it) |
| `22` | 27 bytes, port mask (+ `08` with the P0 tube) at +1 | terminate |

Order: `0A 08 0B 0C 0D 11`, a leak test `18` if set, then with the P0 tube `1C`; with measured free space
`11 19 09 0F 1A 09` (`10 … 0F` around the next evacuation if the dewar is lowered for it) `11`, an outgas test `18`
if set; with entered free space only `0F`; `1E` for P0 at intervals; `20 09 7FF4 08 22`.

Calculation flags per point: 1 BET, 2 Langmuir, 4 t-plot, 8 αs, 0x20 BJH adsorption, 0x40 BJH desorption,
0x80 Dubinin, 0x200 total pore volume. Port mask: 1, 2, 4 for ports 1–3, 8 the P0 tube, 0x10 the manifold.

Some bytes differ between two starts with the same settings: memory the software did not clear. The comparison
ignores them. The instrument PC's software and a copy tested in a virtual machine place the evacuation rate and the
P0 interval at different offsets in `11` and `1E`; LibreSorb uses the instrument PC's layout (one recorded start) and
the comparison tries both. Checked: 14 starts from the virtual machine and one from the instrument PC give the same
bytes as LibreSorb's, except two: "calculated" free space (not modelled) and one file whose P0 tube was left out for
a reason not yet known.

`LibreSorbCLI shadow compare --smp FILE.SMP --recording SESSION` compares a recorded start with LibreSorb's.

## What LibreSorb sends

Version 0.1 is read-only on the real instrument. It sends only the link reset, acknowledgements, type `04` on
channel 0 and type `00` on channel 1, and refuses anything else (an allow-list in `src/core/tristar.cpp`).
Valve, servo, dewar, calibration and analysis commands are never sent. They will be enabled one by one, each
after a test on the instrument. Since 0.8.0, pressing Start, Skip or Stop on the real instrument builds the command
(above) and writes it to the traffic log as `"dir": "shadow"`, without sending it.

Since 0.8.2, with *Control* ticked (Administration ▸ Settings), start, skip, suspend, resume and cancel are sent;
unticked they stay in shadow mode. Resume (`21`) is inferred and still to be recorded. Ending an isotherm early
(LibreSorb's *Finish now*) has not been recorded from the manufacturer's software, so the real driver refuses it:
to record, skip during the isotherm in the manufacturer's software and see whether `1F` ends the point or the
whole isotherm.

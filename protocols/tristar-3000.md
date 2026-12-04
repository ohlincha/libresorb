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

## What LibreSorb sends

Version 0.1 is read-only on the real instrument. It sends only the link reset, acknowledgements, type `04` on
channel 0 and type `00` on channel 1, and refuses anything else (an allow-list in `src/core/tristar.cpp`).
Valve, servo, dewar, calibration and analysis commands are never sent. They will be enabled one by one, each
after a test on the instrument.

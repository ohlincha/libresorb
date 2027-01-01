# Working with the TriStar 3000 and the SmartPrep

![Analysis: an isotherm while it is measured (simulated)](screenshots/analysis.png)

## Finding the instruments

At the start LibreSorb asks only the ports the instruments used last, with status queries. Nothing is sent to any other port,
because another device may be connected there. **Find instrument** (command: `find-instrument`) sends one message to each serial port,
the one the instrument expects first, keeps the port that answers and lists every port with what answered.

## Calibration

A run needs the TriStar's calibration file (`<serial>.CAL`, or its copy `hardware\cal<serial>.dat`). LibreSorb looks in
`C:\win3000\hardware` and in its own data folder; *Instrument ▸ Calibration file…* chooses another. The file stays on your computer and is
sent to the TriStar on connecting, never during a run.

## Control, or only watch

With *Control* ticked, LibreSorb starts, skips, pauses and stops runs. Without it, the commands are written to the traffic log and not sent.

- **Degas**: a sample can be taken off while the station cools. Turn the gas off, then *Clear*; *Stop* is not needed.
- **Several ports**: *Load another port* before *Start*. Loaded ports start together; skip, pause and stop act on one port.
- **Finish now** ends the isotherm with the points measured so far. On a real TriStar it is switched off: use *Stop*, the points are kept.

![Degas: six stations, planned and measured temperature (simulated)](screenshots/degas.png)

## The analysis method

*All method settings…* shows the whole method on one sheet: evacuation, free space/dead space (the gas needed to fill the empty room in the tube around the sample), P₀, equilibration, dosing, gas and the pressure table,
with the points used for BET, t-plot, BJH and total pore volume.

![The analysis method on one sheet](screenshots/method.png)

## When the link breaks

LibreSorb opens the port again by itself after a pulled cable, a restarted instrument or a corrupted message. A USB adapter is found again
under its new name.

If LibreSorb cannot tell whether a run on the TriStar is its own, it keeps the points, marks them as uncertain and asks
*Whose points?*. *No* moves them to a sample of their own.

Commands, answers and changes of status are logged in `logs/traffic/` (300 MB at most; the oldest files go first).

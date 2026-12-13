# To do

## User feedback, 2026-12-04 (André, simulator mode, v0.3.1)

Not entirely clear how to use (he doesn't know the original software either).

- [x] **No way to enter masses** in Degas or Analysis. Because of that, an analysis can't be started.
- [x] **Analysis: once a sample is clicked, a new one can't be selected.** (not reproduced as such; switching samples now resets the form, New sample gets a name field, the list opens below the box)
- [x] **Text cut off** (screenshots):
  - Analysis method line: "Sample's method: N2 isotherm, adsorp…"
  - Degas stage table header "Soak (°C)" is clipped; also check it is the right label (temperature vs soak)
  - Results settings label "Total pore volume a…" (at P/P0)
- [x] Panel widths resizable (splitters).
- [x] Degas: show the remaining time.
- [x] Ship standard methods (done from the archive survey, 6167 files: 90 % use one 41+36-point N2 table; degas 120 °C 2 h, 60 °C 2.5 h, 110 °C 3 h, 200 °C 2 h, 110 °C 24 h; BET-only 11 points; micropores from 0.0032): derive them from the users' files on beryllium (6214 .SMP via tools/smp_read.py: cluster the degas temperatures/times and the analysis settings: pressure tables, equilibration, adsorptive; take the common ones), plus what the group wants. Starting guess: degas (90 °C vacuum for cellulose/pulps, 150 °C, 300 °C for oxides/carbons) and analysis (BET 5-point, full N2 isotherm ads+des, micropore with low-pressure dosing, low-area/large-mass).
- [x] Save methods to the user's folder (<data>/<user>/methods/{degas,analysis}/) automatically when they use one (edited or not), so their own list grows from use; lab standard methods stay read-only in <data>/methods/.
- [x] Ship example files to load (synthetic is fine), e.g. one per IUPAC type, plus a low-area pulp.
- [x] **Can't connect/disconnect the instruments** (in simulator mode; check whether the controls are hidden/disabled there or broken, and make the state clear either way).
- [x] Make the workflow self-explanatory (numbered steps in the empty plots; more after the next round of feedback) (first-run hints or clearer steps: sample → mass → degas → analysis).

## Overview page (André, 2026-12-10, low priority)

One read-only page with all 6 SmartPrep stations and 3 TriStar ports: one tile each with state, stage, temperature
or pressure and time left; clicking a tile opens it in Degas or Analysis. No scrolling; Degas and Analysis stay as
they are.

- Later (André 2026-12-12: leave for now): compare the NLDFT kernels with experiment and literature: MCM-41 series of Kruk, Jaroniec & Sayari (Langmuir 1997; XRD pore sizes vs condensation P/P0) for the silica kernel, Lastoskie/Gubbins/Quirke 1993 and Neimark/Ravikovitch filling and condensation pressures vs pore size; then replace the "indicative" warning with what is validated.

- .SMP export (Andy 2026-12-13: only if there is demand): fill a blank sample file from the user's own WIN3000 install at run time (never shipped), check it opens and reports the same in WIN3000 (XP VM).

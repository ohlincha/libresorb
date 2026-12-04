# To do

## User feedback, 2026-12-04 (Andre, simulator mode, v0.3.1)

Not entirely clear how to use (he doesn't know the original software either).

- [ ] **No way to enter masses** in Degas or Analysis. Because of that, an analysis can't be started.
- [ ] **Analysis: once a sample is clicked, a new one can't be selected.**
- [ ] **Text cut off** (screenshots):
  - Analysis method line: "Sample's method: N2 isotherm, adsorp…"
  - Degas stage table header "Soak (°C)" is clipped; also check it is the right label (temperature vs soak)
  - Results settings label "Total pore volume a…" (at P/P0)
- [ ] Panel widths resizable (splitters).
- [ ] Degas: show the remaining time.
- [ ] Ship standard methods: derive them from the users' files on beryllium (6214 .SMP via tools/smp_read.py: cluster the degas temperatures/times and the analysis settings: pressure tables, equilibration, adsorptive; take the common ones), plus what the group wants. Starting guess: degas (90 °C vacuum for cellulose/pulps, 150 °C, 300 °C for oxides/carbons) and analysis (BET 5-point, full N2 isotherm ads+des, micropore with low-pressure dosing, low-area/large-mass).
- [ ] Save methods to the user's folder (<data>/<user>/methods/{degas,analysis}/) automatically when they use one (edited or not), so their own list grows from use; lab standard methods stay read-only in <data>/methods/.
- [ ] Ship example files to load (synthetic is fine), e.g. one per IUPAC type, plus a low-area pulp.
- [ ] **Can't connect/disconnect the instruments** (in simulator mode; check whether the controls are hidden/disabled there or broken, and make the state clear either way).
- [ ] Make the workflow self-explanatory (first-run hints or clearer steps: sample → mass → degas → analysis).

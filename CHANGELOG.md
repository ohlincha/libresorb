# Versions

Newest first.

## 0.9.31 (2 January 2027)

- A degas stage written with a decimal comma (`2,5`) is saved as that number: Save method wrote 0. A stage that is not a
  number is said before the method's name is asked. Through `--remote`, a mass or a stage that is not a number (`NaN`) is
  refused, and a value refused (`analysis port 2,500`) no longer shows another page first: the Degas form keeps its entries.
  A stage typed as `2,500` in the window, and a row or column `1,000` in `degas stages`, is refused as ambiguous (it said
  "enter numbers" or gave the table's size); `wait abc` names `wait` and the value.

- "0,005", "-0,250", ",500" and "1234,500" are read as decimals: only one to three digits (not a leading 0) before a comma followed by exactly three digits ("2,500") could be thousands and are refused as ambiguous.

- Numbers on the command line and in the window's commands (`--remote`) follow one rule: a point or one comma as the decimal
  sign, also before an exponent (`2,5e1`), and `,5` and `5,` as `.5` and `5.`. A comma followed by exactly three digits
  (`2,500`) is refused as ambiguous, the option named: `--stages: "2,500" is ambiguous: write 2.5 or 2500`. Before, the
  window read `2,500` as 2.5. Whole numbers (`--station 6,0`) are taken when whole and in range, never rounded.

## 0.9.30 (2 January 2027)

- File ▸ Open takes isotherms as text or CSV (LibreSorb's own CSV export too) and AIF files (adsorption and desorption
  branches, their units). They open as imported samples, marked "Imported" in the list, the report and the CSV export.
- A quantity adsorbed without a unit: the window asks which unit (cm³/g STP, mmol/g, mol/kg; mg/g when the file names
  the gas), the likely one preselected, one question for all files opened together. A first column "P" without a unit
  is asked about the same way. The command line and `--remote open` ask nothing: `--amount-unit` and `--pressure-unit`,
  else cm³/g STP and P/P₀ as before; `notes` in the result says which was taken. `import` reads text and AIF too.
- A column of absolute pressure with a P₀ column gives P/P₀ row by row; a pressure unit chosen for a file without P₀ is
  refused with the reason. When only P or only P₀ names its unit, the other has the same unit; a chosen unit is for
  columns that name none. AIF: a point without P₀ takes the P₀ of the nearest point, a table without P₀ the file's own
  P₀ (`_exptl_p0`); a chosen pressure unit applies where the file names none, and "relative" never replaces the
  file's saturation pressures. Argon pore volumes use the liquid density of argon (1.395 g/cm³ at 87.3 K); krypton at
  77 K gets no pore volume (no liquid at that temperature). A file opened before and changed since opens as a new sample.

## 0.9.29 (2 January 2027)

- Usage log: a quote inside a cell (not at its start) is an ordinary character, and an end time that can't be read
  keeps the log as it is; Export CSV reads the log again just before writing.
- Command line: numbers take a point or one comma as the decimal sign (`--bet 0,05 0,30`, `--mass 0,25`). A value
  that is not a number (`1,234.5`, `1,2,3`, a word), or out of range, stops the command with a message naming the
  option. Before, such a value was read as 0 and the command went on. `--bet` without its two numbers is refused.
  All options are checked first (exit 2), before a file is read or written, a data folder made or the simulator
  connected: an option without its value (also before another option) or with an empty one, one given twice, an unknown
  one (also after `version`), degas stages
  outside the method's limits (20–400 °C, ramp above 0 to 50 °C/min, soak 0–9999 min), a mass the start message
  can't carry. Remote `admin TAB` refuses a TAB that is not a whole number.

## 0.9.28 (2 January 2027)

- The usage log (logs/usage.csv) saved again by a spreadsheet is read: semicolons or tabs between the columns,
  Windows-1252 text, dates written back as "2027-01-02 09:00". Before, such a log was read as empty and the next
  sign-in replaced it with one row: the earlier sessions were lost.
- A usage log that can't be read for certain (a column the program does not write, a row of another width, a quote
  left open, a date that can't be read) is never changed: it is kept as it is, and the reason is given at sign-in and
  in the admin window. Export CSV says so, too.

## 0.9.27 (2 January 2027)

- Text isotherms (`calc`): a first line with column names is followed, so a copy of the instrument's table (P/P₀, pressure, quantity) no longer takes the pressure for the quantity; without names such a table is refused. LibreSorb's own CSV export reads back (branches, pressures, exclusions). mmol/g and mol/kg are converted to cm³/g STP; mg/g, a pressure in the first column (kPa, mmHg …) and units not known are refused. UTF-16 (with or without BOM), Latin-1 and lines ending in CR alone are read.
- TriStar .SMP: a point whose pressure or P/P₀ cannot be is left out with a line in the sample's log (was left out without a word).
- Sample files: an unknown value of a point (saved as null) opens as unknown again, not as 0.
- Text isotherms: mmol/kg, µmol/g and cm³/kg are converted; a mass, a unit that is not known, or two quantity columns in
  different units are refused, also when the unit stands in a row under the names or after a slash. A column of dead volume is
  not taken for the quantity. A branch letter holds until the next one. A UTF-8 byte-order mark no longer hides the first
  column's name.

## 0.9.26 (2 January 2027)

- BJH: two results side by side, "as the TriStar" and "corrected", in the results, the plot (corrected dashed), the report, the CSV (both tables) and the JSON (`bjh`, `bjh_corrected`). In the last step, from the lowest pressure to zero, the TriStar thins the film on the open pores by whatever volume is left; the corrected result thins it by the thickness curve's film at that pressure. They agree from about 5 nm up; for cylinders of 3 nm computed back from their own isotherm the TriStar's rule gives 3.12 nm and 11 % more volume, the corrected one 2.97 nm and the right volume.
- BJH: when most pores lie below 10 nm, a line says that the Kelvin equation gives such diameters about 20–30 % too small (IUPAC 2015) and that NLDFT does better when its kernel suits the material (not with the KJS curve, which is calibrated for them).
- Krypton: when the method's cross-section is not 0.202 nm² (the TriStar's table has 0.210), the BET area is also given with 0.202 nm², the value in ISO 9277:2010. Help says that no single value is generally valid.
- Help: what the average pore width 4V/A means.
- Free space: tooltips and Help say it is the gas needed to fill the empty room of the tube.

## 0.9.25 (1 January 2027)

- Free space in plain words: "Free space/dead space (helium): 7.68 cm³ STP at room temperature, 22.10 cm³ STP in liquid nitrogen" in the
  log and the results; "(helium)" only when measured, and the bath named as it is (liquid nitrogen, liquid argon, or "the bath").
  The method's fields read "Free space/dead space at room temperature" and "… in liquid nitrogen"; Help explains the term once.
  Files keep their names and keys. No calculation changed.

## 0.9.24 (1 January 2027)

- Driven from outside, as LibreXRD: the window's socket lies in a private folder of the user (a pipe of the user on Windows); only the
  window opened first listens, and a socket left by a crash is cleaned away. At most 8 connections; a command must arrive within 10 s.
- One command at a time: while one is carried out, or the program closes, only `state` and `help`. A question the command opens is its answer.
- `wait [SECONDS]`: until no run is in progress, 600 s without a number, up to a day.
- `quit` asks while runs are in progress; `quit --anyway` closes all the same.
- `export`, `report`, `picture`: an existing file only with `--replace`, never through a link; a replaced file keeps its permissions.
- Also over a dialog one command at a time; a command taken is carried out only if the same dialog (or none) is still in front.
- Closing by the title bar or File ▸ Quit counts as closing, too: meanwhile the window's question is answered only at the window.
- Signed out: `log` and plot pictures are refused; a picture shows only the sign-in page or its dialog.
- A page command no longer empties the entries of the page's form (`degas name …`, then `degas mass_g …` kept both).

## 0.9.23 (31 December 2026)

- The instrument menu is back at the top left: **TriStar 3000 + SmartPrep** or **Simulator**. Every start is on the instruments, also when the
  simulator was used last. Help > Practice run is gone. Files open always.
- Command line: `simulator on` and `simulator off` replace `practice`; `state` says `simulator`.

## 0.9.22 (26 December 2026)

Results that could be wrong without a word are now right, or say so. Isotherms measured with nitrogen at 77 K, in order and with a positive BET C, give the same numbers as before.

- Other gases than nitrogen at 77 K: no t-plot, αs, MP, BJH or NLDFT result, with the reason. They were calculated with the curves and kernels for nitrogen.
- BET C not positive: the area says "not valid", and the assessment gives the range to use. Points with N ≤ 0 are left out of the BET and Langmuir fits; one of them could make the area "nan".
- A BET or Dubinin line through two points: "no error estimate" instead of ± 0. The Dubinin–Astakhov exponent is optimised from three points on.
- A P/P₀ measured twice no longer spoils the MP result, nor the search for the ISO 9277 range.
- BJH: points that a file lists in another order than measured are sorted first, also a whole branch listed backwards.
- Help ▸ Methods and references: which points and intervals BJH uses, what the ± of the BET area means.

## 0.9.21 (26 December 2026)

- `LibreSorbCLI --remote COMMAND` drives the open window: pages, settings, analyses, exports, menus, dialogs, pictures. `--remote help` lists the commands; answers are JSON.
- "Files only" and the instrument menu are gone: files always open. At the start LibreSorb asks only the serial ports the instruments used last. **Find instrument** asks the others and lists what answered.
- Every number says what it is and of what: mass before degas or degassed, BET range and points, BJH branch, what a remaining time ends in.
- Free space is named for what it is: the amount of gas that fills the tube at 760 mmHg, in cm³ STP. No calculation changed.
- Assessments in short sentences: what was found, what to do.
- PDF report: light plots, no cut names.
- CSV export: clearer headings (mass, adsorbed quantity, time, left-out points, BJH branch) and the BET range. Columns and numbers as before.
- Every control in every dialog has a name for `--remote`.
- The simulator is *Help ▸ Practice run*.

## 0.9.20 (25 December 2026)

Opens the reports of the TriStar 3000 software saved as Excel (.XLS, .xlsx), with its BET area, C, t-plot and BJH values beside LibreSorb's own; a file without an isotherm, or with numbers that cannot be read for certain, is refused with the reason.

## 0.9.19 (24 December 2026)

A complete degas is no longer reported as ended early (0.9.18 could do so when an earlier degas on that station had been cancelled); neutral example names.

## 0.9.18 (23 December 2026)

A sample can be taken off the degasser while the station cools: turn the gas off, then Clear; Stop is not needed. A degas counts as complete when its heating ends by itself (also when a flag of an earlier cancel hides the end, or after a lost connection), and the time left while cooling follows the SmartPrep's own cooling (about an hour from 150 °C).

## 0.9.17 (22 December 2026)

A run the TriStar ends itself counts as complete also when it passed a pressure without measuring it (noted), and the time of each point is right again (files saved earlier are corrected when opened). When LibreSorb cannot tell whether a run found on the TriStar is its own, it keeps the points, marks them as uncertain and asks. The traffic log is about a hundredth of its size.

## 0.9.16 (22 December 2026)

One instrument menu at the top left, the same in every program: Files only, the instrument, or the Simulator; choosing never connects (press Connect), and the last choice is selected again next time. If runs were left on the instruments, LibreSorb connects by itself at the start and fetches the points measured meanwhile; no calibration is sent during a run taken up again.

## 0.9.14 (21 December 2026)

A sample degassed in LibreSorb asks only for its degassed mass at the analysis (the mass before degas is shown as entered).

## 0.9.13 (21 December 2026)

LibreSorb --demo --tour: one sample from the first point to its results; settings and assessment text never cut off.

## 0.9.12 (20 December 2026)

Start on the sign-in page takes the highlighted name however it was chosen (mouse, keyboard or assistive tools) and asks for one if none is chosen.

## 0.9.11 (20 December 2026)

The simulator knows reference materials for the IUPAC isotherm types (zeolite, alumina, SBA-15, MCM-41) and mesoporous ones level off as they should; --demo --show results:0:SBA-15 opens on a sample.

## 0.9.10 (20 December 2026)

Start, Stop and Clear sit under the sample name; Clear frees a port whose run stopped, so the next sample can go on it; N₂ and CO₂ written with subscripts.

## 0.9.9 (18 December 2026)

Settings ▸ Appearance (light, dark or the desktop's; was under Help).

## 0.9.8 (18 December 2026)

LibreSorb finds the TriStar and the SmartPrep on the serial ports and the calibration file by itself (Instrument ▸ Connect to the instruments searches again; Instrument ▸ Calibration file… chooses another).

## 0.9.7 (14 December 2026)

Signed out after a while without input? Sign in again and the loaded samples and unsaved set-ups are as you left them.

## 0.9.6 (13 December 2026)

File ▸ Open sample files opens TriStar .SMP files and LibreSorb's own .json samples (e.g. from another PC); either is shown in Degas and Analysis as it was treated (0.9.5), with Clear to go on with the next sample.

## 0.9.4 (13 December 2026)

Help ▸ Instructions and Methods and references, the activity bar and traffic log. Windows XP build as in 0.9.3; not yet run on the instruments by LibreSorb itself.

## 0.9.2 (12 December 2026)

- **Checked against a real run.** A three-port nitrogen analysis on the TriStar (11 December 2026), recorded
  while the manufacturer's software ran it: LibreSorb builds the same analysis conditions byte for byte from the
  sample files, and for the sample checked its results (single point, BET, Langmuir, t-plot, BJH) match the
  manufacturer's report to every printed digit (the t-plot micropore area is left out when the micropore volume is negative). P0 measured in the P0 tube is now read from the instrument, as the manufacturer's software does.

## 0.8.2 (7 December 2026)

- **Control of the real instruments.** Connected (*Connect* at the top left; LibreSorb finds the
  instruments on the serial ports by itself), the program reads the analyser's and the degasser's status and, with *Control* ticked, starts, skips,
  pauses and stops runs with the commands the manufacturer's software was recorded sending (resume on the TriStar
  is inferred, not yet recorded). Untick *Control* to only watch: the commands then go to the traffic log, not to
  the instrument.

- **Run panel:** the steps of the run (✓ done, ▶ now), a countdown for timed waits, and Skip wait, Pause,
  Finish now and Stop. *Finish now* ends the isotherm with the points measured so far and finishes the run as
  usual; the sample counts as complete. On the real TriStar it is off until the manufacturer's software has been
  recorded doing the same (use Stop; the points are kept).

- **Exclude points:** on the Isotherm tab, click a point to leave it out of every calculation; click it
  again to put it back. The point stays in the data (marked in the CSV) and the choice is in the sample's log.

## 0.8.0 (6 December 2026)

- **Shadow mode:** on the real instruments, Start, Skip and Stop build the command LibreSorb would send
  and write it to the traffic log, without sending it. `LibreSorbCLI shadow compare` checks LibreSorb's commands
  byte for byte against a recording of the manufacturer's software (see `protocols/`).

## 0.7.1 (5 December 2026)

- **Serial connections recover by themselves:** a port that is missing or busy at start, a pulled cable or
  USB adapter (found again under a new name by its serial number), an instrument that restarts or stops answering,
  and corrupted frames: the program reopens the port and resets the link, retrying without end. Commands, answers and every change
  of status are logged to `logs/traffic/` (unchanged status polls are left out but for a sample every 10 s during a run and
  every minute otherwise: about 2 MB a day; 300 MB at most, the oldest files go first). Tested against simulated instruments on a virtual cable.

## 0.7.0 (5 December 2026)

- **Comparing samples:** Ctrl-click up to 8 samples in Results to overlay their isotherms, t-plots, αs
  plots, BJH and NLDFT distributions and f-ratios, with one line per sample in the table. **f-ratio:** the isotherm
  divided by a non-porous reference's. **Heat of adsorption:** the isosteric heat (Clausius–Clapeyron) from isotherms
  of one sample at two or more temperatures. **File ▸ Import a folder of sample files** reads a whole archive of
  .SMP files (subfolders included) and skips those already imported, so old analyses can be recalculated with
  every method here.

## 0.6.0 (5 December 2026)

- **Material:** optional, on the degas and analysis forms and in Results ▸ NLDFT: carbon, silica, oxide,
  zeolite, MOF, clay, iron/Mn oxide, other mineral, cellulose, polymer. It proposes a degas and an analysis method,
  chooses the NLDFT kernel family, and adds to the assessment what matters for the material (e.g. a degas too hot for
  polymers, clays or iron oxides; CO2 for carbon ultramicropores; argon for zeolites).

## 0.5.0 (5 December 2026)

- **NLDFT:** pore-size distributions from our own N2 (77 K) kernels: carbon slit pores and silica
  cylindrical pores, each for the equilibrium and the adsorption branch, with the smoothing chosen by generalised
  cross-validation (Results ▸ NLDFT; `calc --nldft KERNEL`). By default the kernel is chosen from the isotherm:
  silica cylinders when there is a hysteresis loop, carbon slits for type I. The kernels recover known distributions
  from their own isotherms but are not yet compared with published kernels or measured reference materials.

## 0.4.0 (5 December 2026)

- **Standard methods:** the built-in methods: an N2 isotherm table (41 adsorption, 36 desorption points), BET only (11 points), micropores from P/P0 0.0032, and
  five degas programmes. A method used for the first time is kept in the user's own methods.

- **Example samples:** File ▸ Load example samples adds synthetic isotherms, one per IUPAC type and a
  low-area fibre, to look around the results and the assessment without an instrument.

## 0.3.0 (4 December 2026)

- **Assessment:** every sample gets a plain reading of its isotherm with advice: the IUPAC 2015 isotherm and
  hysteresis type and what they indicate; which results suit it and which mean little (e.g. BJH on a non-porous or
  macroporous sample); the ISO 9277 consistency criteria for the BET range, with the longest range that meets
  them; a loop that closes at the cavitation limit (P/P0 ≈ 0.42 for N2), whose BJH desorption peak near 4 nm is an
  artefact; too little surface in the tube for N2; and what to change in the next measurement. On the Isotherm tab
  and in the PDF, CSV and JSON. The thresholds are heuristics, listed in `engine/README.md`.

- **KJS:** BJH with the Kruk–Jaroniec–Sayari correction (Kelvin radius + t + 0.3 nm, KJS thickness curve)
  for silicas, on the adsorption branch.

# <img src="resources/icon.png" width="48" align="center"> LibreSorb

Open software for gas sorption: degassing, adsorption and desorption isotherms, BET surface area and pore size.
It is written for the TriStar 3000 analyser (three ports) and the SmartPrep degasser (six stations), as a shared
instrument with many users. Cross-platform (Windows, macOS, Linux), in the family of LibreUVVis and LibreIR.

**Latest release: [0.9.20](https://github.com/ohlincha/libresorb/releases/latest)** (25 December 2026): opens the reports of the TriStar 3000 software saved as Excel (.XLS, .xlsx), with its BET area, C, t-plot and BJH values beside LibreSorb's own; a file without an isotherm, or with numbers that cannot be read for certain, is refused with the reason. 0.9.19: a complete degas is no longer reported as ended early (0.9.18 could do so when an earlier degas on that station had been cancelled); neutral example names. 0.9.18: A sample can be taken off the degasser while the station cools: turn the gas off, then Clear; Stop is not needed. A degas counts as complete when its heating ends by itself (also when a flag of an earlier cancel hides the end, or after a lost connection), and the time left while cooling follows the SmartPrep's own cooling (about an hour from 150 °C). 0.9.17: A run the TriStar ends itself counts as complete also when it passed a pressure without measuring it (noted), and the time of each point is right again (files saved earlier are corrected when opened). When LibreSorb cannot tell whether a run found on the TriStar is its own, it keeps the points, marks them as uncertain and asks. The traffic log is about a hundredth of its size. 0.9.16: One instrument menu at the top left, the same in every program: Files only, the instrument, or the Simulator; choosing never connects (press Connect), and the last choice is selected again next time. If runs were left on the instruments, LibreSorb connects by itself at the start and fetches the points measured meanwhile; no calibration is sent during a run taken up again. 0.9.14: A sample degassed in LibreSorb asks only for its degassed mass at the analysis (the mass before degas is shown as entered). 0.9.13: LibreSorb --demo --tour: one sample from the first point to its results; settings and assessment text never cut off. 0.9.12: Start on the sign-in page takes the highlighted name however it was chosen (mouse, keyboard or assistive tools) and asks for one if none is chosen. 0.9.11: The simulator knows reference materials for the IUPAC isotherm types (zeolite, alumina, SBA-15, MCM-41) and mesoporous ones level off as they should; --demo --show results:0:SBA-15 opens on a sample. 0.9.10: Start, Stop and Clear sit under the sample name; Clear frees a port whose run stopped, so the next sample can go on it; N₂ and CO₂ written with subscripts. 0.9.9: Settings ▸ Appearance (light, dark or the desktop's; was under Help). 0.9.8: LibreSorb finds the TriStar and the SmartPrep on the serial ports and the calibration file by itself (Instrument ▸ Connect to the instruments searches again; Instrument ▸ Calibration file… chooses another). 0.9.7: Signed out after a while without input? Sign in again and the loaded samples and unsaved set-ups are as you left them. 0.9.6: File ▸ Open sample files opens TriStar .SMP files and LibreSorb's own .json samples (e.g. from another PC); either is shown in Degas and Analysis as it was treated (0.9.5), with Clear to go on with the next sample. 0.9.4: Help ▸ Instructions and Methods and references, the activity bar and traffic log. Windows XP build as in 0.9.3; not yet run on the instruments by LibreSorb itself.

![Analysis: a port's isotherm as it is measured](docs/screenshots/analysis.png)

## Status (0.9.0)

- **Simulator: complete.** The built-in simulator runs everything, without an instrument: six degas stations
  (ramp, soak, cool down), three analysis ports (evacuation, free space, P0, the dosed points and desorption) and
  every result. `LibreSorb --demo` opens it with a demo user's samples degassing, analysing and finished.
- **Calculations: checked.** BET, single-point BET, Langmuir, t-plot (Harkins–Jura, Halsey, Broekhoff–de Boer,
  STSA carbon black), total pore volume and BJH (adsorption or desorption). They give the same numbers as the analyser's
  own reports to the printed digits.
- **Micropore methods (0.2): checked where possible.** Dubinin–Radushkevich and Dubinin–Astakhov (with the
  Medek pore-size distribution) match the analyser's reports. The
  MP method and the αs plot follow the analyser's manual and the literature; no report with a
  result for them was at hand, so they are not checked against the analyser.
- **Assessment (0.3):** every sample gets a plain reading of its isotherm with advice: the IUPAC 2015 isotherm and
  hysteresis type and what they indicate; which results suit it and which mean little (e.g. BJH on a non-porous or
  macroporous sample); the ISO 9277 consistency criteria for the BET range, with the longest range that meets
  them; a loop that closes at the cavitation limit (P/P0 ≈ 0.42 for N2), whose BJH desorption peak near 4 nm is an
  artefact; too little surface in the tube for N2; and what to change in the next measurement. On the Isotherm tab
  and in the PDF, CSV and JSON. The thresholds are heuristics, listed in `engine/README.md`.
- **KJS (0.3):** BJH with the Kruk–Jaroniec–Sayari correction (Kelvin radius + t + 0.3 nm, KJS thickness curve)
  for silicas, on the adsorption branch.
- **Complete runs on the real instruments (0.9.0), not yet run on the hardware.** The TriStar's start is built byte
  for byte as the manufacturer's software builds it from the same method (checked against nine recorded starts of one
  to three ports). LibreSorb sends the calibration from the lab's calibration file on connecting (found by itself;
  Instrument ▸ Calibration file… to choose another), starts the loaded ports together (*Load another port* before Start), reads the points,
  free space and log back as they are measured, computes the quantity adsorbed, and signs off at the end. Skip,
  suspend, resume and cancel act on one port. The SmartPrep's program is started after power-on, start and end flags
  are cleared, a cooling or finished station's gas is set in its panel, and a free station's gas and heater under Instrument ▸ Degas station. Runs go on in the
  instruments when LibreSorb or the link stops; LibreSorb takes them up again when it connects. If the TriStar's
  analysis was started at another time than the sample's (somebody else ran one meanwhile), its points are marked as
  uncertain and the TriStar is not freed until you answer *Whose points?* (*No* moves them to a sample of their own). Tested on a simulated TriStar only.
- **Checked against a real run (0.9.2).** A three-port nitrogen analysis on the TriStar (11 December 2026), recorded
  while the manufacturer's software ran it: LibreSorb builds the same analysis conditions byte for byte from the
  sample files, and for the sample checked its results (single point, BET, Langmuir, t-plot, BJH) match the
  manufacturer's report to every printed digit (the t-plot micropore area is left out when the micropore volume is negative). P0 measured in the P0 tube is now read from the instrument, as the manufacturer's software does.
- **Control of the real instruments (0.8.2).** Connected (*Connect* at the top left; LibreSorb finds the
  instruments on the serial ports by itself), the program reads the analyser's and the degasser's status and, with *Control* ticked, starts, skips,
  pauses and stops runs with the commands the manufacturer's software was recorded sending (resume on the TriStar
  is inferred, not yet recorded). Untick *Control* to only watch: the commands then go to the traffic log, not to
  the instrument.
- **Run panel (0.8.2):** the steps of the run (✓ done, ▶ now), a countdown for timed waits, and Skip wait, Pause,
  Finish now and Stop. *Finish now* ends the isotherm with the points measured so far and finishes the run as
  usual; the sample counts as complete. On the real TriStar it is off until the manufacturer's software has been
  recorded doing the same (use Stop; the points are kept).
- **Exclude points (0.8.2):** on the Isotherm tab, click a point to leave it out of every calculation; click it
  again to put it back. The point stays in the data (marked in the CSV) and the choice is in the sample's log.
- **Shadow mode (0.8.0):** on the real instruments, Start, Skip and Stop build the command LibreSorb would send
  and write it to the traffic log, without sending it. `LibreSorbCLI shadow compare` checks LibreSorb's commands
  byte for byte against a recording of the manufacturer's software (see `protocols/`).
- **Serial connections recover by themselves (0.7.1):** a port that is missing or busy at start, a pulled cable or
  USB adapter (found again under a new name by its serial number), an instrument that restarts or stops answering,
  and corrupted frames: the program reopens the port and resets the link, retrying without end. Commands, answers and every change
  of status are logged to `logs/traffic/` (unchanged status polls are left out but for a sample every 10 s during a run and
  every minute otherwise: about 2 MB a day; 300 MB at most, the oldest files go first). Tested against simulated instruments on a virtual cable.
- **Import:** the analyser's sample files (.SMP): the isotherm, mass, free space, P0, adsorptive and degas; and its report set saved as
  an Excel file (.XLS or .xlsx, English, cm³/g STP, mmHg or kPa), whose stated results are compared with ours.
- **Standard methods (0.4):** the built-in methods: an N2 isotherm table (41 adsorption, 36 desorption points), BET only (11 points), micropores from P/P0 0.0032, and
  five degas programmes. A method used for the first time is kept in the user's own methods.
- **Example samples (0.4):** File ▸ Load example samples adds synthetic isotherms, one per IUPAC type and a
  low-area fibre, to look around the results and the assessment without an instrument.
- **NLDFT (0.5):** pore-size distributions from our own N2 (77 K) kernels: carbon slit pores and silica
  cylindrical pores, each for the equilibrium and the adsorption branch, with the smoothing chosen by generalised
  cross-validation (Results ▸ NLDFT; `calc --nldft KERNEL`). By default the kernel is chosen from the isotherm:
  silica cylinders when there is a hysteresis loop, carbon slits for type I. The kernels recover known distributions
  from their own isotherms but are not yet compared with published kernels or measured reference materials.
- **Material (0.6):** optional, on the degas and analysis forms and in Results ▸ NLDFT: carbon, silica, oxide,
  zeolite, MOF, clay, iron/Mn oxide, other mineral, cellulose, polymer. It proposes a degas and an analysis method,
  chooses the NLDFT kernel family, and adds to the assessment what matters for the material (e.g. a degas too hot for
  polymers, clays or iron oxides; CO2 for carbon ultramicropores; argon for zeolites).
- **Comparing samples (0.7):** Ctrl-click up to 8 samples in Results to overlay their isotherms, t-plots, αs
  plots, BJH and NLDFT distributions and f-ratios, with one line per sample in the table. **f-ratio:** the isotherm
  divided by a non-porous reference's. **Heat of adsorption:** the isosteric heat (Clausius–Clapeyron) from isotherms
  of one sample at two or more temperatures. **File ▸ Import a folder of sample files** reads a whole archive of
  .SMP files (subfolders included) and skips those already imported, so old analyses can be recalculated with
  every method here.

## The window

Three views, switched in the top bar. Nothing in the window needs scrolling at 1536×864 (125 %).

- **Degas**: the six stations, the selected station's temperature (planned and measured), and the sample and degas
  programme (stages of temperature, ramp rate and soak time) with Start, Skip to the next stage and Stop. When
  the heating has ended: the time until the station is free, gas off or on, and Clear (gas off; also while it cools). A
  degassed sample can go on any free analysis port; a planned port is optional. The mass is entered before
  degassing and, if wanted, again after.
- **Analysis**: the three ports, the dewar and P0, the isotherm as it is measured, and the sample, mass and
  analysis method with Start, then Skip wait, Pause, Finish now and Stop while it runs. The whole method is on one sheet (*All method settings…*):
  evacuation, free space, P0, equilibration, dosing, adsorptive and the pressure table, with the points used for
  BET, t-plot, BJH and total pore volume.
- **Results**: everyone's samples or your own, the isotherm, BET, Langmuir, t-plot, αs, BJH, Dubinin and MP plots, and the results
  with their settings. Click a point on the isotherm to exclude it. Fit ranges are typed; dragging the edges on the plot changes the typed values. Export as CSV
  or PDF.

![Degas: six stations, planned and measured temperature](docs/screenshots/degas.png)

![Results: BET with its fit range](docs/screenshots/results-bet.png)

![Results: the assessment of an isotherm, with advice](docs/screenshots/results-assessment.png)

![The analysis method on one sheet](docs/screenshots/method.png)

Users sign in from a list (new users add themselves); each user has a folder with their samples and methods. The
administrator (password) sees the usage log with each session's log, reported problems, users (rename, merge,
retire) and the settings: data folder, control and automatic sign-out. Runs on the instruments go on after a
user signs out.

## Install

On Debian 13 and Ubuntu 24.04 the simplest way is the APT repository, which also brings updates with
`sudo apt upgrade`:

```
sudo apt install -y curl
sudo install -d -m 0755 /etc/apt/keyrings
sudo curl -fsSL https://ohlincha.github.io/apt/ohlincha.gpg -o /etc/apt/keyrings/ohlincha.gpg
echo "deb [signed-by=/etc/apt/keyrings/ohlincha.gpg] https://ohlincha.github.io/apt trixie main" \
  | sudo tee /etc/apt/sources.list.d/ohlincha.list
sudo apt update && sudo apt install libresorb
```

On Ubuntu 24.04 write `noble` instead of `trixie`.

Installers for Windows, macOS and Linux (.deb for Debian 13 and Ubuntu 24.04) are on the
[releases page](https://github.com/ohlincha/libresorb/releases). The Windows and macOS builds are not signed with a
paid certificate: Windows asks to confirm (*More info ▸ Run anyway*).

**Windows XP (the analyser's own PC).** `LibreSorb-<version>-WindowsXP-Setup.exe` installs LibreSorb next to the
manufacturer's software without changing it; it also runs on later 32- and 64-bit Windows. The zip holds the same
two programs, to run without installing. Only one program can use the analyser's serial port at a time: close the
manufacturer's software before connecting LibreSorb, and the other way round. This build uses Qt 5.6
(`packaging/xp/`); it has the same features as the others.

**macOS, first start.** The app is signed ad hoc but not notarised by Apple, so macOS refuses it at first
("cannot be opened" / "Apple could not verify"). Drag LibreSorb into *Applications*, then:
- **macOS 15 or later:** open LibreSorb once (it is refused, click *Done*), then *System Settings ▸ Privacy &
  Security*, scroll down to "LibreSorb was blocked" and click **Open Anyway**, then **Open** and your password.
- **macOS 12–14:** right-click (or Control-click) LibreSorb in *Applications* ▸ **Open** ▸ **Open**.
- **Any version, in Terminal:** `xattr -dr com.apple.quarantine /Applications/LibreSorb.app`

This is needed once per version; afterwards LibreSorb opens normally.

**Calibration.** Runs need the analyser's calibration file, from the manufacturer's software installed for the
analyser (`<serial>.CAL`, or its current copy `hardware\cal<serial>.dat`). LibreSorb finds it in `C:\win3000\hardware`
or its data folder; Instrument ▸ Calibration file… chooses another. It stays on your computer and is sent to the
analyser on connecting.

**Serial ports.** LibreSorb finds the TriStar and the SmartPrep by itself: on each free RS-232 port it sends the
first message its driver sends anyway (the TriStar's link reset, the SmartPrep's serial-number request) and keeps the
port that answers as that instrument. It does so only when asked: choose *TriStar + SmartPrep* in the menu at the top
left (selected at the start when their last ports are there) and press *Connect*. *Files only* and the *Simulator* open no port. When runs were left on the instruments, LibreSorb connects by itself at the start.

## Command line

```
LibreSorbCLI simulate --name test --method full              # a simulated degas and analysis, results as JSON
LibreSorbCLI calc sample.smp --bet 0.05 0.30 --bjh adsorption   # results from a sample file (.smp, .json, a report as .XLS or .xlsx, or a CSV of P/P0, quantity)
LibreSorbCLI calc sample.smp --nldft silica-cyl-ads              # with an NLDFT pore-size distribution
LibreSorbCLI import sample.smp --out sample.json             # a sample file as LibreSorb's own sample
```

See [AGENTS.md](AGENTS.md) for the JSON output. `engine/` holds the Python reference implementation of the
calculations, which the C++ code was checked against.

## Build

C++17 and Qt 6 (Core, Gui, Widgets, SerialPort, Network). `cmake -S . -B build -G Ninja && cmake --build build &&
ctest --test-dir build`. On Debian or Ubuntu: `apt install qt6-base-dev qt6-serialport-dev`. The Windows XP build
is made on Linux with `packaging/xp/build-qt.sh` (once) and `packaging/xp/build-xp.sh`.

## Protocols

[protocols/tristar-3000.md](protocols/tristar-3000.md) and [protocols/smartprep.md](protocols/smartprep.md)
describe the serial links in our own words. The analyser's controller program is the manufacturer's: it is not,
and will not be, part of this repository or of the installers.

## About

C. André Ohlin, Umeå University. MIT licence.

Not affiliated with or endorsed by any instrument manufacturer; product names are used only to state compatibility.

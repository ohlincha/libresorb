# <img src="resources/icon.png" width="48" align="center"> LibreSorb

Open software for gas sorption: it degasses samples, measures isotherms, calculates surface area and pore size, and says which of the
results can be trusted.

![LibreSorb: an isotherm and its assessment (simulated)](docs/screenshots/results-assessment.png)

## Install

**[Download the latest release](https://github.com/ohlincha/libresorb/releases/latest)**

| System | File |
|---|---|
| Windows (64-bit) | `LibreSorb-…-Windows-x64-Setup.exe`. If Windows asks: *More info ▸ Run anyway* |
| Windows XP | `LibreSorb-…-WindowsXP-Setup.exe`, or the `.zip` to run without installing |
| macOS 12 or later | `LibreSorb-…-macOS-universal.dmg`. See [first start on macOS](docs/install.md#macos-first-start) |
| Debian 13, Ubuntu 24.04 | `.deb`, or `sudo apt install libresorb` from the [APT repository](https://ohlincha.github.io/apt) |

To look around without an instrument, choose *Simulator* in the instrument menu at the top left, or *File ▸ Load example samples*.

## Instruments

| Instrument | Does | Connection |
|---|---|---|
| TriStar 3000 | Analysis, three ports | RS-232 |
| SmartPrep | Degassing, six stations | RS-232 |

At the start LibreSorb asks only the ports the instruments used last, with status queries. **Find instrument** asks every serial port and lists what answered.

Close the manufacturer's software first: only one program can use a serial port.

The TriStar also needs its calibration file, which comes with the manufacturer's software. How LibreSorb finds it, and what
happens when a cable is pulled: [docs/instruments.md](docs/instruments.md).

## Use

1. **Degas**: choose a station, enter the sample, its mass and a degas programme, and press **Start**. When the heating has ended, turn the
   gas off and press **Clear**.
2. **Analysis**: put the degassed sample on a free port, enter its mass after degassing, choose a method and press **Start**. The isotherm
   grows on the screen.
3. **Results**: read the assessment, look at each calculation and change its fit range if needed. Click a point of the isotherm to leave it
   out. Export as CSV or PDF.

Runs go on in the instruments when LibreSorb is closed or the link breaks. LibreSorb takes them up again when it connects.

LibreSorb also opens sample files of the TriStar software (`.SMP`) and its reports saved as Excel, one at a time or a whole folder of `.SMP`.

Users sign in from a list, without a password, and each has a folder of samples and methods. The administrator has a password, and sees the
usage log and the settings.


## Driven from outside

Everything the window does can also be done from a script or an AI agent on the same computer: `LibreSorbCLI --remote COMMAND [arguments]`.
The window listens from the start; only the window opened first does. Start with `LibreSorbCLI --remote help` and `LibreSorbCLI --remote state`.

```
LibreSorbCLI --remote simulator on                # the instrument menu: Simulator
LibreSorbCLI --remote open sample.json            # a sample file (.SMP, .XLS, .xlsx, .json, CSV or text, AIF)
LibreSorbCLI --remote results bet_from 0.05       # a setting of the Results page
LibreSorbCLI --remote results nldft               # a result tab; values prints its numbers
LibreSorbCLI --remote report sample.pdf           # export FILE.csv, picture FILE.png the same way
LibreSorbCLI --remote wait 3600                   # until no degas or analysis runs, an hour at most
LibreSorbCLI --remote quit                        # asks while runs are in progress: quit --anyway
```

- Answers are JSON. Exit code 0 done, 1 refused or a question, 2 no window.
- A question of the program stays open in the window and is the answer, with its choices: `--remote dialog yes` answers it.
- Only this user can reach the window: a socket in a private folder of the user (Linux, macOS), a pipe of this user (Windows).
- One command at a time. An existing file is replaced only with `--replace`, and never written through a link.
- What the window refuses is refused here, too: a run on the instruments starts only as the window's **Start** starts it.
- While nobody is signed in, only the sign-in page can be used; `log` and plot pictures need a sign-in.
- While the window closes, or asks about closing, only `state` and `help` answer.

**Limits.** On an ordinary system the socket folder and the files written are protected against other users. On Windows a
written file takes the permissions of its folder. On Windows XP the pipe is restricted to the same user account, but it is not
refused to network clients signed in as that account.

## Calculations

| For | Methods |
|---|---|
| Surface area | BET (with the ISO 9277 criteria), single-point BET, Langmuir, t-plot, αs plot |
| Mesopores | BJH, BJH with the KJS correction for silicas, total pore volume, NLDFT |
| Micropores | t-plot, Dubinin–Radushkevich, Dubinin–Astakhov, MP method, NLDFT |
| Comparison | Overlay of up to 8 samples, f-ratio, heat of adsorption from two or more temperatures |

The **assessment** names the isotherm type (IUPAC 2015), says which results mean little for this sample, and what to change in the next
measurement. More, with the limits of each method: [docs/methods.md](docs/methods.md).

## What has been tried

| | Tried | Not yet |
|---|---|---|
| Calculations | BET, Langmuir, t-plot, BJH and Dubinin give the same numbers as the TriStar's own reports | MP method and αs plot against the TriStar's reports; NLDFT against published kernels or reference materials |
| TriStar 3000 | A complete run with three ports (version 0.9.8) | The versions after 0.9.15; *Finish now*: it is switched off there |
| SmartPrep | The simulator | Degassing on the instrument |

## From the command line

```
LibreSorbCLI simulate --name test --method full
LibreSorbCLI calc sample.smp --bet 0.05 0.30 --bjh adsorption
LibreSorbCLI calc sample.smp --nldft silica-cyl-ads
LibreSorbCLI import sample.smp --out sample.json
```

`calc` reads `.smp`, `.json`, reports as `.XLS` or `.xlsx`, CSV with P/P₀ and quantity, and AIF. All commands, also for AI assistants:
[AGENTS.md](AGENTS.md).

## Build

C++17, Qt 6 with Qt SerialPort (Debian, Ubuntu: `qt6-base-dev qt6-serialport-dev`) and CMake:

```
cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build
```

The Windows XP version is built on Linux with `packaging/xp/build-qt.sh` (once) and `packaging/xp/build-xp.sh`.

[What is new](CHANGELOG.md) · [Formulas and their sources](engine/README.md) · Protocols: [TriStar 3000](protocols/tristar-3000.md),
[SmartPrep](protocols/smartprep.md)

C. André Ohlin, Umeå University. MIT licence.

Not affiliated with or endorsed by any instrument manufacturer; product names are used only to state compatibility. The TriStar's controller
program belongs to its manufacturer and is not part of LibreSorb.

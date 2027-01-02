# LibreSorb for AI agents

`LibreSorbCLI` prints one JSON object per command, with `"ok": true` or `"ok": false` and `"error"`.

## Rules

1. The instruments are shared. Don't start, skip or stop a degas or an analysis unless the operator asks.
2. Version 0.2 is read-only on the real instruments: degas and analysis run only in the built-in simulator. The
   program refuses every command to the analyser and the degasser except status and version queries; don't try to
   work around it.
3. The analyser's controller program and the users' sample files are private: never copy them into a repository,
   an issue or a release.

## Commands

```
LibreSorbCLI simulate [--name NAME] [--mass G] [--method bet|full] [--data-root DIR]
LibreSorbCLI calc FILE [--bet LO HI] [--t-curve harkins-jura|halsey|broekhoff-de-boer|stsa|kjs] [--bjh adsorption|desorption]
                  [--bjh-model halsey|harkins-jura|kjs] [--mass G]
                  [--nldft auto|carbon-slit-eq|carbon-slit-ads|silica-cyl-eq|silica-cyl-ads] [--nldft-branch adsorption|desorption]
                  [--material carbon|silica|oxide|zeolite|mof|clay|iron-oxide|mineral|cellulose|polymer|other]
                  [--amount-unit cm3/g|mmol/g|mol/kg|mg/g] [--pressure-unit p/p0|mmHg|kPa|bar]
LibreSorbCLI import FILE.SMP|FILE.csv|FILE.aif [--out FILE.json] [--amount-unit U] [--pressure-unit U]
LibreSorbCLI version
```

- `simulate`: a degas and an analysis in the simulator, in a few milliseconds; the sample is saved under
  `<data-root>/guest/samples/` (in a temporary folder, removed afterwards, if not given). Output: the report (below) and `file`.
- `calc`: the report for a sample file: the analyser's `.smp`, its software's report set saved
  as `.XLS` or `.xlsx` (the results stated there: `stated_results`, against ours: `stated_comparison`), LibreSorb's `.json`, or a text file of
  `P/P0, quantity [, a|d]` (cm³/g STP; without the third column, the points after the highest P/P0 are the desorption branch; give `--mass` for the
  surface-in-the-tube check). A first line that names the columns (separated by tabs, semicolons or commas) is followed: P/P0 and the quantity
  by name, with pressure, saturation pressure, time, branch and `excluded` columns if there (LibreSorb's own CSV export reads back);
  mmol/g is converted, a mass (mg/g) or a unit not known is refused. UTF-8, UTF-16 and Latin-1; any line ends.
  Also an AIF (adsorption information file: `_adsorp_`/`_desorp_` loops with pressure, p0 and amount, units from `_units_…`).
  A text or AIF file opens as an imported sample (`imported_from` in the report). Nothing is asked: a quantity without a
  unit is cm³/g STP unless `--amount-unit` says otherwise, a first column "P" without a unit is P/P₀ unless `--pressure-unit`
  says otherwise; `notes` says which was taken.
- A file without an isotherm is an error (`"ok": false`), whatever its kind; `calc` never answers `ok` with 0 points.
- `import`: an `.smp` file (or an Excel report, a text/CSV isotherm, an AIF) as LibreSorb's sample (JSON), printed or written to `--out`.

## The report

| Key | Contents |
|---|---|
| `sample`, `id`, `mass_g`, `material`, `points` | the sample's name, id, mass, material (empty: not specified) and number of points |
| `bet` | `area_m2_g`, `area_err_m2_g`, `c`, `monolayer_cm3_g`, `r`, `points` |
| `single_point` | `area_m2_g`, `x` |
| `langmuir` | `area_m2_g`, `b_per_mmHg`, `r` |
| `t_plot` | `external_area_m2_g`, `micropore_area_m2_g`, `micropore_volume_cm3_g`, `points` |
| `total_pore_volume` | `volume_cm3_g`, `x` |
| `bjh` | `branch`, `volume_cm3_g`, `area_m2_g`, `average_diameter_nm`, `as` (as the TriStar calculates it), `small_pores` (a line when most pores lie below 10 nm, else empty) |
| `bjh_corrected` | the same, with the last step's film from the thickness curve (`as`: corrected) |
| `bet_area_kr_iso9277_m2_g` | krypton only, when the method's cross-section is not 0.202 nm²: the BET area with ISO 9277's 0.202 nm² |
| `alpha_s` | `external_area_m2_g`, `micropore_volume_cm3_g`, `r`, `points` |
| `dubinin_radushkevich` | `micropore_volume_cm3_g`, `micropore_volume_err_cm3_g`, `area_m2_g`, `energy_kj_mol`, `capacity_cm3_g_stp`, `exponent`, `r`, `points` |
| `dubinin_astakhov` | as above, plus `modal_width_nm`, `mean_width_nm`, `max_dv_dw_cm3_g_nm` |
| `nldft` | (with `--nldft`, or when the assessment lists NLDFT as suited) `kernel`, `kernel_title`, `pore_volume_cm3_g`, `micropore_volume_cm3_g` (below 2 nm), `mesopore_volume_cm3_g` (2–50 nm), `surface_area_m2_g`, `mode_nm`, `lambda`, `lambda_by_gcv`, `residual_cm3_g`, `points`, `distribution` (rows of `distribution_columns`) |
| `mp` | `micropore_volume_cm3_g`, `micropore_area_m2_g`, `remaining_area_m2_g` |
| `assessment` | list of `{action, text}`: findings (`action` false) and what to do (`action` true) |
| `iupac` | `type` (I, Ia, Ib, II, III, IVa, IVb, V, "I + II"), `hysteresis` (H1–H5, `none`, or empty without desorption), `reading`, `tentative`, `suited`, `not_suited`, `notes` |
| `hysteresis_loop` | `present`, `closes_at`, `forced_closure` (cavitation limit), `open` (never closes) |
| `bet_iso9277` | `criteria_met`, `criteria_failed` ("2, 4"), `ranges_meeting`, `suggested_from`, `suggested_to`, `suggested_area_m2_g`, `suggested_c`, `suggested_points` |
| `settings` | the fit ranges and choices used: `bet_from`, `bet_to`, `t_curve`, `t_from_A`, `t_to_A`, `tpv_at`, `bjh_branch`, `bjh_curve`, `bjh_from_nm`, `bjh_to_nm`, `alpha_s_curve`, `alpha_s_from`, `alpha_s_to`, `dubinin`, `dubinin_from`, `dubinin_to`, `dubinin_beta`, `astakhov_optimise`, `astakhov_exponent`, `mp_curve`, `mp_to`, `nldft_kernel`, `nldft_branch` |

Conventions (as the analyser's own reports): N₂ cross-section 0.162 nm², molar volume 22 414 cm³ STP,
liquid-density conversion 0.0015468, Kelvin adsorbate factor 9.53 Å; BJH on desorption includes the top
adsorption point.

## The open window

`LibreSorbCLI --remote COMMAND [arguments]` drives the window of the same user on the same computer (the window opened first).
Exit code: 0 done, 1 refused or a question, 2 no window. Start with `--remote help` (all commands, arguments, an example) and `--remote state`.
One command at a time: while one is carried out or the program closes, only `state` and `help` are answered.

- `degas`, `analysis`, `results` without arguments: the settings (with units) and buttons of the page. `results bet_from 0.05` sets one,
  `results bet` presses a button, `degas stages 1 2 120` fills a cell (row 1, column 2).
- `ok: false` with `choices`: one of them is the next command. A question of the program stays open in the window:
  `--remote dialog` shows it, `--remote dialog yes` answers it. Never answer a question about runs without asking the operator.
- `menu` lists all menu entries; `menu settings/appearance/dark` carries one out.
- `open FILE [--amount-unit U] [--pressure-unit U]`: as File ▸ Open, without its unit question; `notes` says which unit was taken.
- `export FILE.csv`, `report FILE.pdf`, `picture FILE.png`: an existing file needs `--replace`.
- What the window refuses is refused here, too: rules 1 and 2 above hold.
- `simulator on`: the simulator, to try the commands without the instruments.
- `wait [SECONDS]`: answers when no run is in progress (600 s without a number). `quit` asks while runs are in progress (`quit --anyway`).

## Window

The window must not need scrolling at 1536×864 (125 %). Screenshots for checks:
`LIBRESORB_SHOT=file.png,4,1229x660,MODE LIBRESORB_SHOT_USER=demo-user LibreSorb --demo --data-root DIR`
with MODE `degas[:station]`, `analysis[:port]`, `results[:tab[:sample]]`, `method`, `admin[:tab]`
(`LIBRESORB_SHOT_USER=admin`).

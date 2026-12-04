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
LibreSorbCLI calc FILE [--bet LO HI] [--t-curve harkins-jura|halsey|broekhoff-de-boer|stsa] [--bjh adsorption|desorption]
LibreSorbCLI import FILE.SMP [--out FILE.json]
LibreSorbCLI version
```

- `simulate`: a degas and an analysis in the simulator, in a few milliseconds; the sample is saved under
  `<data-root>/guest/samples/` (in a temporary folder, removed afterwards, if not given). Output: the report (below) and `file`.
- `calc`: the report for a sample file: the analyser's `.smp`, LibreSorb's `.json`, or a text file of
  `P/P0, quantity [, a|d]` (cm³/g STP; a falling P/P0 starts the desorption branch).
- `import`: an `.smp` file as LibreSorb's sample (JSON), printed or written to `--out`.

## The report

| Key | Contents |
|---|---|
| `sample`, `id`, `mass_g`, `points` | the sample's name, id, mass and number of points |
| `bet` | `area_m2_g`, `area_err_m2_g`, `c`, `monolayer_cm3_g`, `r`, `points` |
| `single_point` | `area_m2_g`, `x` |
| `langmuir` | `area_m2_g`, `b_per_mmHg`, `r` |
| `t_plot` | `external_area_m2_g`, `micropore_area_m2_g`, `micropore_volume_cm3_g`, `points` |
| `total_pore_volume` | `volume_cm3_g`, `x` |
| `bjh` | `branch`, `volume_cm3_g`, `area_m2_g`, `average_diameter_nm` |
| `alpha_s` | `external_area_m2_g`, `micropore_volume_cm3_g`, `r`, `points` |
| `dubinin_radushkevich` | `micropore_volume_cm3_g`, `micropore_volume_err_cm3_g`, `area_m2_g`, `energy_kj_mol`, `capacity_cm3_g_stp`, `exponent`, `r`, `points` |
| `dubinin_astakhov` | as above, plus `modal_width_nm`, `mean_width_nm`, `max_dv_dw_cm3_g_nm` |
| `mp` | `micropore_volume_cm3_g`, `micropore_area_m2_g`, `remaining_area_m2_g` |
| `settings` | the fit ranges and choices used: `bet_from`, `bet_to`, `t_curve`, `t_from_A`, `t_to_A`, `tpv_at`, `bjh_branch`, `bjh_curve`, `bjh_from_nm`, `bjh_to_nm`, `alpha_s_curve`, `alpha_s_from`, `alpha_s_to`, `dubinin`, `dubinin_from`, `dubinin_to`, `dubinin_beta`, `astakhov_optimise`, `astakhov_exponent`, `mp_curve`, `mp_to` |

Conventions (as the analyser's own reports): N₂ cross-section 0.162 nm², molar volume 22 414 cm³ STP,
liquid-density conversion 0.0015468, Kelvin adsorbate factor 9.53 Å; BJH on desorption includes the top
adsorption point.

## Window

The window must not need scrolling at 1536×864 (125 %). Screenshots for checks:
`LIBRESORB_SHOT=file.png,4,1229x660,MODE LIBRESORB_SHOT_USER=demo-user LibreSorb --demo --data-root DIR`
with MODE `degas[:station]`, `analysis[:port]`, `results[:tab[:sample]]`, `method`, `admin[:tab]`
(`LIBRESORB_SHOT_USER=admin`).

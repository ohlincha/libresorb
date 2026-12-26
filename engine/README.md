# engine/: LibreSorb calculation engine (Python reference implementation)

`sorbcalc.py` is our own implementation of the standard gas-sorption data reductions, written from the
published methods and the formula descriptions in the TriStar 3000 Operator's Manual V6.08, Appendix C
(pages C-1…C-33 = PDF p283–315). No vendor code, no vendor or sample data: the engine and its self-test are
publishable and meant to be ported to C++ (LibreSorb). Pure Python 3, stdlib only (`math`).

The engine was checked against instrument reports with a private checker (not in this
repository, because it reads users' data files).

    python3 sorbcalc.py                 # synthetic self-test

## Units and constants

x = P/P0, N = quantity adsorbed (cm³/g STP), thickness/diameter/radius in Å, areas m²/g, liquid volumes
cm³/g. Constants as printed in the manual (C-1, C-8): Avogadro 6.023e23, molar volume 22414 cm³ STP,
1e18 nm²/m². N2 defaults: cross-section 0.162 nm², density conversion factor D = 0.0015468 cm³ liquid per
cm³ STP, adsorbate property factor A = 9.53 Å (= 2γVm/RT for N2 at 77 K). With these the engine agrees
with the vendor reports to the printed digits.

## Functions

| Function | What | Source |
|---|---|---|
| `linfit(x, y)` | least squares y = Sx + I; standard errors of S and I (residual variance with n−2), correlation coefficient | standard; manual C-8 lists the outputs |
| `bet(x, N, csa)` | multipoint BET: B = x/((1−x)N) vs x; SA = CSA·NA/(22414·1e18·(S+I)); C = (S+I)/I; Vm (Qm) = 1/(S+I); SAerr = SA·√(Serr²+Ierr²)/(S+I) | Brunauer, Emmett, Teller, JACS 60, 309 (1938); manual C-8/C-9 |
| `bet_single_point(x, N, csa, near=0.3)` | SA = N(1−x)·CSA·NA/(22414·1e18) at the point nearest x = 0.3 | manual C-32 |
| `langmuir(p, N, csa)` | p/N vs p; SA = CSA·NA/(22414·1e18·S); Vm = 1/S; b = S/I; SAerr = SA·Serr/S | Langmuir, JACS 38, 2267 (1916), 40, 1361 (1918); manual C-9/C-10 |
| `t_halsey`, `t_harkins_jura`, `t_stsa`, `t_broekhoff_de_boer`, `thickness_curve(name, params)` | thickness curves in Å: Halsey t = p1·(p2/ln x)^p3 (3.54, −5, 0.333); Harkins–Jura t = (p1/(p2 − log x))^p3 (13.99, 0.034, 0.5); carbon-black STSA t = p1x² + p2x + p3 (0.88, 6.45, 2.98); Broekhoff–de Boer log x = p1/t² + p2·exp(p3·t) (−16.11, 0.1682, −0.1137), solved by bisection | Halsey, J. Chem. Phys. 16, 931 (1948); Harkins & Jura, J. Chem. Phys. 11, 431 (1943); ASTM D6556 (STSA); Broekhoff & de Boer, J. Catal. 9, 8 (1967); manual C-11 |
| `tplot(x, N, curve, params, tmin, tmax, sa_total, correction, density_conversion)` | N vs t for tmin ≤ t ≤ tmax; SAext = S·1e10·D/(F·1e6); Vmicro = I·D; SAmicro = SAtot − SAext (None when Vmicro < 0 or SAext > SAtot: the reports print `*`) | de Boer et al., J. Catal. 3/4 (1964/65); manual C-11/C-12 |
| `kelvin_radius(x, A, F)` | Rc = −A/((1+F) ln x) | Kelvin (Thomson), Phil. Mag. 42, 448 (1871); manual C-14 |
| `total_pore_volume(x, N, at, mode, …)` | V = N(x*)·D; mode `point` (use the given point), `nearest`, `interpolate` (linear); also the largest pore counted, Dmax = 2(Rkelvin(x*) + tHalsey(x*)) | Gurvich rule; manual C-32 (summary) |
| `average_pore_width(V, A)` | 4V/A in Å | manual C-32 |
| `select_decreasing(x, N, rule)` | the BJH point selection (below) | manual C-13 + interpretation |
| `bjh(x, N, branch, curve, params, A, F, density_conversion, dmin, dmax, …)` | BJH pore-size distribution: rows with interval boundaries, average diameter, incremental and cumulative volume and area, dV/dD, dV/dlogD, dA/dD, dA/dlogD; cumulative volume/area and 4V/A over dmin…dmax | Barrett, Joyner, Halenda, JACS 73, 373 (1951); manual C-13…C-19 |

| `dubinin(x, N, astakhov, exponent, optimise, beta, bath_K, csa, density)` | log10 N vs (log10 1/x)^n; W0 = 10^I·D; E = 2.303RT/(2.303\|S\|)^(1/n)/β; area = CSA·V0·NA/(22414·1e18). Astakhov: Medek distribution with k = 2.95977 nm³·kJ/mol (fitted to the reports), modal and mean width, max dV/dw; Γ by the manual's polynomial. With `optimise`, n in [1, 6] for the smallest intercept error | Dubinin & Radushkevich (1947); Dubinin & Astakhov (1971); Medek, Fuel 56, 131 (1977); manual C-23…C-28 |
| `akima(x, y, at)` | Akima spline | Akima, J. ACM 17, 589 (1970) |
| `mp_method(x, N, curve, step, density)` | MP: N vs t by Akima every 0.2 Å from the first point; the remaining area from the slopes (non-increasing), the volume of each step as area × mean t | Mikhail, Brunauer, Bodor, J. Colloid Interface Sci. 26, 45 (1968); manual C-29…C-31 |
| `alpha_s(x, N, curve, lo, hi, density)` | αs = t(x)/t(0.4) of the reference curve; external area = S/t(0.4)·1e4·D, micropore volume = I·D | Sing, in *Surface Area Determination* (1970) |

Dubinin and Astakhov: checked against the 16 reports with a result (DR to about 3e-6, DA to about 2e-5 with the
report's exponent). The analyser prints n = 1.0000 when "optimise" is set; we optimise as the manual describes,
so the exponent and the DA values differ from those reports. MP and αs: no report at hand has a result, so
they are unchecked; MP leaves out the manual's screening of outlying steps.

## Reading the isotherm (C++ only: src/core/assess.cpp; not in this Python reference yet)

- **ISO 9277 / Rouquerol criteria** for a BET range: (1) C > 0; (2) N(1 − x) rises over the whole range (from the
  first point up to its first maximum); (3) the P/P0 at which the isotherm reaches Nm lies inside the range; (4) that
  P/P0 and 1/(√C + 1) differ by at most 20 %. Suggested range (as BETSI, Osterrieth et al. 2022): every run of at
  least 3 consecutive points up to P/P0 0.35 meeting all four with r² ≥ 0.995; the one with the most points, then the
  closest monolayer pressures. The assessment says "the area stands" if that range's area is within 3 % of the one
  reported.
- **Loop**: present if desorption exceeds adsorption (interpolated) by more than max(1.5 % of the top, 0.05 cm³/g)
  at two or more points and by more than 3 % of the top somewhere. Closure: where the gap reaches zero below the
  open run. Forced (cavitation) for N2 at 70–82 K if it closes at P/P0 0.38–0.50 and the gap falls from half its
  height to zero within 0.06; for Ar at 82–92 K, 0.34–0.45.
- **IUPAC type** (Thommes et al., Pure Appl. Chem. 87, 1051, 2015): N(top) = N at P/P0 0.95 (condensation between
  particles often lifts the last points); f = N(0.1)/N(top); rise = (N(0.95) − N(0.90))/N(0.95), plateau if < 4 %,
  levelling if < 7 %; convex if N(0.1)/N(0.3) < 0.30 or 0 < C < 2.5. Step: the steepest interval with its middle
  at P/P0 0.15–0.6 (intervals wider than 0.005, both ends in 0.15–0.85), the run around it steeper than half of it;
  a step if that run holds ≥ 10 % of N(top) and its mean slope is more than twice the median slope after it (a
  Type II isotherm only steepens). I if f ≥ 0.7, plateau and no loop (Ia if N(0.05)/N(0.5) ≥ 0.9, else Ib); III or
  V (with loop and levelling) if convex; IV if a step (IVa with a loop closing within 0.1 above it, else IVb);
  "I + II" if f ≥ 0.4 without plateau; IVa if levelling with a loop; otherwise II. Checked by hand on SBA-15
  (IVa, H1), MCM-41 (IVb) and fibres (II). Loops: H3 (H4 if f ≥ 0.4)
  without plateau; else H5 for two separate steep stretches on desorption; H1 if both branches are steep (20–80 %
  of the loop within 0.12 / 0.15 in P/P0) and parallel; H2a/H2b if desorption is much steeper than adsorption, H2a
  at the cavitation limit. "Tentative" with fewer than 10 adsorption points, none below 0.1, or no point above 0.95.
- **Surface in the tube**: mass × BET area below 1 m² is flagged as too little for N2.
- **Small loop at high pressure**: a loop under 15 % of the top closing above P/P0 0.8 is condensation in voids wider
  than 2(r_Kelvin + t_Halsey) at the closure; BJH is then only an indication.
- **KJS** (Kruk, Jaroniec, Sayari, Langmuir 13, 6267, 1997, doi:10.1021/la970776m; checked against the paper):
  eq 9, pore radius = 2γV_L/(RT ln(p0/p)) + t + 0.3 nm (hemispherical meniscus, adsorption branch), γ = 8.88 mN/m,
  V_L = 34.68 cm³/mol, R = 8.314 J/(mol K), giving 9.58 Å at 77.35 K (the analyser's BJH uses 9.53 Å); eq 5,
  t(nm) = 0.1·[60.65/(0.03071 − log10 x)]^0.3968. Calibrated on MCM-41 for pore diameters of about 2–6.5 nm; the t
  formula is accurate for P/P0 0.1–0.95 (Jaroniec, Kruk, Olivier, Langmuir 15, 5410, 1999, doi:10.1021/la990136e,
  which tabulates the standard data for the whole range).

Not implemented yet: f-ratio (no formula pages), user thickness tables (.THK), BJH fixed pore-size tables (Akima interpolation, C-19…C-21)
and smoothed differentials, the quantity-adsorbed calculation from raw dosing data (C-1…C-6; currently in
`../tools/smp_read.py`, verified to 4 decimals; it belongs in the engine for the port).

## Interpretation decisions (all checked against the vendor reports)

General
1. **Which points.** Every calculation takes the points it is given. The checker passes the points that carry
   the calculation-assignment code in the .SMP (BET g, Langmuir h, t-plot i, BJH adsorption j, BJH
   desorption k, total pore volume d). These are the points listed in the vendor's report tables.
2. **Fit errors** are ordinary standard errors (n − 2 degrees of freedom); SA errors follow C-9/C-10, without
   the covariance of slope and intercept. In 2000 calculated isotherms with a scatter of 0.5 % of N (6 points, C = 100)
   the area scatters by 0.97, this formula gives 0.96, the one with the covariance 0.78 m²/g. The latter is right only when
   the scatter is the same everywhere on the BET line (1.29; 1.49 and 1.21). Two points: no error (NAN).

BET / Langmuir / single point
3. **Langmuir uses absolute pressure.** The manual (C-9) writes L = Prel/N, but the reports fit P/Q (mmHg·g/cm³)
   against P (mmHg): the slope (hence SA and Qm) is the same either way, the intercept and b are not. The
   checker passes P in mmHg.
4. **Langmuir b = slope/intercept** (1/mmHg). The manual's "b = YINT·VM" would have units of pressure; the
   printed b equals S/I.
5. **Single-point BET** uses the BET-assigned point closest to x = 0.3 (C-32).

t-plot
6. t limits are inclusive; the reports' default is Harkins–Jura, 3.5–5.0 Å, correction factor 1.000.
7. SAtot for the micropore area is the multipoint BET area (the report prints "Total Surface Area (BET)").
8. The micropore area is not given (`None`) when Vmicro < 0 or SAext > SAtot, as in the reports.

Total pore volume
9. The vendor does **not interpolate**: it uses the one measured point that carries the TPV assignment (the
   point closest to the requested P/P0, assigned when the pressure table is built). V = N·D. The printed
   "pores less than X diameter" is X = 2(Rkelvin + tHalsey) at that point's P/P0 with A = 9.53 Å (verified to
   1e-7). If that P/P0 ≥ 1 the report prints 0. `total_pore_volume(..., mode='interpolate')` is offered for
   LibreSorb's own use.
10. Average pore width (4V/A by BET) = 4·TPV/SA_BET; BJH average diameter = 4·Vcum/Acum.

BJH (manual C-13…C-19, with these readings)
11. **Branch order.** Adsorption data are reversed; the walk is always from high to low pressure. F (fraction of
    pores open at both ends) is used in the Kelvin equation and in Pavg for adsorption only; desorption uses
    F = 0 (C-14).
12. **Point selection** ("points which do not meet [strictly decreasing] are omitted", C-13):
    - points with N ≤ 0 are dropped (they cannot lie above the appended final point (0, 0)). Found on samples
      with negative quantity adsorbed (tiny areas); without this rule 168 of 191 such desorption reports
      disagreed, with it all agree;
    - **desorption**: start at the highest-P/P0 point (the desorption branch can start above the last
      adsorption point; then the latter is not used), then greedy: keep a point only if both P/P0 and N are
      below the last kept point;
    - **adsorption** (reversed order): keep a point if both P/P0 and N are below its immediate predecessor
      in the reversed list, whether or not the predecessor was kept (single pass, no cascade). This can keep
      a point above the last kept one; the interval then has a negative volume increment and is treated as
      wall thinning with a negative ΔTw, as the vendor does (it even prints rows with negative diameters).
    On the 395 same-stem pairs: greedy for adsorption disagreed in 22 of 320 reports, single pass in 3 (fixed
    by rule 17); single pass for desorption disagreed in 21 of 364, greedy in 2 (fixed by starting at the
    highest point).
13. (0, 0) is appended as the final point; in the final interval Tw(I+1) = 0, the thinning test applies as in
    any interval, and no new pores are opened.
14. **Wall-layer annulus of previously opened pores** uses the group's current average radius Davg_J/2:
    Vd = Σ Lp·π[(Davg_J/2 + ΔTw)² − (Davg_J/2)²]. The manual writes Rc_J (an interval-boundary radius); with
    the boundary radius almost no report agrees (≥1e-2 off), with Davg_J/2 all do.
15. **Average diameter of new pores** is computed from the *Kelvin radii* of the interval's two pressures,
    Davg = 2(Rk + Rk+1)·Rk·Rk+1/(Rk² + Rk+1²) with Rk = Rc(Pr_I). The manual says Rc_K, the last boundary
    radius, which after a wall-thinning-only interval has grown by ΔTw; with that reading groups following
    such intervals came out 0.2–0.5 nm too large. The printed interval boundaries are the adjusted
    boundary radii (2·Rc_K … 2·Rc_K+1, each grown by the later ΔTw).
16. Wall-thinning-only intervals (Vd > ΔVl): ΔTw = ΔVl/SAw with SAw = Σ π·Lp·Davg over all open groups
    (also those outside the reported size range).
17. **Reported range**: the contiguous run of groups from the first with Davg ≤ dmax to the last with
    Davg ≥ dmin (equivalent to "dmin ≤ Davg ≤ dmax" when Davg decreases monotonically; matters only for the
    negative-ΔTw rows of rule 12, which the vendor prints).
18. Incremental Vp = π·Lp·(Davg/2)²·1e-16, SA = π·Lp·Davg·1e-12 (Lp in cm/g, D in Å); dV/dD over the printed
    interval boundaries; dV/dlogD with log10.

Options kept for experiments: `bjh(..., decreasing='x'|'xN'|'xN-max'|'xN-prev', annulus_radius='boundary',
davg_upper='boundary', range_filter='strict', trace=[])`.

## Status of verification

Verified against 2555 vendor PDF reports (BET, Langmuir, t-plot with Harkins–Jura, BJH with Halsey on both
branches, total pore volume, single point, 4V/A; all at the reports' default options). Not verified because
no report uses them: Halsey/STSA/Broekhoff–de Boer in the t-plot, Harkins–Jura in BJH, F ≠ 0, non-default
thickness ranges or BJH size ranges, other adsorptives.

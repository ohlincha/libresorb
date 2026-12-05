# tools/nldft: NLDFT kernels for pore-size distributions

These are NLDFT (non-local density functional theory) kernels for N2 at 77.35 K. We computed them from scratch
with the code in this folder. The folder also holds the reference inversion that the C++ port in LibreSorb will
follow. No published or vendor kernel tables were used: only model parameters from the literature.

| File | Contents |
|---|---|
| `kernel.py` | DFT solver, kernel generator, checks (Python 3, numpy, scipy) |
| `invert.py` | pore-size distribution from an isotherm (NNLS with Tikhonov regularisation), self-test |
| `../../resources/kernels/n2-77-carbon-slit-ads.csv` | carbon slit pores, adsorption branch |
| `../../resources/kernels/n2-77-carbon-slit-eq.csv` | carbon slit pores, equilibrium branch |
| `../../resources/kernels/n2-77-silica-cyl-ads.csv` | silica cylindrical pores, adsorption branch |
| `../../resources/kernels/n2-77-silica-cyl-eq.csv` | silica cylindrical pores, equilibrium branch |

## Running

    python3 -I kernel.py                    # carbon slit kernels (writes ../../resources/kernels/)
    python3 -I kernel.py --geometry cyl     # silica cylinder kernels
    python3 -I kernel.py --validate         # bulk coexistence, surface tension, grid convergence
    python3 -I kernel.py --analyse [--geometry cyl]   # checks on the written kernel files
    python3 -I kernel.py --quick            # five widths, coarse pressure grid (smoke test, ~20 s)
    python3 -I invert.py --selftest         # inversion of a synthetic isotherm
    python3 -I invert.py iso.txt [--kernel FILE] [--select gcv|lcurve | --lambda L]

The scripts need numpy and scipy (tested with numpy 2.2 and scipy 1.15). Pore widths run in parallel, one per
process (`--jobs`, default all cores). Run times on the 8-core desktop, which was shared with other work:

| Run | Time |
|---|---|
| slit kernels, 91 widths × 167 pressures, both branches | 273 s |
| cylinder kernels, 70 diameters × 167 pressures | 2020 s (34 min) |
| `--validate` | about 45 s |
| `invert.py --selftest` | 2 s |

## Model

The model is a classical DFT of a one-component fluid of spheres. In the slit, the density ρ(z) depends on the
distance z from the plane of carbon centres of one wall:

    Ω[ρ] = F_id + F_hs + F_att + ∫ ρ(z) [V(z) − μ] dz            (per unit area of the slit)
    βF_id  = ∫ ρ (ln Λ³ρ − 1) dz
    βF_hs  = ∫ Φ_WB(n_α(z)) dz
    F_att  = ½ ∫∫ ρ(z) ρ(z') φ_att(|z − z'|) dz dz',   φ_att(z) = 2π ∫_|z|^rc u_att(r) r dr

- **Hard spheres:** Rosenfeld fundamental measure theory (FMT), White Bear version (Roth, Evans, Lang & Kahl,
  J. Phys.: Condens. Matter 14, 12063 (2002); Yu & Wu, J. Chem. Phys. 117, 10156 (2002)). Its bulk limit is
  Carnahan–Starling, the same as in Tarazona's smoothed density approximation (Tarazona, Phys. Rev. A 31,
  2672 (1985)). That approximation is used in the published NLDFT kernels of Lastoskie, Gubbins & Quirke
  (J. Phys. Chem. 97, 4786 (1993)) and of Ravikovitch, Vishnyakov & Neimark (Phys. Rev. E 64, 011602 (2001)).
  The bulk fluid is therefore identical; in inhomogeneous fluids the two functionals differ in the details of
  the packing.
- **Attraction:** mean field with the Weeks–Chandler–Andersen split of the Lennard-Jones potential:
  u_att = −ε_ff for r < 2^(1/6) σ_ff, Lennard-Jones up to the cut-off rc = 5 σ_ff, 0 beyond (not shifted).
- **Euler–Lagrange equation:** ln ρ(z) = βμ' − βV(z) − c_hs(z) − β∫ρ(z')φ_att(z − z')dz'. The equation is
  solved by Anderson mixing in ln ρ, with damped Picard steps when the iteration stalls. Convergence: the
  maximum residual in ln ρ is below 1e-9.

### Parameters

| | Value | Source |
|---|---|---|
| T | 77.35 K | |
| ε_ff/k, σ_ff, d_HS | 94.45 K, 0.3575 nm, 0.3575 nm | Ravikovitch, Vishnyakov, Neimark, PRE 64, 011602 (2001); Neimark, Ravikovitch, Vishnyakov, J. Phys.: Condens. Matter 15, 347 (2003) |
| cut-off | 5 σ_ff | same |
| carbon wall | Steele 10-4-3, ε_sf/k = 53.22 K, σ_sf = 0.3494 nm, ρ_s = 114 nm⁻³, Δ = 0.335 nm | Steele, Surf. Sci. 36, 317 (1973); ε_sf, σ_sf as Ravikovitch et al. (2001) |
| silica wall | one cylindrical layer of O sites, ε_sf/k = 147.3 K, σ_sf = 0.317 nm, 15.3 sites/nm² | Ravikovitch & Neimark, J. Phys. Chem. B 105, 6817 (2001) |

Slit wall potential: V(z) = V_sf(z) + V_sf(H_cc − z), with
V_sf(z) = 2πρ_s ε_sf σ_sf² Δ [⅖(σ_sf/z)¹⁰ − (σ_sf/z)⁴ − σ_sf⁴/(3Δ(z + 0.61Δ)³)].
The well depth for one wall is 1072 K (13.9 kT).

### Conventions

- **Pore width (slit):** internal width w = H_cc − 0.34 nm, where H_cc is the distance between the centre
  planes of the surface carbon atoms of the two walls.
- **Pore diameter (cylinder):** D = 2R_p − 0.276 nm, where R_p is the radius of the oxygen centres and
  0.276 nm is the diameter of an oxygen atom.
- **Relative pressure:** P0 is the model's own bulk liquid–vapour coexistence pressure at 77.35 K. For a given
  x the gas state is the vapour solution of P_model(ρ_g) = x·P0, using the mean-field Carnahan–Starling
  equation of state of the same functional, and μ = μ_model(ρ_g). So x is a ratio of model pressures, not
  exp(β(μ − μ0)). The latter is 0.3–3.4 % larger than x because the model vapour is not ideal (its
  compressibility factor at P0 is 0.966).
- **Amount:** the excess amount Γ = ∫ρ dz − ρ_g w (slit, per unit slit area). It is tabulated per m² of pore
  wall, with both walls counted: k = Γ/2, in cm³ STP/m², where 1 molecule/nm² = 0.037219 cm³ STP/m² (molar
  volume 22 413.97 cm³ STP/mol). For the cylinder the tabulated value is the excess per unit length divided by
  πD.
- **Use:** with A_i the wall area (m²/g) in pores of width w_i, N(x) = Σ A_i k_i(x) in cm³ STP/g. The pore
  volume is V = Σ A_i w_i/2 · 1e-3 cm³/g for slits and Σ A_i D_i/4 · 1e-3 cm³/g for cylinders.

### Grids

- **Slit widths:** 91 widths from 0.35 to 35 nm, log-spaced: 46 from 0.35 to 2 nm (ratio 1.039) and 45 from
  2 to 35 nm (ratio 1.066).
- **Cylinder diameters:** 70 diameters from 1 to 35 nm, log-spaced.
- **Relative pressures:** 167 points: 69 log-spaced from 1e-7 to 0.05, then steps of 0.01 up to 0.99, then
  0.992, 0.994 and 0.995.
- **Space:** step d_HS/40 = 0.00894 nm, the same in z and in r. The density is zero where βV > 40. Slit weight
  functions use the trapezoid rule, renormalised to their exact integrals so that the pore centre is consistent
  with the bulk.

### Branches

- **ads:** starts from the empty pore at x = 1e-7 and raises x, starting each state from the previous one.
  This is the metastable adsorption branch, which jumps where the film state disappears.
- **eq:** a desorption branch is computed from the filled pore at x = 0.995 downwards. At each x the file holds
  the state with the lower grand potential of the two branches.
- **Slow states:** if a state has not converged after 15 000 iterations, a candidate is also solved: the
  filled pore when adsorbing, the adsorption-branch state when desorbing. The candidate is accepted if the
  unconverged state had already moved 20 % of the way towards it in amount (5 % after a further 120 000
  iterations); otherwise the iteration goes on.
- **Unstable states:** Anderson mixing can also converge to an unstable stationary state, on the unstable part
  of a van der Waals loop. Every converged state is therefore tested with a second solution at μ + 1e-4 kT.
  If dN/dμ < 0, the state is replaced by the candidate.
- **Final slit run:** every state converged. The candidate was taken 6 times: 4 for slow adsorption-branch
  condensation in pores of 6.7–10.5 nm, and 2 for unstable states (0.58 and 1.92 nm).

## Validation

### Implementation checks (`--validate`)

- **Hard-wall contact theorem** (pure hard spheres, η = 0.35): contact density 76.16 (extrapolated) against
  βP = 76.16 nm⁻³.
- **Gibbs adsorption equation** (slit, w = 3 nm, x = 0.3–0.5, 41 states): the change in Ω is −13.3466 against
  −∫N dμ = −13.3472. This shows that the functional derivative is consistent with the free energy.
- **Bulk limit:** a uniform density in the periodic box and in the cylinder (after the symmetric
  renormalisation of the weight matrices) gives c(r) equal to the bulk excess chemical potential to 1e-8.

### Bulk fluid of the model

| | Model | Experiment (N2, 77.35 K) |
|---|---|---|
| ρ_l | 17.368 nm⁻³ = 0.8079 g/cm³ = 28.84 mmol/cm³ | 0.807 g/cm³ |
| ρ_g | 0.09906 nm⁻³ | |
| P0 | 102.22 kPa | 101.3 kPa |
| surface tension, planar liquid–vapour | 8.98 mN/m | 8.85 mN/m |

The Kelvin length γv_l/kT of the model is 0.484 nm. Mean-field attraction energy: a = ∫u_att d³r = −0.874 kT nm³.

### Grid convergence

Excess amount at d_HS/20, /40 and /80: per unit slit area for slits, per unit wall area for the cylinder.
The error is of second order; at d_HS/40 it is about 0.1 % (slit) and 0.03 % (cylinder).

| State | d/20 | d/40 | d/80 |
|---|---|---|---|
| slit 0.6 nm, x = 1e-5 | 7.6157 | 7.6154 | 7.6154 nm⁻² |
| slit 1.5 nm, x = 0.01 | 12.424 | 12.455 | 12.463 nm⁻² |
| slit 5 nm, x = 0.3 | 24.099 | 24.184 | 24.206 nm⁻² |
| slit 5 nm, x = 0.99 | 90.382 | 90.447 | 90.463 nm⁻² |
| cylinder 4 nm, x = 0.3 | 9.6243 | 9.6348 | 9.6380 nm⁻² |
| cylinder 4 nm, x = 0.9 | 18.194 | 18.200 | 18.201 nm⁻² |

### Film on a carbon wall (widest slit, 35 nm, adsorption branch)

The table gives Γ per wall, the equivalent liquid thickness t = Γ/ρ_l, and the standard thickness curves for
comparison. The statistical thickness 0.354 nm × Γ × 0.162 nm² agrees with t to 0.5 %.

| x | Γ (nm⁻²) | t = Γ/ρ_l (nm) | Harkins–Jura | Halsey | carbon black STSA |
|---|---|---|---|---|---|
| 1e-4 | 0.56 | 0.03 | 0.19 | 0.29 | 0.30 |
| 1e-3 | 5.24 | 0.30 | 0.21 | 0.32 | 0.30 |
| 0.01 | 6.17 | 0.355 | 0.27 | 0.37 | 0.31 |
| 0.05 | 6.76 | 0.389 | 0.32 | 0.42 | 0.33 |
| 0.1 | 7.42 | 0.427 | 0.37 | 0.46 | 0.36 |
| 0.2 | 10.91 | 0.628 | 0.44 | 0.52 | 0.43 |
| 0.3 | 12.08 | 0.696 | 0.50 | 0.57 | 0.50 |
| 0.4 | 12.98 | 0.747 | 0.57 | 0.62 | 0.57 |
| 0.5 | 14.50 | 0.835 | 0.65 | 0.68 | 0.64 |
| 0.6 | 17.41 | 1.002 | 0.74 | 0.76 | 0.72 |
| 0.7 | 19.04 | 1.096 | 0.86 | 0.85 | 0.79 |
| 0.8 | 23.34 | 1.344 | 1.03 | 1.00 | 0.87 |
| 0.9 | 29.54 | 1.701 | 1.32 | 1.28 | 0.95 |

- **Monolayer:** the monolayer forms in a steep, nearly first-order step at x ≈ 1.4–2.3e-4 and then levels off
  at 6.2 molecules/nm² at x ≈ 0.01. That is an area of 0.162 nm² per molecule, the conventional N2
  cross-section.
- **Layering:** further layering steps follow, the second at x ≈ 0.12–0.18 and smaller ones near 0.5, 0.75 and
  0.87. Mean-field DFT on a smooth, homogeneous graphite wall is known to give such steps; experimental N2
  isotherms on graphitised carbon at 77 K are much smoother. Because the second step falls inside the usual
  BET range, BET on the model film (0.05–0.30) gives 9.57 nm⁻² (0.105 nm² per molecule, C = 27). The plateau,
  not BET, is the right comparison for the monolayer.
- **Multilayer thickness:** at x = 0.4–0.8 the model film is 20–35 % thicker than the Harkins–Jura and Halsey
  curves and the carbon-black STSA curve. For example, at x = 0.4 it is 0.75 nm against 0.57–0.62 nm, and
  at x = 0.8 it is 1.34 nm against 0.87–1.03 nm. The trend with x is similar. We could not check whether the
  published NLDFT with Tarazona's functional and the same parameters gives a thinner film; this remains open
  (see Limitations).

### Pore filling against width (slit)

The table gives x at the largest step of the adsorption and equilibrium branches, and x where half the amount
at x = 0.995 is reached. "Kelvin+t" is the Kelvin equation for a slit (cylindrical meniscus) with the model's γ
and v_l, corrected by the model's own film thickness t(x): ln x = −γv_l / (kT (w/2 − t(x))). The last column is
the mass balance m = 2k(0.995)/(ρ_l w), the amount in the filled pore divided by liquid density × pore volume.

| w (nm) | step ads | step eq | half ads | half eq | Kelvin+t | m |
|---|---|---|---|---|---|---|
| 0.39 | (continuous) | (continuous) | ≤1e-7 | ≤1e-7 | | 1.117 |
| 0.50 | 1.1e-7 | 1.1e-7 | 1.8e-7 | 1.8e-7 | | 0.964 |
| 0.60 | 2.8e-6 | 2.8e-6 | 4.5e-6 | 4.5e-6 | | 1.241 |
| 0.70 | 1.3e-5 | 6.0e-6 | 1.4e-5 | 6.6e-6 | | 1.194 |
| 0.79 | 2.7e-5 | 1.5e-5 | 3.0e-5 | 1.7e-5 | | 1.093 |
| 1.00 | 7.1e-5 | 7.1e-5 | 2.9e-4 | 2.9e-4 | | 1.201 |
| 1.21 | 0.0082 | 0.0068 | 0.0029 | 0.0029 | | 1.134 |
| 1.53 | 0.055 | 0.038 | 0.050 | 0.041 | | 1.113 |
| 2.00 | 0.155 | 0.115 | 0.13 | 0.12 | | 1.115 |
| 2.58 | 0.415 | 0.255 | 0.29 | 0.26 | | 1.083 |
| 2.93 | 0.515 | 0.335 | 0.44 | 0.34 | | 1.074 |
| 4.03 | 0.795 | 0.515 | 0.66 | 0.52 | 0.615 | 1.054 |
| 5.90 | 0.945 | 0.705 | 0.87 | 0.71 | 0.757 | 1.035 |
| 8.11 | 0.985 | 0.795 | 0.95 | 0.80 | 0.833 | 1.024 |
| 11.9 | 0.985 | 0.875 | 0.96 | 0.88 | 0.893 | 1.014 |
| 16.3 | > 0.995 | 0.915 | | 0.92 | 0.926 | 1.009 |
| 23.9 | > 0.995 | 0.945 | | 0.95 | 0.952 | 1.004 |
| 35.0 | > 0.995 | 0.965 | | 0.97 | 0.969 | 1.001 |

- **Micropores** (w < 1 nm) fill at x < 3e-4. The narrowest (w ≤ 0.48 nm) are already more than half full at
  x = 1e-7, the lowest pressure in the kernel. Pores of 0.6–0.8 nm fill by a small first-order step, with a
  little hysteresis between the adsorption and equilibrium branches. From about 1.2 nm the filling moves to
  pressures above 1e-3, and from about 2 nm there is capillary condensation with hysteresis.
- **Mesopores:** the equilibrium transition lies below Kelvin+t, by 0.10 in x at 4 nm, 0.05 at 6 nm and 0.04
  at 8 nm. The gap narrows to 0.02, 0.01, 0.007 and 0.004 at 12, 16, 24 and 35 nm. This is the expected trend:
  the wall field (disjoining pressure) stabilises the condensed phase in narrow pores, and macroscopic
  thermodynamics is recovered in wide pores.
- **Adsorption branch:** it condenses near the spinodal of the film, far above the equilibrium transition (0.80
  against 0.52 at 4 nm, 0.985 against 0.80 at 8 nm). From about 15 nm the film is still metastable at 0.995, so
  these pores do not fill on the adsorption branch within the tabulated range. Strong adsorption–desorption
  hysteresis in slits is also a known feature of NLDFT (Lastoskie et al. 1993; Ravikovitch & Neimark).
- **Comparison with the published kernels** is qualitative: micropore filling below 1e-4 for w < 1 nm,
  condensation pressures near 0.1–0.2 at 2 nm, the approach to Kelvin above about 10 nm, and layering steps in
  the multilayer. All of this matches the behaviour reported for the Tarazona-based NLDFT of carbon slits. We
  did not compare against tabulated numbers from those papers.
- **Mass balance:** m → 1 for wide pores: 1.0008 at 35 nm, 1.004 at 24 nm, 1.024 at 8 nm. In micropores
  m = 1.1–1.24 (0.96 at 0.50 nm, where a single layer is squeezed), because the first layers are denser than the bulk liquid and the internal width H_cc − 0.34 nm
  is smaller than the space the molecules actually use. So in micropores the pore volume Σ A_i w_i/2 is up to
  20 % lower than the liquid-equivalent volume N·v_l. This is a property of the width convention, not a
  numerical error.

### Monotonicity

Every column of both slit files increases with x (checked); the smallest value is 1.5e-5 cm³ STP/m².

### Inversion self-test (`invert.py --selftest`)

- **Known distribution:** two log-normal peaks in dV/dlog w: 0.25 cm³/g at 0.8 nm (sd 0.07 in log10 w) and
  0.30 cm³/g at 6 nm (sd 0.10).
- **Synthetic data:** the isotherm is computed with the kernel at 71 pressures that are not kernel nodes (35
  log-spaced from 2e-6 to 0.09, then steps of 0.025 to 0.98), with 0.5 % Gaussian noise (seed 1).
- **Inversion:** with the same kernel. Because the data are made from the same kernel at kernel widths, this
  is a test of the algorithm and of its noise stability, not of the model ("inverse crime").

| Kernel | λ (GCV) | total V | micro V | meso V | modes | L2 error of dV/dlog w |
|---|---|---|---|---|---|---|
| eq | 0.63 | 0.5533 (true 0.5500) | 0.2496 (0.2500) | 0.3036 (0.3000) | 0.79, 5.90 nm | 2.6 % |
| ads | 0.63 | 0.5754 | 0.2491 | 0.3263 | 0.79, 6.28 nm | 13.9 % |

Wall areas agree to 0.2 % (734.8 against 735.9 m²/g). The L-curve corner (`--select lcurve`) gives λ = 0.50 and
the same result. Over the λ grid, the smallest error in the distribution is at λ ≈ 0.6, so GCV (the default)
finds it. Too small a λ (below 1e-3) gives spiky distributions with an error of about 40 %. With the adsorption
kernel the mesopore peak is broadened towards larger widths: adsorption-branch filling pressures of 6–12 nm
pores crowd into 0.94–0.99, where the data are sparse, so that branch carries less information about the
mesopore size.

## Inversion method (`invert.py`, reference for the C++ port)

- **Unknowns:** f_j = dV/dlog10 w at the kernel widths, f ≥ 0. The bin volume is V_j = f_j D_j, where D_j is
  the trapezoid weight on the log10 w axis. The wall area is A_j = gV_j/(w_j·1e-3).
- **Data:** the kernel is interpolated linearly in ln x to the measured pressures. Points outside the kernel's
  x range are dropped. The model is N = Bf with B_ij = k_j(x_i)·gD_j/(w_j·1e-3).
- **Problem:** minimise ‖Bf − N‖² + λ²‖Lf‖² subject to f ≥ 0, where L is the second-difference matrix. It is
  solved exactly as the NNLS problem of the augmented system [B; λsL] f = [N; 0] (Lawson–Hanson,
  `scipy.optimize.nnls`), with the scale s = ‖B‖_F/‖L‖_F so that λ is dimensionless.
- **Choice of λ:** λ is chosen on a log grid 1e-5…10 (61 values).
  - GCV (default): the minimum of n‖Bf − N‖²/(n − tr H)², where H is the influence matrix of the
    unconstrained regularised problem restricted to the non-zero components of f.
  - L-curve corner: the point of (log‖Bf − N‖, log‖Lf‖) farthest from the chord joining the ends of the
    curve. The finite-difference curvature was tried first; it picked a spurious corner, because NNLS makes the
    curve flat over several decades.

  Golub, Heath & Wahba, Technometrics 21, 215 (1979); Hansen, SIAM Rev. 34, 561 (1992).
- **Geometry:** the factor g in A = gV/w is 2 for slits and 4 for cylinders. It is read from the kernel's
  header (the word "cylindrical").

## Limitations

- **Untested:** the kernels have not been tested against measured isotherms.
- **Smooth walls:** the walls are smooth and homogeneous (10-4-3 graphite; one uniform layer of O sites), so
  layering steps are exaggerated. The steps show up in the kernel as structure at x ≈ 1.5e-4 and 0.12–0.18,
  which can give artefacts in micropore distributions; the well-known "gap" near 1 nm in NLDFT carbon
  distributions has the same origin. Corrugated or heterogeneous-surface models (for example QSDFT) are beyond
  this work.
- **Film thickness:** the multilayer film on carbon is 20–35 % thicker than the standard t-curves (above). The
  model parameters were fitted by their authors with Tarazona's functional; with FMT the inhomogeneous
  structure differs somewhat. We have not quantified how much of the difference comes from the functional.
- **Pressure range:** the kernel starts at x = 1e-7. Pores narrower than about 0.48 nm are already half full
  there, so their size is poorly resolved; isotherms rarely go lower.
- **Adsorption branch:** pores wider than about 15 nm do not fill on the adsorption branch below 0.995, and the
  position of the film spinodal is resolved only to the pressure step (0.01, or 0.002 near 0.99).
- **Interpolation:** the kernel is not smooth in x where it has steps (first-order transitions). Linear
  interpolation between pressure nodes smears a step over one interval.
- **Fluid model:** spherical N2 without a quadrupole. The fluid–oxide parameters for silica were fitted by
  their authors to MCM-41-type materials.
- **Pressure definition:** x is the ratio of model bulk pressures, not exp(β(μ − μ0)).
- **Silica parameters and diameter convention:** the fluid–oxide parameters (147.3 K, 0.317 nm, 15.3 nm⁻²)
  and D = 2R_p − 0.276 nm follow Ravikovitch & Neimark as we recall them. They should be checked against the
  paper before the silica kernel is used for reporting; the kernel is easy to regenerate (`N2_SILICA` in
  `kernel.py`). A real silica surface is amorphous and rough, so the layering step at x = 0.3–0.4 is a model
  artefact.
- **Cylinder run time:** the cylinder kernel takes about 8 times longer than the slit kernel, because slow
  transitions need the fallback described under Branches.

## Cylindrical silica pores

This is the second kernel, the same fluid in cylindrical silica pores. It was computed and checked like the
slit kernel; in the final run every state converged. The candidate was taken 24 times (slow condensation or
evaporation, mostly in pores wider than 6 nm) and once for an unstable state.

### Geometry and numerics

- **Grid:** the density ρ(r) is constant on radial cells of width dr = d_HS/40.
- **Hard spheres:** the FMT weighted densities are exact cell integrals of the volume and surface of a sphere
  inside a cylinder. They are computed by Gauss–Legendre quadrature along the axis over analytic
  circle–circle intersection areas, with n_v2 = −∂n_3/∂r.
- **Attraction:** the WCA potential integrated along the axis, averaged over the angle (512 points).
- **Bulk consistency:** the matrices A_ij = vol_i K_ij are symmetrised and scaled symmetrically (Sinkhorn
  iteration). After this, both the weighted densities and the functional derivative have the exact bulk limit
  for every cell, including those at the axis. Without the scaling, c(r) near the axis was off by 0.05 kT.
- **Wall:** one cylindrical layer of LJ sites, integrated exactly along the axis and numerically around the
  circumference. For R_p → ∞ it reduces to the Steele 10-4 potential (checked at R_p = 200 nm: within 0.25 %
  at 0.3–1 nm from the wall). At R_p = 6 nm the curved wall is 3–10 % more attractive than a flat one.
- **Parameters** as quoted in the table above, and D = 2R_p − 0.276 nm.

### Results

Film in the widest pore (35 nm, adsorption branch, per m² of wall), compared with the thickness curves:

| x | Γ (nm⁻²) | t = Γ/ρ_l (nm) | Harkins–Jura | Halsey |
|---|---|---|---|---|
| 1e-3 | 0.30 | 0.017 | 0.21 | 0.32 |
| 0.01 | 5.07 | 0.292 | 0.27 | 0.37 |
| 0.1 | 6.17 | 0.355 | 0.37 | 0.46 |
| 0.2 | 6.73 | 0.387 | 0.44 | 0.52 |
| 0.3 | 7.65 | 0.441 | 0.50 | 0.57 |
| 0.4 | 10.37 | 0.597 | 0.57 | 0.62 |
| 0.5 | 11.36 | 0.654 | 0.65 | 0.68 |
| 0.6 | 12.18 | 0.702 | 0.74 | 0.76 |
| 0.7 | 13.81 | 0.795 | 0.86 | 0.85 |
| 0.8 | 17.23 | 0.992 | 1.03 | 1.00 |
| 0.9 | 22.82 | 1.314 | 1.32 | 1.28 |

- **Monolayer:** it forms between x = 1e-3 and 1e-2 and reaches 6.2 molecules/nm² (0.162 nm² per molecule) at
  x ≈ 0.1.
- **Layering:** a second layering step lies at x = 0.3–0.4, and BET (0.05–0.30) is not meaningful for it
  (C < 0).
- **Multilayer:** from x = 0.4 to 0.9 the film is within 10 % of Harkins–Jura, the standard curve for oxide
  surfaces.

Pore filling (as for the slit). "Kelvin" is the hemispherical meniscus, ln x = −2γv_l/(kT(D/2 − t)), and
"Cohan" the cylindrical film meniscus on adsorption, ln x = −γv_l/(kT(D/2 − t)); both use the model's γ, v_l
and its own t(x) from the 35 nm pore. m = 4k(0.995)/(ρ_l D).

| D (nm) | step ads | step eq | Kelvin (eq) | Cohan (ads) | m |
|---|---|---|---|---|---|
| 1.00 | 1.1e-5 | 8.7e-6 | | | 1.058 |
| 1.51 | 1.3e-4 | 1.3e-4 | | | 1.089 |
| 1.95 | 0.046 | 0.038 | | | 1.072 |
| 2.53 | 0.145 | 0.125 | | | 1.077 |
| 2.95 | 0.245 | 0.195 | | | 1.066 |
| 4.02 | 0.455 | 0.365 | 0.491 | 0.679 | 1.053 |
| 6.07 | 0.655 | 0.575 | 0.656 | 0.790 | 1.035 |
| 7.85 | 0.765 | 0.675 | 0.727 | 0.845 | 1.027 |
| 11.9 | 0.865 | 0.795 | 0.821 | 0.900 | 1.016 |
| 16.2 | 0.905 | 0.855 | 0.869 | 0.928 | 1.011 |
| 24.4 | 0.945 | 0.905 | 0.915 | 0.954 | 1.005 |
| 35.0 | 0.965 | 0.935 | 0.941 | | 1.002 |

- **Hysteresis:** capillary condensation with hysteresis starts near D ≈ 2 nm; smaller pores fill continuously
  or by small steps below 1e-3.
- **Comparison with Kelvin and Cohan:** both the equilibrium transition and the adsorption step lie below the
  macroscopic Kelvin and Cohan values. At 4 nm they are 0.365 against 0.491 and 0.455 against 0.679. The gaps
  close for wide pores: at 24 nm, 0.905 against 0.915 and 0.945 against 0.954. Put the other way round, the
  Kelvin-based (BJH) analysis underestimates the size of a pore that condenses at a given x, by roughly
  1–1.5 nm for pores of 4–12 nm. This is the known result of NLDFT for MCM-41-type silicas (Ravikovitch & Neimark).
- **Comparison with Neimark & Ravikovitch, Micropor. Mesopor. Mater. 44–45 (2001) 697, Table 1 and Fig. 3**
  (checked 2026-12-05): the fluid parameters (94.45 K, 0.3575 nm, d_HS 0.3575 nm, cut at 5σ), the wall
  (ρ_S ε_sf/k = 22.53 K/Å² against our 15.3 nm⁻² × 147.3 K = 22.54 K/Å²; σ_sf 0.317 nm) and the diameter
  convention (internal diameter = D − 0.276 nm) are theirs. Read off their Fig. 3 (by eye, about ±0.02), their
  transitions lie 0.03–0.05 lower in P/P0 than ours: at 4 nm about 0.33 (equilibrium) and 0.42 (spinodal) against
  our 0.365 and 0.455; at 6 nm 0.52 and 0.62 against 0.575 and 0.655; at 12 nm 0.76 and 0.85 against 0.795 and
  0.865. The critical pore size (about 2 nm) agrees. Our kernel therefore gives pore sizes up to about 10 % smaller
  than theirs at the same pressure; likely causes are the temperature (77.35 against 77.4 K), our P0 (the model's
  own coexistence pressure) and the numerics of the spinodal. Not yet corrected.
- **Mass balance:** m → 1 for wide pores, 1.002 at 35 nm. In narrow pores m is 1.04–1.09, smaller than in
  carbon slits.
- **Monotonicity:** every column of both cylinder files increases with x (checked).

### Inversion self-test with the cylinder kernels

The known distribution has 0.30 cm³/g at 3 nm and 0.40 cm³/g at 8 nm (sd 0.06 and 0.08 in log10 D). The rest
is as for the slit test.

| Kernel | λ (GCV) | total V (true 0.700) | below / above 5 nm (true 0.303 / 0.397) | modes | L2 error |
|---|---|---|---|---|---|
| eq | 0.13 | 0.7026 | 0.3034 / 0.3992 | 2.95, 8.27 nm | 7.0 % |
| ads | 0.04 | 0.7043 | 0.3037 / 0.4006 | 3.11, 8.71 nm | 13.7 % |

The wall area agrees to 0.02 % (607.2 against 607.3 m²/g). The L-curve corner gives λ = 0.25 and an L2 error
of 5.8 % on the equilibrium kernel.

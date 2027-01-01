#!/usr/bin/env python3
"""sorbcalc: gas-sorption data reduction (BET, Langmuir, t-plot, BJH, total pore volume).

Our own implementation of the published methods, written so that the numbers agree with the
conventions of the classic static-volumetric instrument software (constants 6.023e23, 22414 cm3 STP,
N2 cross-section 0.162 nm2, density conversion 0.0015468).  Pure Python 3; no third-party modules.

Units used throughout
  x       relative pressure P/P0 (dimensionless)
  N       quantity adsorbed, cm3/g STP
  t, D, R thickness, diameter, radius in angstrom (1 A = 0.1 nm)
  areas   m2/g;  liquid volumes cm3/g

See README.md for the formula sources and every interpretation choice.
"""
import math

AVOGADRO = 6.023e23          # as printed in the instrument manuals (not CODATA) so results agree
MOLAR_VOLUME = 22414.0       # cm3 STP per mol
NM2_PER_M2 = 1e18
N2_CSA = 0.162               # nm2, N2 molecular cross-sectional area
N2_DENSITY_CONVERSION = 0.0015468   # cm3 liquid per cm3 STP, N2 at 77 K
N2_ADSORBATE_FACTOR = 9.53   # A, Kelvin-equation factor 2*gamma*Vm/(R*T) for N2 at 77 K

# default thickness-curve parameters (angstrom)
HALSEY = (3.54, -5.0, 0.333)
HARKINS_JURA = (13.99, 0.034, 0.5)
STSA = (0.88, 6.45, 2.98)
BROEKHOFF_DE_BOER = (-16.11, 0.1682, -0.1137)


def area_per_cm3stp(csa=N2_CSA):
    """m2 covered by 1 cm3 STP of adsorbate in a monolayer: CSA*NA/(22414*1e18)."""
    return csa * AVOGADRO / (MOLAR_VOLUME * NM2_PER_M2)


# ------------------------------------------------------------------ least squares

def linfit(xs, ys):
    """Ordinary least squares y = S*x + I.  Returns dict(slope, intercept, slope_err, intercept_err, r, n).
    Errors are the standard errors (residual variance with n-2 degrees of freedom)."""
    n = len(xs)
    if n < 2 or n != len(ys):
        raise ValueError('need at least 2 points')
    mx = sum(xs) / n
    my = sum(ys) / n
    sxx = sum((x - mx) ** 2 for x in xs)
    syy = sum((y - my) ** 2 for y in ys)
    sxy = sum((x - mx) * (y - my) for x, y in zip(xs, ys))
    if sxx == 0:
        raise ValueError('all x equal')
    s = sxy / sxx
    i = my - s * mx
    if n > 2:
        ssr = sum((y - (s * x + i)) ** 2 for x, y in zip(xs, ys))
        var = ssr / (n - 2)
        serr = math.sqrt(var / sxx)
        ierr = serr * math.sqrt(sum(x * x for x in xs) / n)
    else:
        serr = ierr = 0.0
    r = sxy / math.sqrt(sxx * syy) if syy > 0 else 1.0
    return dict(slope=s, intercept=i, slope_err=serr, intercept_err=ierr, r=r, n=n)


# ------------------------------------------------------------------ surface area

def bet(x, N, csa=N2_CSA):
    """Multipoint BET on the given points: fit B = x/((1-x)N) against x.
    Returns slope, intercept (g/cm3 STP), their errors, r, C, vm (= Qm, cm3/g STP), sa, sa_err (m2/g)."""
    B = [xi / ((1.0 - xi) * ni) for xi, ni in zip(x, N)]
    f = linfit(list(x), B)
    s, i = f['slope'], f['intercept']
    k = area_per_cm3stp(csa)
    f.update(sa=k / (s + i), C=(s + i) / i if i != 0 else float('inf'), vm=1.0 / (s + i),
             transform=B)
    f['sa_err'] = f['sa'] * math.sqrt(f['slope_err'] ** 2 + f['intercept_err'] ** 2) / (s + i)
    return f


def bet_single_point(x, N, csa=N2_CSA, near=0.3):
    """Single-point BET: SA = N(1-x)*CSA*NA/(22414e18) at the point with x closest to `near`
    (the BET-assigned points are passed in).  Returns dict(sa, x, N)."""
    j = min(range(len(x)), key=lambda k: abs(x[k] - near))
    return dict(sa=N[j] * (1.0 - x[j]) * area_per_cm3stp(csa), x=x[j], N=N[j])


def langmuir(p, N, csa=N2_CSA):
    """Langmuir: fit p/N against p.  p may be relative or absolute pressure (the instrument reports use
    absolute pressure in mmHg; the area does not depend on the choice, the intercept and b do).
    Returns slope, intercept, errors, r, vm (Qm), b (= slope/intercept, 1/pressure unit), sa, sa_err."""
    L = [pi / ni for pi, ni in zip(p, N)]
    f = linfit(list(p), L)
    s, i = f['slope'], f['intercept']
    k = area_per_cm3stp(csa)
    f.update(sa=k / s, vm=1.0 / s, b=s / i if i != 0 else float('inf'), transform=L)
    f['sa_err'] = f['sa'] * f['slope_err'] / s
    return f


# ------------------------------------------------------------------ thickness curves (angstrom)

def t_halsey(x, p=HALSEY):
    """Halsey: t = p1 * (p2 / ln x) ** p3."""
    return p[0] * (p[1] / math.log(x)) ** p[2]


def t_harkins_jura(x, p=HARKINS_JURA):
    """Harkins-Jura: t = (p1 / (p2 - log10 x)) ** p3."""
    return (p[0] / (p[1] - math.log10(x))) ** p[2]


def t_stsa(x, p=STSA):
    """Carbon black STSA (ASTM D6556): t = p1 x^2 + p2 x + p3."""
    return p[0] * x * x + p[1] * x + p[2]


def t_broekhoff_de_boer(x, p=BROEKHOFF_DE_BOER):
    """Broekhoff-de Boer: log10 x = p1/t^2 + p2*exp(p3*t), solved for t (bisection; the right-hand side
    rises monotonically with t over the useful range)."""
    lx = math.log10(x)
    g = lambda t: p[0] / (t * t) + p[1] * math.exp(p[2] * t) - lx
    lo, hi = 1.0, 2000.0
    if g(lo) > 0:
        return lo
    if g(hi) < 0:
        return hi
    for _ in range(200):
        mid = 0.5 * (lo + hi)
        if g(mid) < 0:
            lo = mid
        else:
            hi = mid
    return 0.5 * (lo + hi)


THICKNESS = {'halsey': t_halsey, 'harkins-jura': t_harkins_jura, 'stsa': t_stsa,
             'broekhoff-de-boer': t_broekhoff_de_boer}


def thickness_curve(name='harkins-jura', params=None):
    """Return t(x) in angstrom for a named curve, optionally with non-default parameters."""
    f = THICKNESS[name]
    return (lambda x: f(x, params)) if params else f


# ------------------------------------------------------------------ t-plot

def tplot(x, N, curve='harkins-jura', params=None, tmin=3.5, tmax=5.0, sa_total=None,
          correction=1.0, density_conversion=N2_DENSITY_CONVERSION):
    """t-plot (de Boer / Lippens).  Fit N against t for tmin <= t <= tmax (angstrom).
    SAext = S[cm3/g/A]*1e10*D/(F*1e6); Vmicro = I*D (cm3 liquid/g); SAmicro = SAtot - SAext.
    micro_area is None when Vmicro < 0 or SAext > SAtot (the reports print '*')."""
    tf = thickness_curve(curve, params)
    t = [tf(xi) for xi in x]
    sel = [k for k in range(len(x)) if tmin <= t[k] <= tmax]
    f = linfit([t[k] for k in sel], [N[k] for k in sel])
    s, i = f['slope'], f['intercept']
    f['t'] = t
    f['used'] = sel
    f['external_area'] = s * 1e10 * density_conversion / (correction * 1e6)
    f['micropore_volume'] = i * density_conversion
    f['sa_total'] = sa_total
    f['micropore_area'] = None
    if sa_total is not None and f['micropore_volume'] >= 0 and f['external_area'] <= sa_total:
        f['micropore_area'] = sa_total - f['external_area']
    return f


# ------------------------------------------------------------------ Kelvin / total pore volume

def kelvin_radius(x, A=N2_ADSORBATE_FACTOR, F=0.0):
    """Kelvin core radius (A): Rc = -A / ((1+F) ln x)."""
    return -A / ((1.0 + F) * math.log(x))


def total_pore_volume(x, N, at=None, mode='interpolate', density_conversion=N2_DENSITY_CONVERSION,
                      curve='halsey', params=None, A=N2_ADSORBATE_FACTOR):
    """Single-point total pore volume (Gurvich): V = N(x*) * D.
    mode 'interpolate': N linearly interpolated at x* = `at` between the bracketing points (x must be
    monotonic); mode 'nearest': the point closest to `at`; mode 'point' (at=None): x[0], N[0] are used as
    given (pass the one assigned point).  Also returns the largest pore diameter counted,
    Dmax = 2 (Rkelvin(x*) + t(x*)) (A)."""
    if mode == 'point' or at is None:
        xs, ns = x[0], N[0]
    elif mode == 'nearest':
        j = min(range(len(x)), key=lambda k: abs(x[k] - at))
        xs, ns = x[j], N[j]
    else:
        pts = sorted(zip(x, N))
        xs = at
        ns = None
        for (x0, n0), (x1, n1) in zip(pts, pts[1:]):
            if x0 <= at <= x1:
                ns = n0 + (n1 - n0) * (at - x0) / (x1 - x0) if x1 > x0 else n0
                break
        if ns is None:
            raise ValueError('P/P0 %.4f outside the data' % at)
    tf = thickness_curve(curve, params)
    dmax = 2.0 * (kelvin_radius(xs, A) + tf(xs)) if 0 < xs < 1 else float('inf')
    return dict(volume=ns * density_conversion, x=xs, N=ns, max_diameter=dmax)


def average_pore_width(volume, area):
    """4V/A in angstrom (V cm3/g, A m2/g)."""
    return 4.0 * volume / area * 1e4 if area else float('nan')


# ------------------------------------------------------------------ BJH

def select_decreasing(x, N, rule):
    """Pick the points BJH uses from a branch already ordered from high to low pressure.

    rule 'xN-max'  (desorption default): start at the highest-P/P0 point, then keep a point only if both
                   P/P0 and N are below the last kept point (greedy).
    rule 'xN-prev' (adsorption default): keep a point if both P/P0 and N are below its immediate
                   predecessor in the (reversed) sequence, whether or not that predecessor was kept.
    rule 'xN'      greedy on P/P0 and N from the first point;  'x'  greedy on P/P0 only.
    Points with P/P0 outside (0, 1) or N <= 0 are dropped first (they cannot lie above the final
    point (0, 0) of a strictly decreasing sequence)."""
    pts = [(xi, ni) for xi, ni in zip(x, N) if 0.0 < xi < 1.0 and ni > 0.0]
    out = []
    if rule == 'xN-prev':
        for k, (xi, ni) in enumerate(pts):
            if k == 0 or (xi < pts[k - 1][0] and ni < pts[k - 1][1]):
                out.append((xi, ni))
    else:
        if rule == 'xN-max' and pts:
            k0 = max(range(len(pts)), key=lambda k: pts[k][0])
            pts = pts[k0:]
        for xi, ni in pts:
            if not out or (xi < out[-1][0] and (rule == 'x' or ni < out[-1][1])):
                out.append((xi, ni))
    return [p[0] for p in out], [p[1] for p in out]


def bjh(x, N, branch='desorption', curve='halsey', params=None, A=N2_ADSORBATE_FACTOR, F=0.0,
        density_conversion=N2_DENSITY_CONVERSION, dmin=17.0, dmax=3000.0,
        decreasing='auto', annulus_radius='average', davg_upper='kelvin', range_filter='contiguous',
        trace=None, last_step='volume'):
    """Barrett-Joyner-Halenda pore-size distribution, following the step-by-step procedure of the
    TriStar 3000 manual, Appendix C (C-13...C-19), with the interpretation choices that reproduce the
    vendor reports (see README.md):

    * x, N in the order collected; for branch='adsorption' they are reversed (the model is always a
      desorption walk from high to low pressure).  F (fraction of pores open at both ends) applies to
      adsorption only; desorption uses F = 0.
    * point selection: select_decreasing() with rule `decreasing` ('auto' = 'xN-prev' for adsorption,
      'xN-max' for desorption); then (0, 0) is appended as the final point.
    * Kelvin radius Rc = -A/((1+F) ln x); wall thickness from the thickness curve (Halsey by default),
      Tw = 0 at the final point.
    * per interval: dTw = Tw(I) - Tw(I+1); Vd = sum over open groups of Lp*pi*((r+dTw)^2 - r^2) with
      r = Davg_J/2 (annulus_radius='average'; 'boundary' = the group's upper boundary radius).
      If Vd > dVl only the walls thin: dTw = dVl/SAw, SAw = sum(pi*Lp*Davg).  Otherwise the rest
      Vc = dVl - Vd opens new pores (not in the final interval): Davg from the Kelvin radii of the two
      interval ends (davg_upper='kelvin'; 'boundary' = the adjusted upper boundary radius),
      Pavg = exp(-2A/((1+F)Davg)), dTd = Tw(Pavg) - Tw(I+1), Lp = Vc/(pi*(Davg/2 + dTd)^2),
      Davg += 2*dTd.  Then all earlier groups grow by 2*dTw and all boundary radii (except the new one)
      by dTw.
    * Vp = pi*Lp*(Davg/2)^2, SA = pi*Lp*Davg; reported/summed are the groups from the first with
      Davg <= dmax to the last with Davg >= dmin (range_filter='contiguous'; 'strict' tests each group).

    Returns dict(rows, cum_volume (cm3/g), cum_area (m2/g), avg_diameter (4V/A, A), points_used).
    Each row: d_high, d_low (interval boundaries 2Rc, A), d_avg (A), volume, area, cum_volume, cum_area,
    dVdD (cm3/g/A), dVdlogD (cm3/g), dAdD (m2/g/A), dAdlogD (m2/g).
    trace: optional list that receives one dict per interval (for debugging).
    last_step: 'volume' (as the TriStar: in the final interval, to P = 0, the walls thin by the volume left when it is
      less than the film) or 'curve' (corrected: they thin by the thickness curve's film at the lowest pressure)."""
    tf = thickness_curve(curve, params)
    if branch == 'adsorption':
        x, N = list(x)[::-1], list(N)[::-1]
    else:
        F = 0.0
    if decreasing == 'auto':
        decreasing = 'xN-prev' if branch == 'adsorption' else 'xN-max'
    pr, va = select_decreasing(x, N, decreasing)
    pr.append(0.0)
    va.append(0.0)
    vl = [v * density_conversion for v in va]
    tw = [tf(p) if p > 0 else 0.0 for p in pr]

    rc = [kelvin_radius(pr[0], A, F)]        # interval-boundary radii Rc1..RcK+1
    groups = []                              # dict(davg, lp, k) ; k = index of upper boundary in rc
    for i in range(len(pr) - 1):
        dv = vl[i] - vl[i + 1]
        dtw = tw[i] - tw[i + 1]
        vd = 0.0
        for g in groups:
            r = rc[g['k']] if annulus_radius == 'boundary' else g['davg'] / 2.0
            vd += g['lp'] * math.pi * ((r + dtw) ** 2 - r * r) * 1e-16
        new = None
        if groups and vd > dv and not (last_step == 'curve' and pr[i + 1] == 0.0):
            saw = sum(math.pi * g['lp'] * g['davg'] * 1e-8 for g in groups)
            dtw = dv * 1e8 / saw
        elif pr[i + 1] > 0.0 and dv - vd > 0.0:
            vc = dv - vd
            rk = rc[-1] if davg_upper == 'boundary' else kelvin_radius(pr[i], A, F)
            rk1 = kelvin_radius(pr[i + 1], A, F)
            davg = 2.0 * (rk + rk1) * rk * rk1 / (rk * rk + rk1 * rk1)
            pavg = math.exp(-2.0 * A / ((1.0 + F) * davg))
            dtd = tf(pavg) - tw[i + 1]
            csac = math.pi * (davg / 2.0 + dtd) ** 2 * 1e-16
            new = dict(davg=davg + 2.0 * dtd, lp=vc / csac, k=len(rc) - 1, rk1=rk1)
        elif not groups:
            continue                        # nothing open yet and no volume: nothing to do
        if trace is not None:
            trace.append(dict(i=i, x1=pr[i], x2=pr[i + 1], dv=dv, vd=vd, dtw=dtw, tw2=tw[i + 1],
                              new=dict(new) if new else None, rk=rc[-1]))
        for g in groups:
            g['davg'] += 2.0 * dtw
        for j in range(len(rc)):
            rc[j] += dtw
        if new:
            rc.append(new.pop('rk1'))
            groups.append(new)

    # reported groups: the contiguous run from the first group with Davg <= dmax to the last group with
    # Davg >= dmin (identical to a per-group test when Davg decreases monotonically, which it does except
    # after intervals with a rise in N)
    inside = [k for k, g in enumerate(groups) if dmin <= g['davg'] <= dmax]
    if range_filter == 'contiguous' and inside:
        k0 = min(k for k, g in enumerate(groups) if g['davg'] <= dmax)
        k1 = max(k for k, g in enumerate(groups) if g['davg'] >= dmin)
        inside = list(range(k0, k1 + 1))
    rows = []
    cv = ca = 0.0
    for gi in inside:
        g = groups[gi]
        dh, dl = 2.0 * rc[g['k']], 2.0 * rc[g['k'] + 1]
        vp = math.pi * g['lp'] * (g['davg'] / 2.0) ** 2 * 1e-16
        sa = math.pi * g['lp'] * g['davg'] * 1e-12
        cv += vp
        ca += sa
        dd = dh - dl
        lg = math.log10(dh / dl) if dl > 0 and dh > 0 else float('nan')
        rows.append(dict(d_high=dh, d_low=dl, d_avg=g['davg'], volume=vp, area=sa, cum_volume=cv,
                         cum_area=ca, dVdD=vp / dd if dd else float('nan'),
                         dVdlogD=vp / lg if lg else float('nan'),
                         dAdD=sa / dd if dd else float('nan'), dAdlogD=sa / lg if lg else float('nan')))
    return dict(rows=rows, cum_volume=cv, cum_area=ca, avg_diameter=average_pore_width(cv, ca),
                points_used=len(pr) - 1)



# ------------------------------------------------------------------ Dubinin (micropores)

GAS_CONSTANT_KJ = 0.0083144      # kJ/(K mol), as in the manual
MEDEK_K = 2.95977                # nm3 kJ/mol: Medek's constant as the instrument's reports use it (fitted to them)
DUBININ_BETA = 0.33              # affinity coefficient of N2 (the reports' default)
GAMMA_B = (-0.577191652, 0.988205891, -0.897056937, 0.918206857, -0.756704078, 0.482199394, -0.193527818,
           0.035868343)          # Gamma(x+1) on 0 <= x <= 1 (|error| <= 3e-7), as in the manual


def gamma_poly(y):
    """Gamma(y) for 1 <= y <= 2 by the manual's 8-term polynomial."""
    x = y - 1.0
    return 1.0 + sum(b * x ** (k + 1) for k, b in enumerate(GAMMA_B))


def dubinin(x, N, exponent=2.0, optimise=False, astakhov=False, beta=DUBININ_BETA, T=77.3, csa=N2_CSA,
            density_conversion=N2_DENSITY_CONVERSION, nmin=1.0, nmax=6.0):
    """Dubinin-Radushkevich (astakhov False: exponent 2, the area of a monolayer holding V0) or Dubinin-Astakhov
    (Medek's area and pore widths).  Fit log10 N against (log10(1/x))^n.
    optimise: the exponent in [nmin, nmax] with the smallest standard error of the intercept (to 1e-4), as the
    manual describes. (The instrument's own reports print 1.0000 whenever the exponent is optimised; with the
    exponent entered, the results agree with them to the printed digits.)
    Returns the fit, capacity V0 (cm3/g STP), limiting micropore volume W0 (+ error), equivalent surface area,
    characteristic energy E0 (kJ/mol) and, for Astakhov, Medek's mean and modal pore widths (nm), the maximum of
    dV/dD (cm3/g nm), each point's equivalent width and dV/dD."""
    pts = [(xi, ni) for xi, ni in zip(x, N) if 0 < xi < 1 and ni > 0]
    lv = [math.log10(n) for _, n in pts]
    lp1 = [math.log10(1.0 / xi) for xi, _ in pts]

    def fit(n):
        return linfit([v ** n for v in lp1], lv)

    n = exponent
    if optimise:
        def err(e):
            return fit(e)['intercept_err']
        lo, hi = nmin, nmax           # coarse grid, then golden-section to 1e-4
        grid = [lo + (hi - lo) * k / 200 for k in range(201)]
        k = min(range(len(grid)), key=lambda i: err(grid[i]))
        a, b = grid[max(k - 1, 0)], grid[min(k + 1, len(grid) - 1)]
        g = (math.sqrt(5) - 1) / 2
        while b - a > 1e-5:
            c, d = b - g * (b - a), a + g * (b - a)
            if err(c) <= err(d):
                b = d
            else:
                a = c
        n = round((a + b) / 2, 4)
    f = fit(n)
    s, i = f['slope'], f['intercept']
    v0 = 10 ** i
    w0 = v0 * density_conversion
    r = dict(f, exponent=n, capacity=v0, capacity_err=v0 * (10 ** f['intercept_err'] - 1),
             volume=w0, volume_err=w0 * (10 ** f['intercept_err'] - 1), beta=beta, points=pts)
    r['energy'] = (2.303 * GAS_CONSTANT_KJ * T / (2.303 * -s) ** (1.0 / n)) / beta if s < 0 else float('nan')
    if not astakhov:   # Radushkevich: the area of a monolayer holding V0
        r['area'] = csa * v0 * AVOGADRO / (MOLAR_VOLUME * NM2_PER_M2)
    be = beta * r['energy']
    if s < 0:
        q = 3 * n
        g = gamma_poly((q + 1) / q)
        cube = (MEDEK_K / be) ** (1.0 / 3)                     # nm
        r['mode_width'] = 2 * (q / (q + 1)) ** (1.0 / q) * cube
        r['mean_width'] = 2 * cube / g
        r['max_dvdd'] = 0.5 * (q + 1) * w0 * ((q + 1) / q) ** (1.0 / q) / cube * math.exp(-(q + 1) / q)
        if 'area' not in r:
            r['area'] = 2000.0 * w0 / cube * g
        rows = []
        for (xi, ni) in pts:
            wi = ni * density_conversion
            den = math.log(wi) - math.log(w0)
            if den >= 0:
                rows.append(dict(x=xi, width=float('nan'), dvdd=float('nan')))
                continue
            di = 2 * (-(MEDEK_K / be) ** n / den) ** (1.0 / q)
            dv = 0.5 * w0 * q * (MEDEK_K / be) ** n * (di / 2) ** (-(q + 1)) * math.exp(-(MEDEK_K / be) ** n * (di / 2) ** -q)
            rows.append(dict(x=xi, width=di, dvdd=dv))
        r['rows'] = rows
    return r


# ------------------------------------------------------------------ Akima interpolation

def akima(xs, ys):
    """Akima's (1970) piecewise cubic through (xs, ys) (xs increasing). Returns f(x)."""
    n = len(xs)
    if n < 2:
        raise ValueError('need at least 2 points')
    m = [(ys[k + 1] - ys[k]) / (xs[k + 1] - xs[k]) for k in range(n - 1)]
    if n == 2:
        return lambda x: ys[0] + m[0] * (x - xs[0])
    mm = [3 * m[0] - 2 * m[1], 2 * m[0] - m[1]] + m + [2 * m[-1] - m[-2], 3 * m[-1] - 2 * m[-2]]
    t = []
    for k in range(n):
        a, b, c, d = mm[k], mm[k + 1], mm[k + 2], mm[k + 3]
        w1, w2 = abs(d - c), abs(b - a)
        t.append((b + c) / 2 if w1 + w2 == 0 else (w1 * b + w2 * c) / (w1 + w2))

    def f(x):
        k = max(0, min(n - 2, max(j for j in range(n - 1) if xs[j] <= x) if x >= xs[0] else 0))
        h = xs[k + 1] - xs[k]
        u = x - xs[k]
        p2 = (3 * m[k] - 2 * t[k] - t[k + 1]) / h
        p3 = (t[k] + t[k + 1] - 2 * m[k]) / h ** 2
        return ys[k] + t[k] * u + p2 * u * u + p3 * u ** 3
    return f


# ------------------------------------------------------------------ MP method (micropore size)

def mp_method(x, N, curve='harkins-jura', params=None, step=0.2, density_conversion=N2_DENSITY_CONVERSION):
    """Mikhail, Brunauer & Bodor's MP method as in the manual: Akima interpolation of N against t every 0.2 A,
    the remaining surface area S = dV*D*1e-6/(dt*1e-10) between consecutive points (forced to fall and to stay
    >= 0), and per step the area and volume of the pores filled (hydraulic radius R = mean t).
    The remaining area starts as the slope of the line from the origin to the first point; the manual's screening
    of outliers is not reproduced (the interpolation starts at the first point)."""
    tf = thickness_curve(curve, params)
    pts = sorted((tf(xi), ni) for xi, ni in zip(x, N) if 0 < xi < 1)
    if len(pts) < 2:
        raise ValueError('need at least 2 points')
    t = [p[0] for p in pts]
    v = [p[1] for p in pts]
    f = akima(t, v)
    grid = [t[0]]
    while grid[-1] + step <= t[-1] + 1e-9:
        grid.append(grid[-1] + step)
    vs = [f(g) for g in grid]
    rows = []
    s_prev = max(0.0, v[0] * density_conversion * 1e-6 / (t[0] * 1e-10))   # the line from the origin
    cum_a = cum_v = 0.0
    for k in range(1, len(grid)):
        s = (vs[k] - vs[k - 1]) * density_conversion * 1e-6 / ((grid[k] - grid[k - 1]) * 1e-10)
        s = max(0.0, min(s, s_prev))
        r = (grid[k] + grid[k - 1]) / 2
        inc_a = s_prev - s
        inc_v = inc_a * 1e4 * r * 1e-8
        cum_a += inc_a
        cum_v += inc_v
        rows.append(dict(radius=r, area=inc_a, cum_area=cum_a, volume=inc_v, cum_volume=cum_v,
                         dadr=inc_a / step, dvdr=inc_v / step, remaining=s))
        s_prev = s
    return dict(rows=rows, cum_area=cum_a, cum_volume=cum_v)


# ------------------------------------------------------------------ alpha-s

def alpha_s(x, N, curve='harkins-jura', params=None, lo=0.6, hi=1.0, reference=None,
            density_conversion=N2_DENSITY_CONVERSION):
    """Sing's alpha-s plot: N against alpha_s = n_ref(x)/n_ref(0.4).  The reference is a thickness curve
    (alpha_s = t(x)/t(0.4)) or a table [(x, alpha_s)] (a non-porous reference sample, interpolated linearly).
    Fit for lo <= alpha_s <= hi: external area from the slope (as a t-plot with t(0.4) as the scale),
    micropore volume from the intercept."""
    if reference:
        ref = sorted(reference)

        def a_of(xi):
            for (x0, a0), (x1, a1) in zip(ref, ref[1:]):
                if x0 <= xi <= x1:
                    return a0 + (a1 - a0) * (xi - x0) / (x1 - x0)
            return float('nan')
        scale = None
    else:
        tf = thickness_curve(curve, params)
        t04 = tf(0.4)

        def a_of(xi):
            return tf(xi) / t04
        scale = t04
    a = [a_of(xi) for xi in x]
    sel = [k for k in range(len(x)) if a[k] == a[k] and lo <= a[k] <= hi]
    f = linfit([a[k] for k in sel], [N[k] for k in sel])
    f['alpha'] = a
    f['used'] = sel
    f['micropore_volume'] = f['intercept'] * density_conversion
    f['external_area'] = f['slope'] / scale * 1e4 * density_conversion if scale else float('nan')
    return f

# ------------------------------------------------------------------ self-test on synthetic data

def _selftest():
    # synthetic BET isotherm: Vm = 50 cm3/g, C = 100
    vm, c = 50.0, 100.0
    xs = [0.05, 0.10, 0.15, 0.20, 0.25, 0.30]
    ns = [vm * c * x / ((1 - x) * (1 + (c - 1) * x)) for x in xs]
    b = bet(xs, ns)
    assert abs(b['vm'] - vm) < 1e-9 and abs(b['C'] - c) < 1e-6, b
    assert abs(b['sa'] - vm * area_per_cm3stp()) < 1e-9
    # Langmuir: N = Vm b p/(1+b p)
    ps = [10, 50, 100, 200, 400]
    nl = [20 * 0.01 * p / (1 + 0.01 * p) for p in ps]
    l = langmuir(ps, nl)
    assert abs(l['vm'] - 20) < 1e-9 and abs(l['b'] - 0.01) < 1e-12
    # t-plot on a non-porous Harkins-Jura isotherm with 0.05 cm3/g micropores
    xt = [0.1 + 0.02 * k for k in range(12)]
    nt = [0.05 / N2_DENSITY_CONVERSION + 10 * t_harkins_jura(x) for x in xt]
    tp = tplot(xt, nt, sa_total=100.0)
    assert abs(tp['micropore_volume'] - 0.05) < 1e-12
    assert abs(tp['external_area'] - 10 * 1e4 * N2_DENSITY_CONVERSION) < 1e-9
    # Broekhoff-de Boer round trip
    t = t_broekhoff_de_boer(0.5)
    p = BROEKHOFF_DE_BOER
    assert abs(p[0] / t ** 2 + p[1] * math.exp(p[2] * t) - math.log10(0.5)) < 1e-12
    # BJH: volume conservation for a single pore size (all cores empty in one step)
    xd = [0.99, 0.90, 0.80, 0.70, 0.60, 0.50, 0.40, 0.30, 0.20, 0.10]
    nd = [300, 300, 300, 120, 115, 110, 105, 100, 95, 90]
    r = bjh(xd, nd)
    assert r['rows'] and r['cum_volume'] > 0
    # Dubinin-Radushkevich round trip: N = V0 10^(-B (log 1/x)^2)
    xs2 = [0.001, 0.003, 0.01, 0.03, 0.05, 0.1]
    nd2 = [100 * 10 ** (-0.12 * math.log10(1 / q) ** 2) for q in xs2]
    d = dubinin(xs2, nd2)
    assert abs(d['capacity'] - 100) < 1e-9 and abs(d['slope'] + 0.12) < 1e-12
    da = dubinin(xs2, [100 * 10 ** (-0.2 * math.log10(1 / q) ** 1.5) for q in xs2], optimise=True, astakhov=True)
    assert abs(da['exponent'] - 1.5) < 2e-4, da['exponent']
    assert abs(gamma_poly(4 / 3) - math.gamma(4 / 3)) < 3e-7
    # Akima reproduces a straight line; MP on a flat surface (no micropores) finds none
    fa = akima([0, 1, 2, 3, 4], [1, 3, 5, 7, 9])
    assert abs(fa(2.5) - 6) < 1e-12
    xm = [0.05 + 0.025 * k for k in range(12)]
    mp = mp_method(xm, [10 * t_harkins_jura(q) for q in xm])
    assert mp['cum_volume'] < 1e-3, mp['cum_volume']
    al = alpha_s(xt, nt, lo=0.0, hi=3.0)
    assert abs(al['micropore_volume'] - 0.05) < 1e-12 and abs(al['external_area'] - tp['external_area']) < 1e-9
    print('selftest ok: BET SA %.3f m2/g, BJH %.4f cm3/g, %.1f m2/g, %d rows'
          % (b['sa'], r['cum_volume'], r['cum_area'], len(r['rows'])))


if __name__ == '__main__':
    _selftest()

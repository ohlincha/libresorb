#!/usr/bin/env python3
"""Pore-size distribution from an isotherm and an NLDFT kernel (reference implementation for LibreSorb).

    python3 -I invert.py --selftest                    # synthetic isotherm from a known distribution
    python3 -I invert.py ISOTHERM.txt [--kernel FILE] [--lambda L | --select gcv|lcurve]

ISOTHERM.txt: two columns, P/P0 and quantity adsorbed N (cm3 STP/g); '#' comments; comma or whitespace.

Kernel: CSV written by kernel.py. k_j(x) = excess amount per m^2 of pore wall (cm3 STP/m^2) for internal
width w_j; N(x) = sum_j A_j k_j(x) with A_j the wall area (m^2/g) in pores of width w_j;
pore volume V = sum_j A_j w_j/2 * 1e-3 (cm3/g) for slits; for cylinders V = sum_j A_j D_j/4 * 1e-3.

Method
------
Unknowns: f_j = dV/dlog10(w) at the kernel widths (cm3/g), f >= 0. Volume in the bin of node j:
V_j = f_j * D_j, D_j the trapezoid weight of node j on the log10(w) axis; A_j = g V_j/(w_j 1e-3) with g = 2
for slits and g = 4 for cylinders (w = D), taken from the kernel header.
Measured points: kernel interpolated linearly in ln(x) to each measured x (points outside the kernel's x
range are dropped). So N = B f with B_ij = k_j(x_i) * g D_j/(w_j 1e-3).

Regularised non-negative least squares (Tikhonov, second-difference smoothing of f):

    minimise ||B f - N||^2 + lam^2 ||L f||^2   subject to f >= 0,
    L = second-difference matrix (n-2 x n),

solved exactly as NNLS of the augmented system [B; lam L] f = [N; 0] (scipy.optimize.nnls, Lawson-Hanson).
lam is given relative to the scale s = ||B||_F / ||L||_F (lam_abs = lam * s).

Choice of lam (lam on a log grid 1e-5..10; default gcv)
  gcv:    generalised cross-validation (Golub, Heath, Wahba, Technometrics 21, 215 (1979)),
          GCV(lam) = n ||B f - N||^2 / (n - tr H)^2 with H the influence matrix of the unconstrained problem
          restricted to the free (non-zero) components of f (a standard approximation for NNLS); the minimum.
  lcurve: corner of the L-curve (log ||B f - N||, log ||L f||) (Hansen, SIAM Rev. 34, 561 (1992)), taken as
          the point farthest from the chord joining its two ends (a simple, robust corner locator; the
          finite-difference curvature is unreliable here because NNLS makes the curve piecewise flat).
  In the self-test both choose lam = 0.5-0.6, close to the value of smallest error in the distribution.
"""

import argparse
import math
import os
import sys

import numpy as np
from scipy import optimize

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_KERNEL = os.path.normpath(os.path.join(HERE, '..', '..', 'resources', 'kernels', 'n2-77-carbon-slit-eq.csv'))


def read_kernel(path):
    comments, rows, widths = [], [], None
    with open(path) as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            if line.startswith('#'):
                comments.append(line[1:].strip())
            elif widths is None:
                widths = np.array([float(v) for v in line.split(',')[1:]])
            else:
                rows.append([float(v) for v in line.split(',')])
    a = np.array(rows)
    return a[:, 0], widths, a[:, 1:], comments


def area_factor(comments):
    """Wall area per pore volume times width: 2 for slits (A = 2V/w), 4 for cylinders (A = 4V/D)."""
    return 4.0 if any('cylindrical' in c for c in comments) else 2.0


def read_isotherm(path):
    xs, ns = [], []
    with open(path) as f:
        for line in f:
            line = line.split('#')[0].replace(',', ' ').split()
            if len(line) >= 2:
                xs.append(float(line[0]))
                ns.append(float(line[1]))
    return np.array(xs), np.array(ns)


def log_weights(widths):
    lw = np.log10(widths)
    D = np.zeros_like(lw)
    D[1:] += np.diff(lw) / 2
    D[:-1] += np.diff(lw) / 2
    return D


def design(kx, widths, K, x, g=2.0):
    """B (n_points x n_widths) for measured x; returns B and the mask of usable points."""
    ok = (x >= kx[0]) & (x <= kx[-1])
    lx = np.log(kx)
    Ki = np.array([np.interp(np.log(x[ok]), lx, K[:, j]) for j in range(K.shape[1])]).T
    D = log_weights(widths)
    B = Ki * (g * D / (widths * 1e-3))[None, :]
    return B, ok


def second_diff(n):
    L = np.zeros((n - 2, n))
    for i in range(n - 2):
        L[i, i:i + 3] = [1, -2, 1]
    return L


def solve(B, N, lam_rel, L=None):
    n = B.shape[1]
    if L is None:
        L = second_diff(n)
    s = np.linalg.norm(B) / np.linalg.norm(L)
    A = np.vstack([B, lam_rel * s * L])
    b = np.concatenate([N, np.zeros(L.shape[0])])
    f, _ = optimize.nnls(A, b, maxiter=50 * n)
    return f, np.linalg.norm(B @ f - N), np.linalg.norm(L @ f), s


def gcv_value(B, N, f, lam_abs, L):
    free = f > 0
    n = B.shape[0]
    Bp = B[:, free]
    Lp = L[:, free]
    M = Bp.T @ Bp + lam_abs ** 2 * (Lp.T @ Lp)
    try:
        H = Bp @ np.linalg.solve(M, Bp.T)
    except np.linalg.LinAlgError:
        return np.inf
    r = np.linalg.norm(B @ f - N)
    return n * r * r / max(n - np.trace(H), 1e-9) ** 2


def choose_lambda(B, N, method='gcv', lams=None):
    if lams is None:
        lams = np.geomspace(1e-5, 10, 61)
    L = second_diff(B.shape[1])
    res, sem, gcv = [], [], []
    for lam in lams:
        f, r, e, s = solve(B, N, lam, L)
        res.append(r)
        sem.append(e)
        gcv.append(gcv_value(B, N, f, lam * s, L))
    res, sem, gcv = np.array(res), np.array(sem), np.array(gcv)
    if method == 'gcv':
        i = int(np.argmin(gcv))
    else:
        # corner: the point farthest from the chord joining the ends of the L-curve in log-log coordinates
        u = np.log(np.maximum(res, 1e-300))
        v = np.log(np.maximum(sem, 1e-300))
        p0, p1 = np.array([u[0], v[0]]), np.array([u[-1], v[-1]])
        dvec = (p1 - p0) / max(np.linalg.norm(p1 - p0), 1e-300)
        rel = np.stack([u - p0[0], v - p0[1]], axis=1)
        dist = rel[:, 0] * dvec[1] - rel[:, 1] * dvec[0]     # signed distance; corner lies below the chord
        i = int(np.argmax(dist))
    return lams[i], dict(lams=lams, res=res, sem=sem, gcv=gcv, index=i)


def summarise(widths, f, g=2.0):
    D = log_weights(widths)
    V = f * D
    A = g * V / (widths * 1e-3)
    return V, A


def invert(kx, widths, K, x, N, lam=None, method='gcv', g=2.0):
    B, ok = design(kx, widths, K, x, g)
    Nm = N[ok]
    info = None
    if lam is None:
        lam, info = choose_lambda(B, Nm, method)
    f, r, e, s = solve(B, Nm, lam)
    V, A = summarise(widths, f, g)
    return dict(f=f, V=V, A=A, lam=lam, residual=r, fit=B @ f, x=x[ok], N=Nm, info=info)


def report(widths, out, truth=None):
    print('lambda (relative) = %.3g   residual ||Bf - N|| = %.4g cm3/g   points = %d'
          % (out['lam'], out['residual'], len(out['x'])))
    cumV = np.cumsum(out['V'])
    cumA = np.cumsum(out['A'])
    print('%9s %14s %12s %12s' % ('w (nm)', 'dV/dlogw', 'cum V', 'cum S') + ('%14s' % 'true dV/dlogw' if truth is not None else ''))
    for j, w in enumerate(widths):
        line = '%9.3f %14.5f %12.5f %12.2f' % (w, out['f'][j], cumV[j], cumA[j])
        if truth is not None:
            line += '%14.5f' % truth[j]
        print(line)
    print('total pore volume %.4f cm3/g, surface area (pore walls) %.1f m2/g' % (cumV[-1], cumA[-1]))


def selftest(kernel_path, method):
    kx, widths, K, comments = read_kernel(kernel_path)
    g = area_factor(comments)
    lw = np.log10(widths)
    # known distribution: two log-normal peaks in dV/dlog10(w)
    peaks = [(0.8, 0.07, 0.25), (6.0, 0.10, 0.30)]     # (mode nm, sd in log10 w, volume cm3/g)
    if g == 4.0:                                       # cylinder kernel (1-35 nm)
        peaks = [(3.0, 0.06, 0.30), (8.0, 0.08, 0.40)]
    f_true = sum(v / (sd * math.sqrt(2 * math.pi)) * np.exp(-0.5 * ((lw - math.log10(m)) / sd) ** 2)
                 for m, sd, v in peaks)
    V_true, A_true = summarise(widths, f_true, g)
    # synthetic measurement at pressures that are not kernel nodes, 0.5 % noise (seeded)
    x = np.concatenate([np.geomspace(2e-6, 0.09, 35), np.arange(0.105, 0.99, 0.025)])
    B, ok = design(kx, widths, K, x, g)
    rng = np.random.default_rng(1)
    N_exact = B @ f_true
    N = N_exact * (1 + 0.005 * rng.standard_normal(N_exact.size))
    print('kernel: %s' % kernel_path)
    print('synthetic distribution: %s; noise 0.5 %% relative; %d points'
          % (', '.join('peak at %.1f nm (sd %.2f in log10 w, %.2f cm3/g)' % p for p in peaks), len(x)))
    out = invert(kx, widths, K, x[ok], N, method=method, g=g)
    report(widths, out, f_true)
    print('true: pore volume %.4f cm3/g, wall area %.1f m2/g' % (V_true.sum(), A_true.sum()))
    micro = widths < (2.0 if g == 2.0 else 5.0)
    print('below %.0f nm' % (2.0 if g == 2.0 else 5.0) + ': recovered %.4f, true %.4f cm3/g;  above: recovered %.4f, true %.4f cm3/g'
          % (out['V'][micro].sum(), V_true[micro].sum(), out['V'][~micro].sum(), V_true[~micro].sum()))
    for m, sd, v in peaks:
        sel = np.abs(lw - math.log10(m)) < 3 * sd
        jm = np.argmax(np.where(sel, out['f'], -1))
        print('peak %.1f nm: recovered mode %.3f nm' % (m, widths[jm]))
    rel = np.abs(out['V'].sum() - V_true.sum()) / V_true.sum()
    print('relative error of the total pore volume: %.2f %%' % (100 * rel))
    print('relative L2 error of dV/dlogw: %.3f' % (np.linalg.norm(out['f'] - f_true) / np.linalg.norm(f_true)))
    return out


def main():
    ap = argparse.ArgumentParser(description='NLDFT pore-size distribution (NNLS with Tikhonov regularisation)')
    ap.add_argument('isotherm', nargs='?')
    ap.add_argument('--kernel', default=DEFAULT_KERNEL)
    ap.add_argument('--lambda', dest='lam', type=float, default=None, help='relative regularisation parameter')
    ap.add_argument('--select', default='gcv', choices=['gcv', 'lcurve'])
    ap.add_argument('--selftest', action='store_true')
    args = ap.parse_args()
    if args.selftest:
        selftest(args.kernel, args.select)
        return
    if not args.isotherm:
        ap.error('give an isotherm file or --selftest')
    kx, widths, K, comments = read_kernel(args.kernel)
    x, N = read_isotherm(args.isotherm)
    out = invert(kx, widths, K, x, N, lam=args.lam, method=args.select, g=area_factor(comments))
    report(widths, out)


if __name__ == '__main__':
    main()

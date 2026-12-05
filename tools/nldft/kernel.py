#!/usr/bin/env python3
"""NLDFT kernels for N2 at 77.35 K: slit-shaped carbon pores and cylindrical silica pores (LibreSorb).

Computed from scratch; no published kernel tables are used. Run:

    python3 -I kernel.py                     # full kernel -> ../../resources/kernels/
    python3 -I kernel.py --quick             # coarse grid, a few widths (smoke test)
    python3 -I kernel.py --validate          # bulk, surface tension, dz convergence
    python3 -I kernel.py --analyse           # film, BET, filling pressures, Kelvin, mass balance (from CSV)
    python3 -I kernel.py --geometry cyl      # cylindrical silica pores (second kernel)
    python3 -I kernel.py --help

Model
-----
Classical density functional theory of a one-component fluid of spheres in a slit pore, density rho(z):

  F[rho] = F_id + F_hs + F_att
  F_id   = kT  Int rho(z) [ln(Lambda^3 rho(z)) - 1] dz                (per unit area)
  F_hs   = kT  Int Phi(n_a(z)) dz       Rosenfeld fundamental measure theory, White Bear version
                                        (Roth, Evans, Lang, Kahl, J. Phys.: Condens. Matter 14, 12063
                                        (2002); Yu & Wu, J. Chem. Phys. 117, 10156 (2002)); bulk limit is
                                        Carnahan-Starling. Hard-sphere diameter d_HS.
  F_att  = 1/2 Int Int rho(z) rho(z') phi_att(|z - z'|) dz dz'   mean field
  phi_att(z) = 2 pi Int_|z|^rc u_att(r) r dr   (planar integral of the pair potential)
  u_att  = WCA split of the Lennard-Jones potential (Weeks, Chandler, Andersen, J. Chem. Phys. 54, 5237
           (1971)): u_att = -eps_ff for r < 2^(1/6) sigma_ff, LJ for 2^(1/6) sigma_ff < r < rc,
           0 for r > rc = 5 sigma_ff (not shifted).

  Grand potential  Omega = F + Int rho(z) [V(z) - mu] dz ; Euler-Lagrange equation
  ln rho(z) = beta mu' - beta V(z) - c_hs(z) - beta Int rho(z') phi_att(z - z') dz'
  (mu' = mu - kT ln Lambda^3; Lambda drops out of everything reported).

  This is the Tarazona-type NLDFT of Lastoskie, Gubbins & Quirke (J. Phys. Chem. 97, 4786 (1993)) and
  Ravikovitch, Vishnyakov & Neimark (Phys. Rev. E 64, 011602 (2001)), with the hard-sphere part taken from
  FMT instead of Tarazona's smoothed density approximation (same Carnahan-Starling bulk).

Parameters (N2)
  eps_ff/k = 94.45 K, sigma_ff = 0.3575 nm, d_HS = 0.3575 nm, rc = 5 sigma_ff
      Ravikovitch, Vishnyakov, Neimark, Phys. Rev. E 64, 011602 (2001); Neimark, Ravikovitch, Vishnyakov,
      J. Phys.: Condens. Matter 15, 347 (2003).
  Carbon wall: Steele 10-4-3 potential for each graphite wall (Steele, Surf. Sci. 36, 317 (1973)):
      V_sf(z) = 2 pi rho_s eps_sf sigma_sf^2 Delta [ 2/5 (sigma_sf/z)^10 - (sigma_sf/z)^4
                                                     - sigma_sf^4 / (3 Delta (z + 0.61 Delta)^3) ]
      eps_sf/k = 53.22 K, sigma_sf = 0.3494 nm (Ravikovitch et al. 2001, carbon), rho_s = 114 nm^-3,
      Delta = 0.335 nm. Slit: V(z) = V_sf(z) + V_sf(H_cc - z).
  T = 77.35 K.

Pore width convention
  z is measured from the plane of carbon centres of the first wall; H_cc is the distance between the
  centre planes of the two surface carbon layers. The tabulated internal width is w = H_cc - 0.34 nm.

Amount adsorbed
  Excess amount per unit slit area  G = Int_0^Hcc rho(z) dz - rho_g w  (molecules nm^-2), rho_g the bulk gas
  density at the same mu. Tabulated: k = G/2 (per m^2 of pore wall, both walls counted) in cm3 STP m^-2
  (1 nm^-2 = 1e18/N_A mol m^-2; 22413.97 cm3 STP per mol).
  For wall areas A_i (m^2/g):  N(x) = Sum A_i k_i(x)   [cm3 STP/g],
                               pore volume V = Sum A_i w_i/2 * 1e-3 [cm3/g]  (w_i in nm).

Pressure
  P0 is the model's own bulk liquid-vapour coexistence pressure at 77.35 K. For a relative pressure x the bulk
  gas state is the vapour-branch solution of P_model(rho_g) = x P0 (mean-field + Carnahan-Starling equation
  of state); mu = mu_model(rho_g). Thus x is the ratio of the model's bulk pressures (not exp(beta(mu-mu0))).

Branches
  ads: from the empty pore at the lowest x, x increasing, each state started from the previous solution
       (metastable adsorption branch; jumps where the film state disappears).
  eq:  a desorption branch is computed from the filled pore at the highest x downwards; at each x the state
       with the lower grand potential (adsorption or desorption branch) is tabulated.
  A large transition in a wide pore (the pore filling or emptying over many nm) relaxes very slowly by
  fixed-point iteration. If a state has not converged after 15000 iterations, a candidate is solved (filled
  pore on the adsorption branch, the adsorption-branch state on the desorption branch); it is accepted only if
  the unconverged state has already moved at least 20 % of the way (in amount) from the previous state to the
  candidate. Otherwise the iteration continues (up to 120000 more iterations) and the test is repeated
  (5 %). Anderson mixing can also converge to an unstable stationary state (unstable part of a van der Waals
  loop); each converged state is tested by a second solution at mu + 1e-4 kT, and a state with dN/dmu < 0 is
  replaced by the candidate.

Numerics
  Uniform grid dz = d_HS/40 (default) placed symmetrically in the pore; rho = 0 where beta V > 40. Weight
  functions discretised by the trapezoid rule and renormalised to their exact integrals (bulk consistency).
  Anderson mixing on ln rho, with damped Picard steps when it stalls; convergence max |residual of ln rho|
  < 1e-9 (default). Units: nm, K, kT.

Cylindrical silica pores (--geometry cyl), second kernel
  Same fluid. Density rho(r) constant on radial cells of width dr = d_HS/40. FMT weighted densities from
  exact cell integrals (volume and surface of a sphere inside a cylinder, n_v2 = -dn_3/dr); attraction from
  the line-integrated WCA potential averaged over the angle. Weight matrices are symmetrised and scaled so
  that weighted densities and functional derivatives both have the exact bulk limit.
  Wall: one cylindrical layer of oxygen LJ sites at radius R_p, surface density rho_s = 15.3 nm^-2,
  eps_sf/k = 147.3 K, sigma_sf = 0.317 nm (Ravikovitch & Neimark, J. Phys. Chem. B 105, 6817 (2001));
  potential integrated exactly along the axis and numerically around the circumference (reduces to the
  Steele 10-4 potential for R_p -> infinity). Internal diameter D = 2 R_p - 0.276 nm (0.276 nm: oxygen
  diameter). Values per m^2 of pore wall = excess per unit length / (pi D); pore volume = A D/4 * 1e-3.
"""

import argparse
import datetime
import math
import multiprocessing as mp
import os
import sys
import time

import numpy as np
from scipy import optimize, signal

VERSION = 'libresorb-nldft 1.0'

KB = 1.380649e-23            # J/K
NA = 6.02214076e23           # 1/mol
VM_STP = 22413.97            # cm3 STP / mol (273.15 K, 101.325 kPa)
NM2_TO_CM3STP_M2 = 1e18 / NA * VM_STP   # molecules/nm2 -> cm3 STP/m2

N2_CARBON = dict(
    T=77.35, eps_ff=94.45, sigma_ff=0.3575, d_hs=0.3575, rc_sigma=5.0,
    eps_sf=53.22, sigma_sf=0.3494, rho_s=114.0, delta=0.335, width_offset=0.34,
)

N2_SILICA = dict(
    T=77.35, eps_ff=94.45, sigma_ff=0.3575, d_hs=0.3575, rc_sigma=5.0,
    eps_sf=147.3, sigma_sf=0.317, rho_s_area=15.3, width_offset=0.276,
)


# ---------------------------------------------------------------------------------------------- bulk
class Bulk:
    """Mean-field + Carnahan-Starling bulk fluid (same functional as the pore, uniform density)."""

    def __init__(self, p):
        self.p = p
        self.T = p['T']
        self.d = p['d_hs']
        s, e = p['sigma_ff'], p['eps_ff'] / self.T          # energies in kT
        rm, rc = 2 ** (1 / 6) * s, p['rc_sigma'] * s
        # a = Int u_att d3r  (kT nm3)
        a_core = -e * 4 * math.pi * rm ** 3 / 3
        a_tail = 4 * math.pi * 4 * e * (s ** 12 * (rm ** -9 - rc ** -9) / 9 - s ** 6 * (rm ** -3 - rc ** -3) / 3)
        self.a = a_core + a_tail

    def eta(self, rho):
        return math.pi / 6 * self.d ** 3 * rho

    def mu(self, rho):          # beta mu' (without ln Lambda^3)
        n = self.eta(rho)
        return math.log(rho) + (8 * n - 9 * n * n + 3 * n ** 3) / (1 - n) ** 3 + self.a * rho

    def P(self, rho):           # beta P  (nm^-3)
        n = self.eta(rho)
        return rho * (1 + n + n * n - n ** 3) / (1 - n) ** 3 + 0.5 * self.a * rho * rho

    def coexistence(self):
        # spinodals: dP/drho = 0
        rr = np.linspace(1e-4, 0.9 * 6 / math.pi / self.d ** 3, 20000)
        Pv = np.array([self.P(r) for r in rr])
        dP = np.diff(Pv)
        i1 = np.argmax(dP < 0)
        i2 = i1 + np.argmax(dP[i1:] > 0)
        sv, sl = rr[i1], rr[i2]

        def eqs(v):
            g, l = math.exp(v[0]), math.exp(v[1])
            return [self.P(g) - self.P(l), self.mu(g) - self.mu(l)]
        sol = optimize.fsolve(eqs, [math.log(sv * 0.05), math.log(sl * 1.3)], xtol=1e-12)
        self.rho_g0, self.rho_l0 = math.exp(sol[0]), math.exp(sol[1])
        self.P0 = self.P(self.rho_g0)
        self.mu0 = self.mu(self.rho_g0)
        self.spin_v = sv
        return self.rho_g0, self.rho_l0, self.P0

    def gas_at(self, x):
        """Vapour density with P = x P0 (vapour branch) and its beta mu'."""
        target = x * self.P0
        hi = self.rho_g0 * 1.0000001 if x <= 1 else self.spin_v
        lo = 1e-30
        rg = optimize.brentq(lambda r: self.P(r) - target, lo, hi, xtol=1e-300, rtol=1e-15, maxiter=500)
        return rg, self.mu(rg)

    def P0_kPa(self):
        return self.P0 * KB * self.T * 1e27 / 1e3


# --------------------------------------------------------------------------------------------- slit
def phi_wb3(n):
    """White Bear third-term factor g(n) and dg/dn, Phi3 = (n2^3 - 3 n2 nv2^2) g / (36 pi)."""
    g = np.empty_like(n)
    dg = np.empty_like(n)
    small = n < 0.02
    ns = n[small]
    k = np.arange(14)
    c = (k + 2) - 1.0 / (k + 2)
    g[small] = np.polyval(c[::-1], ns)
    dg[small] = np.polyval((c[1:] * k[1:])[::-1], ns)
    nb = n[~small]
    om = 1 - nb
    L = np.log(om)
    g[~small] = 1 / (nb * om * om) + L / (nb * nb)
    dg[~small] = (-1 / (nb * nb * om * om) + 2 / (nb * om ** 3) - 1 / (om * nb * nb) - 2 * L / nb ** 3)
    return g, dg


class Slit:
    """One slit pore (or a periodic box with no wall, for the free liquid-vapour interface)."""

    def __init__(self, p, bulk, H_cc=None, dz=None, periodic_L=None, wall='slit'):
        self.p, self.bulk = p, bulk
        T = p['T']
        d = p['d_hs']
        R = d / 2
        self.dz = dz if dz else d / 40
        nR = int(round(R / self.dz))
        self.dz = R / nR                       # R is an exact multiple of dz
        dz = self.dz
        self.nR = nR
        self.periodic = periodic_L is not None
        self.mirror = not self.periodic
        if self.periodic:
            M = int(round(periodic_L / dz))
            self.z = (np.arange(M) + 0.5) * dz
            self.V = np.zeros(M)
        else:
            self.H = H_cc
            M = int(math.floor(H_cc / dz))
            self.z = H_cc / 2 + (np.arange(M) - (M - 1) / 2) * dz
            self.V = self.wall(self.z) + (self.wall(H_cc - self.z) if wall == 'slit' else 0.0)
        self.M = M
        self.mask = self.V < 40.0

        # FMT weights (planar), trapezoid, renormalised
        x = np.arange(-nR, nR + 1) * dz
        cw = np.full(x.size, dz)
        cw[0] = cw[-1] = dz / 2
        w3 = math.pi * (R * R - x * x) * cw
        w3 *= (4 * math.pi * R ** 3 / 3) / w3.sum()
        w2 = 2 * math.pi * R * cw
        w2 *= (4 * math.pi * R * R) / w2.sum()
        wv = 2 * math.pi * x * cw
        wv *= (4 * math.pi * R ** 3 / 3) / (wv * x).sum()
        self.w3, self.w2, self.wv, self.R = w3, w2, wv, R

        # attraction kernel (kT nm^2 per molecule, times dz)
        s, e = p['sigma_ff'], p['eps_ff'] / T
        rm, rc = 2 ** (1 / 6) * s, p['rc_sigma'] * s
        nA = int(math.ceil(rc / dz))
        xa = np.arange(-nA, nA + 1) * dz
        ax = np.abs(xa)

        def I(r):   # Int_r^rc 4e(s^12 r^-11 - s^6 r^-5) dr
            return 4 * e * (s ** 12 * (r ** -10 - rc ** -10) / 10 - s ** 6 * (r ** -4 - rc ** -4) / 4)
        phi = np.where(ax < rm, 2 * math.pi * (-e * (rm * rm - ax * ax) / 2 + I(rm)),
                       2 * math.pi * I(np.clip(ax, rm, rc)))
        phi[ax >= rc] = 0.0
        ca = np.full(xa.size, dz)
        phi = phi * ca
        phi *= bulk.a / phi.sum()
        self.phi = phi
        self.nA = nA

    def wall(self, z):
        p = self.p
        es = p['eps_sf'] / p['T']
        s, rs, D = p['sigma_sf'], p['rho_s'], p['delta']
        z = np.maximum(z, 0.05)
        return 2 * math.pi * rs * es * s * s * D * (0.4 * (s / z) ** 10 - (s / z) ** 4
                                                    - s ** 4 / (3 * D * (z + 0.61 * D) ** 3))

    # convolution helpers: forward (rho -> weighted density, extended grid) and back (extended -> grid)
    def _fwd(self, f, w, n):
        if self.periodic:
            return self._circ(f, w)
        return signal.oaconvolve(f, w, mode='full') if w.size > 64 else np.convolve(f, w, mode='full')

    def _back(self, g, w):
        if self.periodic:
            return self._circ(g, w[::-1])
        wr = w[::-1]
        return signal.oaconvolve(g, wr, mode='valid') if w.size > 64 else np.convolve(g, wr, mode='valid')

    def _circ(self, f, w):
        M = f.size
        K = (w.size - 1) // 2
        k = np.zeros(M)
        idx = np.arange(-K, K + 1) % M
        np.add.at(k, idx, w)
        return np.real(np.fft.ifft(np.fft.fft(f) * np.fft.fft(k)))

    def functional(self, rho, need_omega=False):
        """Returns c(z) = d(beta F_ex)/d rho on the grid (and beta F_ex per area if asked)."""
        n3 = self._fwd(rho, self.w3, self.nR)
        n2 = self._fwd(rho, self.w2, self.nR)
        nv = self._fwd(rho, self.wv, self.nR)
        if n3.max() >= 1.0:
            return None, None
        n3 = np.maximum(n3, 0.0)
        R = self.R
        om = 1 - n3
        L = np.log(om)
        g, dg = phi_wb3(n3)
        q = 1 / (36 * math.pi)
        t3 = n2 ** 3 - 3 * n2 * nv * nv
        d2 = -L / (4 * math.pi * R * R) + 2 * n2 / (4 * math.pi * R * om) + (3 * n2 * n2 - 3 * nv * nv) * g * q
        dv = -2 * nv / (4 * math.pi * R * om) - 6 * n2 * nv * g * q
        d3 = n2 / (4 * math.pi * R * R * om) + (n2 * n2 - nv * nv) / (4 * math.pi * R * om * om) + t3 * dg * q
        c = self._back(d2, self.w2) + self._back(d3, self.w3) + self._back(dv, self.wv)
        att = self._fwd(rho, self.phi, self.nA)
        if not self.periodic:
            att = att[self.nA:self.nA + self.M]
        c = c + att
        F = None
        if need_omega:
            Phi = (-n2 / (4 * math.pi * R * R) * L + (n2 * n2 - nv * nv) / (4 * math.pi * R * om) + t3 * g * q)
            F = Phi.sum() * self.dz + 0.5 * (rho * att).sum() * self.dz
        return c, F

    def omega(self, rho, mu):
        c, Fex = self.functional(rho, need_omega=True)
        r = rho[rho > 0]
        Fid = (r * (np.log(r) - 1)).sum() * self.dz
        Vm = np.where(self.mask, self.V, 0.0)
        return Fid + Fex + ((Vm - mu) * rho).sum() * self.dz

    def solve(self, mu, rho0, tol=1e-9, maxit=200000, m_hist=10, beta=0.15, symmetric=True, stall=1000,
              picard_steps=2000):
        """Anderson-mixed iteration of the Euler-Lagrange equation in ln rho. Returns (rho, iterations)."""
        mask = self.mask
        Vm = self.V[mask]
        rho = np.where(mask, rho0, 0.0)
        x = np.log(np.maximum(rho[mask], 1e-300))
        x = np.maximum(x, -600.0)

        def G(xv):
            r = np.zeros(self.M)
            r[mask] = np.exp(xv)
            if symmetric and self.mirror:
                r = 0.5 * (r + r[::-1])
            c, _ = self.functional(r)
            if c is None:
                return None
            return mu - Vm - c[mask]

        X, F = [], []
        it = 0
        gx = G(x)
        while gx is None:          # overpacked start: dilute
            x = x - 0.5
            gx = G(x)
        best, best_it, picard = np.inf, 0, 0
        while it < maxit:
            it += 1
            f = gx - x
            err = np.abs(f).max()
            if err < tol:
                break
            # stall (typically: the previous branch has disappeared and the state must move far):
            # damped Picard steps, which go downhill in Omega, then Anderson again
            if err < 0.9 * best:
                best, best_it = err, it
            elif it - best_it > stall and picard == 0:
                picard, best, best_it = picard_steps, np.inf, it + picard_steps
                X, F = [], []
            if picard > 0:
                picard -= 1
                step = 0.01 * f
                X, F = [], []
            else:
                X.append(x.copy())
                F.append(f.copy())
            if len(X) > m_hist + 1:
                X.pop(0)
                F.pop(0)
            if picard > 0:
                pass
            elif len(X) > 1:
                dX = np.array([X[i + 1] - X[i] for i in range(len(X) - 1)]).T
                dF = np.array([F[i + 1] - F[i] for i in range(len(F) - 1)]).T
                A = dF.T @ dF
                A += 1e-12 * np.trace(A) * np.eye(A.shape[0]) + 1e-300
                try:
                    gam = np.linalg.solve(A, dF.T @ f)
                except np.linalg.LinAlgError:
                    gam = np.zeros(dF.shape[1])
                step = beta * f - (dX + beta * dF) @ gam
            else:
                step = beta * f
            smax = np.abs(step).max()
            if smax > 1.0:
                step *= 1.0 / smax
            xn = x + step
            gn = G(xn)
            tries = 0
            while gn is None and tries < 30:
                step *= 0.5
                xn = x + step
                gn = G(xn)
                tries += 1
                X, F = [], []
            if gn is None:
                raise RuntimeError('solver failed (packing)')
            x, gx = xn, gn
            if not np.all(np.isfinite(x)):
                raise RuntimeError('solver diverged')
        r = np.zeros(self.M)
        r[mask] = np.exp(x)
        if symmetric and self.mirror:
            r = 0.5 * (r + r[::-1])
        return r, it, err

    def amount(self, rho):
        return rho.sum() * self.dz


# ------------------------------------------------------------------------------------------ cylinder
def _lens(d, a, b):
    """Intersection area of a circle of radius a (centre 0) and radius b (centre at distance d)."""
    d = np.asarray(d, float)
    a, b = np.broadcast_arrays(np.asarray(a, float), np.asarray(b, float))
    out = np.zeros(np.broadcast(d, a, b).shape)
    d, a, b = np.broadcast_arrays(d, a, b)
    inside = d <= np.abs(a - b)
    out[inside] = math.pi * np.minimum(a, b)[inside] ** 2
    part = (~inside) & (d < a + b)
    dd, aa, bb = d[part], a[part], b[part]
    c1 = np.clip((dd * dd + aa * aa - bb * bb) / (2 * dd * aa), -1, 1)
    c2 = np.clip((dd * dd + bb * bb - aa * aa) / (2 * dd * bb), -1, 1)
    k = np.maximum((-dd + aa + bb) * (dd + aa - bb) * (dd - aa + bb) * (dd + aa + bb), 0)
    out[part] = aa * aa * np.arccos(c1) + bb * bb * np.arccos(c2) - 0.5 * np.sqrt(k)
    return out


def _lens_db(d, a, b):
    """d(lens)/db = length of the arc of circle b inside circle a."""
    d, a, b = np.broadcast_arrays(np.asarray(d, float), np.asarray(a, float), np.asarray(b, float))
    out = np.zeros(d.shape)
    full = (d <= a - b)                       # circle b entirely inside a
    out[full] = 2 * math.pi * b[full]
    part = (d > np.abs(a - b)) & (d < a + b)
    dd, aa, bb = d[part], a[part], b[part]
    c2 = np.clip((dd * dd + bb * bb - aa * aa) / (2 * dd * bb), -1, 1)
    out[part] = 2 * bb * np.arccos(c2)
    return out


def _lens_dd(d, a, b):
    """d(lens)/dd = minus the length of the common chord."""
    d, a, b = np.broadcast_arrays(np.asarray(d, float), np.asarray(a, float), np.asarray(b, float))
    out = np.zeros(d.shape)
    part = (d > np.abs(a - b)) & (d < a + b)
    dd, aa, bb = d[part], a[part], b[part]
    k = np.maximum((-dd + aa + bb) * (dd + aa - bb) * (dd - aa + bb) * (dd + aa + bb), 0)
    out[part] = -np.sqrt(k) / dd
    return out


_GL_T, _GL_W = np.polynomial.legendre.leggauss(64)


def sphere_in_cylinder(r, a, R):
    """Volume V, surface S = dV/dR and dV/dr of a sphere of radius R centred at distance r from the axis,
    inside the infinite cylinder of radius a (same axis). Arrays r, a broadcast; quadrature over z."""
    t = 0.25 * math.pi * (_GL_T + 1)          # z = R sin t, t in [0, pi/2] (symmetric half)
    w = 0.25 * math.pi * _GL_W
    r = np.asarray(r, float)[..., None]
    a = np.asarray(a, float)[..., None]
    b = R * np.cos(t)
    jac = R * np.cos(t)
    V = 2 * (_lens(r, a, b) * jac * w).sum(-1)
    S = 2 * (_lens_db(r, a, b) * (R / np.maximum(b, 1e-300)) * jac * w).sum(-1)
    Vr = 2 * (_lens_dd(r, a, b) * jac * w).sum(-1)
    return V, S, Vr


class Cylinder(Slit):
    """Cylindrical pore, density rho(r) on cells [i dr, (i+1) dr]; oxide wall as a cylindrical layer of sites.

    Weight matrices are exact for a density constant on each cell (hard spheres) or use a fine angular
    quadrature of the line-integrated pair potential (attraction); rows renormalised to the bulk integrals.
    The matrices depend only on dr and the largest radius, so one set (Cylinder.matrices) serves all pores.
    """

    _cache = {}

    def __init__(self, p, bulk, R_p, dr=None, r_max=None):
        self.p, self.bulk = p, bulk
        d = p['d_hs']
        R = d / 2
        self.R = R
        self.dz = dr if dr else d / 40
        nR = int(round(R / self.dz))
        self.dz = R / nR
        self.periodic = False
        self.mirror = False
        self.Rp = R_p
        M = int(math.ceil((R_p + R) / self.dz)) + 1
        self.M = M
        dr = self.dz
        self.edges = np.arange(M + 1) * dr
        self.z = (np.arange(M) + 0.5) * dr
        self.vol = math.pi * (self.edges[1:] ** 2 - self.edges[:-1] ** 2)      # per unit length
        self.V = self.wall(self.z)
        self.mask = self.V < 40.0
        Mmax = M if r_max is None else int(math.ceil((r_max + R) / dr)) + 1
        K = Cylinder.matrices(p, bulk, dr, max(M, Mmax))
        self.K3, self.K2, self.Kv, self.Ka = (k[:M, :M].tocsr() for k in K)

    @staticmethod
    def matrices(p, bulk, dr, M):
        from scipy import sparse
        key = (dr, M)
        if key in Cylinder._cache:
            return Cylinder._cache[key]
        R = p['d_hs'] / 2
        nR = int(round(R / dr))
        edges = np.arange(M + 1) * dr
        z = (np.arange(M) + 0.5) * dr
        rows, cols, v3, v2, vv = [], [], [], [], []
        for i in range(M):
            j0, j1 = max(0, i - nR - 1), min(M, i + nR + 2)
            V, S, Vr = sphere_in_cylinder(np.full(j1 - j0 + 1, z[i]), edges[j0:j1 + 1], R)
            rows.append(np.full(j1 - j0, i))
            cols.append(np.arange(j0, j1))
            v3.append(np.diff(V))
            v2.append(np.diff(S))
            vv.append(-np.diff(Vr))
        rows, cols = np.concatenate(rows), np.concatenate(cols)
        K3 = sparse.csr_matrix((np.concatenate(v3), (rows, cols)), shape=(M, M))
        K2 = sparse.csr_matrix((np.concatenate(v2), (rows, cols)), shape=(M, M))
        Kv = sparse.csr_matrix((np.concatenate(vv), (rows, cols)), shape=(M, M))
        # attraction: line-integrated potential Phi_line(s) = Int u_att(sqrt(s^2 + z^2)) dz, angular quadrature
        s_, e = p['sigma_ff'], p['eps_ff'] / p['T']
        rm, rc = 2 ** (1 / 6) * s_, p['rc_sigma'] * s_
        sg = np.linspace(0, rc, 4001)
        zq = np.linspace(0, rc, 20001)
        def u(r):
            return np.where(r < rm, -e, np.where(r < rc, 4 * e * ((s_ / np.maximum(r, 1e-9)) ** 12 - (s_ / np.maximum(r, 1e-9)) ** 6), 0.0))
        line = np.array([2 * np.trapezoid(u(np.sqrt(sv * sv + zq * zq)), zq) for sv in sg])
        nA = int(math.ceil(rc / dr)) + 1
        nth = 512
        th = (np.arange(nth) + 0.5) * math.pi / nth                 # [0, pi], symmetric
        cth = np.cos(th)
        ra, ca, va = [], [], []
        vol = math.pi * (edges[1:] ** 2 - edges[:-1] ** 2)
        for i in range(M):
            j0, j1 = max(0, i - nA), min(M, i + nA + 1)
            rj = z[j0:j1]
            sdist = np.sqrt(np.maximum(z[i] ** 2 + rj[:, None] ** 2 - 2 * z[i] * rj[:, None] * cth[None, :], 0))
            ang = np.interp(sdist, sg, line, right=0.0).mean(axis=1)      # (1/pi) Int_0^pi dtheta
            k = ang * vol[j0:j1]           # Int r' dr' Int_0^2pi dtheta Phi_line = vol_j * <Phi_line>_theta
            ra.append(np.full(j1 - j0, i))
            ca.append(np.arange(j0, j1))
            va.append(k)
        Ka = sparse.csr_matrix((np.concatenate(va), (np.concatenate(ra), np.concatenate(ca))), shape=(M, M))
        # Bulk consistency: A_ij = vol_i K_ij is symmetrised and scaled symmetrically (D A D, Sinkhorn) so that
        # both the row sums (weighted densities) and the column sums (functional derivative) equal the exact
        # bulk integrals for every row whose support lies inside the grid.
        ok3 = np.arange(M) < M - nR - 2
        oka = np.arange(M) < M - nA - 1
        out = []
        for Kx, ok, exact in ((K3, ok3, 4 * math.pi * R ** 3 / 3), (K2, ok3, 4 * math.pi * R * R), (Ka, oka, bulk.a)):
            A = sparse.diags(vol) @ Kx
            A = ((A + A.T) * 0.5).tocsr()
            target = np.where(ok, exact * vol, np.asarray(A.sum(axis=1)).ravel())
            dsc = np.ones(M)
            for _ in range(200):
                Ad = A @ dsc
                dn = np.sqrt(dsc * target / np.where(Ad == 0, 1, Ad))
                if np.max(np.abs(dn / dsc - 1)) < 1e-13:
                    dsc = dn
                    break
                dsc = dn
            out.append((sparse.diags(dsc / vol) @ A @ sparse.diags(dsc)).tocsr())
        K3, K2, Ka = out
        Cylinder._cache[key] = (K3, K2, Kv, Ka)
        return Cylinder._cache[key]

    def wall(self, r):
        """Cylindrical layer of oxygen sites (surface density rho_s at radius R_p), LJ 12-6, integrated
        exactly along the axis and numerically around the circumference."""
        p = self.p
        es, s, rs, Rp = p['eps_sf'] / p['T'], p['sigma_sf'], p['rho_s_area'], self.Rp
        c6 = math.sqrt(math.pi) * math.gamma(5.5) / math.gamma(6)
        c3 = math.sqrt(math.pi) * math.gamma(2.5) / math.gamma(3)
        out = np.full(r.size, 1e3)
        nth = 20001
        th = np.linspace(0, math.pi, nth)
        wts = np.full(nth, th[1]); wts[0] = wts[-1] = th[1] / 2
        for i, rv in enumerate(r):
            if Rp - rv < 0.6 * s:
                continue
            dd = np.sqrt(rv * rv + Rp * Rp - 2 * rv * Rp * np.cos(th))
            f = 4 * es * (s ** 12 * c6 * dd ** -11 - s ** 6 * c3 * dd ** -5)
            out[i] = 2 * rs * Rp * (f * wts).sum()
        return out

    def functional(self, rho, need_omega=False):
        n3 = self.K3 @ rho
        if n3.max() >= 1.0:
            return None, None
        n3 = np.maximum(n3, 0.0)
        n2 = self.K2 @ rho
        nv = self.Kv @ rho
        R = self.R
        om = 1 - n3
        L = np.log(om)
        g, dg = phi_wb3(n3)
        q = 1 / (36 * math.pi)
        t3 = n2 ** 3 - 3 * n2 * nv * nv
        d2 = -L / (4 * math.pi * R * R) + 2 * n2 / (4 * math.pi * R * om) + (3 * n2 * n2 - 3 * nv * nv) * g * q
        dv = -2 * nv / (4 * math.pi * R * om) - 6 * n2 * nv * g * q
        d3 = n2 / (4 * math.pi * R * R * om) + (n2 * n2 - nv * nv) / (4 * math.pi * R * om * om) + t3 * dg * q
        vol = self.vol
        c = (self.K2.T @ (vol * d2) + self.K3.T @ (vol * d3) + self.Kv.T @ (vol * dv)) / vol
        att = self.Ka @ rho
        c = c + 0.5 * (att + (self.Ka.T @ (vol * rho)) / vol)
        F = None
        if need_omega:
            Phi = (-n2 / (4 * math.pi * R * R) * L + (n2 * n2 - nv * nv) / (4 * math.pi * R * om) + t3 * g * q)
            F = (Phi * vol).sum() + 0.5 * (rho * att * vol).sum()
        return c, F

    def omega(self, rho, mu):
        c, Fex = self.functional(rho, need_omega=True)
        pos = rho > 0
        Fid = (rho[pos] * (np.log(rho[pos]) - 1) * self.vol[pos]).sum()
        Vm = np.where(self.mask, self.V, 0.0)
        return Fid + Fex + ((Vm - mu) * rho * self.vol).sum()

    def amount(self, rho):
        return (rho * self.vol).sum()


# ---------------------------------------------------------------------------------------------- grids
def default_widths():
    a = np.geomspace(0.35, 2.0, 46)
    b = np.geomspace(2.0, 35.0, 46)[1:]
    return np.concatenate([a, b])


def default_diameters():
    return np.geomspace(1.0, 35.0, 70)


def default_pressures():
    lo = np.geomspace(1e-7, 0.05, 70)[:-1]
    mid = np.round(np.arange(0.05, 0.9901, 0.01), 4)
    hi = np.array([0.992, 0.994, 0.995])
    return np.concatenate([lo, mid, hi])


# ---------------------------------------------------------------------------------------------- pore job
def make_pore(geom, w, params, bulk, dz, r_max=None):
    """Pore object, its wall area per unit (slit: 2 per unit slit area; cylinder: pi D per unit length) and
    pore volume per unit (slit: w; cylinder: pi D^2/4)."""
    if geom == 'slit':
        return Slit(params, bulk, H_cc=w + params['width_offset'], dz=dz), 2.0, w
    Rp = (w + params['width_offset']) / 2
    return Cylinder(params, bulk, R_p=Rp, dr=dz, r_max=r_max), math.pi * w, math.pi * w * w / 4


def run_pore(args):
    """Both branches for one pore width. Excess amount per nm^2 of pore wall (molecules) and Omega."""
    geom, w, xs, params, dz, tol, r_max = args
    t0 = time.time()
    bulk = Bulk(params)
    bulk.coexistence()
    sl, area, vol = make_pore(geom, w, params, bulk, dz, r_max)
    gas = [bulk.gas_at(x) for x in xs]
    n = len(xs)
    ads_G, ads_O, des_G, des_O = (np.zeros(n) for _ in range(4))
    iters = bad = rescued = unstab = 0
    budget = 15000
    liquid = np.where(sl.mask, bulk.rho_l0 * np.exp(-np.clip(sl.V, 0, 50)), 0.0)

    def unstable(mu, r):
        """dN/dmu < 0: the state lies on the unstable part of a van der Waals loop (Anderson mixing can
        converge to such stationary states)."""
        nonlocal iters
        rp, itp, errp = sl.solve(mu + 1e-4, r, tol=tol, maxit=3000)
        iters += itp
        return errp <= tol and sl.amount(rp) < sl.amount(r) - 1e-9 * abs(sl.amount(r))

    def step(mu, rho, candidate):
        nonlocal iters, bad, rescued, unstab
        r, it, err = sl.solve(mu, rho, tol=tol, maxit=budget)
        iters += it
        if err <= tol and not unstable(mu, r):
            return r
        # Not converged within the budget, or converged to an unstable state. Not converged: either a slow
        # soft mode (thick films near saturation) or a large transition (the pore filling or emptying over
        # many nm), which relaxes very slowly by iteration. The candidate (filled pore for adsorption,
        # adsorption-branch state for desorption) is solved; it is taken if the state is unstable, or if the
        # unconverged state has already moved at least 20 % of the way from the previous state towards it
        # (5 % after the long second attempt), in amount; otherwise the iteration continues.
        r2, it2, err2 = sl.solve(mu, candidate, tol=tol)
        iters += it2
        if err <= tol:                                   # converged but unstable
            unstab += 1
            if err2 <= tol:
                rescued += 1
                return r2
            return r
        n0, n2 = sl.amount(rho), sl.amount(r2)
        for stage, need in ((0, 0.2), (1, 0.05)):
            frac = (sl.amount(r) - n0) / (n2 - n0) if abs(n2 - n0) > 1e-9 else 0.0
            if err2 <= tol and frac > need:
                rescued += 1
                return r2
            if stage == 0:
                r, it3, err = sl.solve(mu, r, tol=tol, maxit=8 * budget)
                iters += it3
                if err <= tol:
                    if unstable(mu, r) and err2 <= tol:
                        unstab += 1
                        rescued += 1
                        return r2
                    return r
        bad += 1
        return r

    rg, mu = gas[0]
    rho = np.minimum(rg * np.exp(-np.where(sl.mask, sl.V, 50.0)), bulk.rho_l0)
    ads_rho = []
    for i, (rg, mu) in enumerate(gas):
        rho = step(mu, rho, liquid)
        ads_rho.append(rho)
        ads_G[i] = (sl.amount(rho) - rg * vol) / area
        ads_O[i] = sl.omega(rho, mu)
    rho = liquid
    for i in range(n - 1, -1, -1):
        rg, mu = gas[i]
        rho = step(mu, rho, ads_rho[i])
        des_G[i] = (sl.amount(rho) - rg * vol) / area
        des_O[i] = sl.omega(rho, mu)
    return dict(w=w, ads_G=ads_G, ads_O=ads_O, des_G=des_G, des_O=des_O, iters=iters, unconverged=int(bad),
                rescued=rescued, unstable=unstab, seconds=time.time() - t0, npts=sl.M)


# ---------------------------------------------------------------------------------------------- output
def write_csv(path, xs, widths, table, header_lines):
    with open(path, 'w') as f:
        for h in header_lines:
            f.write('# ' + h + '\n')
        f.write('p_p0,' + ','.join('%.5g' % w for w in widths) + '\n')
        for i, x in enumerate(xs):
            f.write('%.6g,' % x + ','.join('%.6e' % v for v in table[i]) + '\n')


def header(geom, params, bulk, branch, dz, tol):
    p = params
    common_fluid = [
        'model: mean-field DFT; hard spheres by FMT (White Bear, Roth et al. 2002); attraction WCA-split LJ, '
        'cut-off %.1f sigma_ff, not shifted' % p['rc_sigma'],
        'fluid: eps_ff/k = %.2f K, sigma_ff = %.4f nm, d_HS = %.4f nm (Ravikovitch, Vishnyakov, Neimark, '
        'PRE 64, 011602 (2001))' % (p['eps_ff'], p['sigma_ff'], p['d_hs']),
    ]
    p0 = ('P0: model bulk coexistence at %.2f K: P0 = %.3f kPa, rho_g = %.5f nm^-3, rho_l = %.4f nm^-3 '
          '(%.4f g/cm3); x = P_model(rho_g)/P0 on the vapour branch'
          % (p['T'], bulk.P0_kPa(), bulk.rho_g0, bulk.rho_l0, bulk.rho_l0 * 28.0134 / NA * 1e21))
    if geom == 'slit':
        lines = [
            'LibreSorb NLDFT kernel: N2 at %.2f K, slit-shaped carbon pores (graphite walls)' % p['T'],
            'branch: ' + branch,
            'generator: %s (tools/nldft/kernel.py), %s' % (VERSION, datetime.date.today().isoformat()),
        ] + common_fluid + [
            'wall: Steele 10-4-3, both walls, eps_sf/k = %.2f K, sigma_sf = %.4f nm, rho_s = %.0f nm^-3, '
            'Delta = %.3f nm' % (p['eps_sf'], p['sigma_sf'], p['rho_s'], p['delta']),
            'pore width: internal width w = H_cc - %.2f nm (H_cc between the centre planes of the surface carbon '
            'atoms); header row in nm' % p['width_offset'],
            p0,
            'values: excess amount per m^2 of pore wall (both walls counted) in cm3 STP/m^2 = '
            '(Int_0^Hcc rho dz - rho_g w)/2 per unit slit area; 1 molecule/nm^2 = %.6f cm3 STP/m^2'
            % NM2_TO_CM3STP_M2,
            'use: N(x) [cm3 STP/g] = sum_i A_i k_i(x) with A_i the wall area (m^2/g) in pores of width w_i; '
            'pore volume [cm3/g] = sum_i A_i * w_i[nm]/2 * 1e-3',
        ]
    else:
        lines = [
            'LibreSorb NLDFT kernel: N2 at %.2f K, cylindrical oxide (silica) pores' % p['T'],
            'branch: ' + branch,
            'generator: %s (tools/nldft/kernel.py), %s' % (VERSION, datetime.date.today().isoformat()),
        ] + common_fluid + [
            'wall: one cylindrical layer of oxygen LJ sites at radius R_p, eps_sf/k = %.1f K, sigma_sf = %.3f nm, '
            'surface density %.1f nm^-2 (Ravikovitch & Neimark, J. Phys. Chem. B 105, 6817 (2001))'
            % (p['eps_sf'], p['sigma_sf'], p['rho_s_area']),
            'pore diameter: internal diameter D = 2 R_p - %.3f nm (R_p radius of the oxygen centres); header row '
            'in nm' % p['width_offset'],
            p0,
            'values: excess amount per m^2 of pore wall in cm3 STP/m^2 = (Int rho 2 pi r dr - rho_g pi D^2/4) / '
            '(pi D) per unit pore length; 1 molecule/nm^2 = %.6f cm3 STP/m^2' % NM2_TO_CM3STP_M2,
            'use: N(x) [cm3 STP/g] = sum_i A_i k_i(x) with A_i the wall area (m^2/g) in pores of diameter D_i; '
            'pore volume [cm3/g] = sum_i A_i * D_i[nm]/4 * 1e-3',
        ]
    lines.append('numerics: grid step %.5f nm (d_HS/%d), Anderson mixing on ln rho, tolerance %.0e'
                 % (dz, round(p['d_hs'] / dz), tol))
    return lines


def build(args):
    geom = args.geometry
    params = dict(N2_CARBON if geom == 'slit' else N2_SILICA)
    bulk = Bulk(params)
    bulk.coexistence()
    dz = params['d_hs'] / args.n_per_d
    widths = default_widths() if geom == 'slit' else default_diameters()
    xs = default_pressures()
    if args.quick:
        widths = np.array([0.5, 1.0, 2.0, 4.0, 8.0]) if geom == 'slit' else np.array([2.0, 4.0, 8.0])
        xs = np.concatenate([np.geomspace(1e-7, 0.05, 20)[:-1], np.arange(0.05, 0.991, 0.05), [0.995]])
    stem = os.path.join(args.out, args.stem or ('n2-77-carbon-slit' if geom == 'slit' else 'n2-77-silica-cyl'))
    print('%s: model P0 = %.3f kPa, rho_g = %.5f, rho_l = %.4f nm^-3' % (geom, bulk.P0_kPa(), bulk.rho_g0,
                                                                       bulk.rho_l0), flush=True)
    print('%d widths x %d pressures, dz = %.5f nm, %d processes' % (len(widths), len(xs), dz, args.jobs),
          flush=True)
    r_max = None
    if geom == 'cyl':
        r_max = (widths.max() + params['width_offset']) / 2
        t = time.time()
        Cylinder(params, bulk, R_p=r_max, dr=dz)        # weight matrices, shared by the forked workers
        print('cylinder weight matrices: %.0f s' % (time.time() - t), flush=True)
    jobs = [(geom, w, xs, params, dz, args.tol, r_max) for w in widths]
    order = np.argsort(-widths)                 # widest (slowest) first
    results = {}
    t0 = time.time()
    with mp.get_context('fork').Pool(args.jobs) as pool:
        for r in pool.imap_unordered(run_pore, [jobs[i] for i in order]):
            results[r['w']] = r
            print('  w = %7.3f nm  %5d points  %7d iterations  %d unstable  %d rescued  %d unconverged  %6.1f s   '
                  '(%d/%d, %.0f s elapsed)' % (r['w'], r['npts'], r['iters'], r['unstable'], r['rescued'],
                                               r['unconverged'],
                                               r['seconds'], len(results), len(widths), time.time() - t0),
                  flush=True)
    res = [results[w] for w in widths]
    ads = np.array([r['ads_G'] for r in res]).T * NM2_TO_CM3STP_M2
    eq = np.array([np.where(r['des_O'] < r['ads_O'] - 1e-10, r['des_G'], r['ads_G']) for r in res]).T \
        * NM2_TO_CM3STP_M2
    os.makedirs(args.out, exist_ok=True)
    write_csv(stem + '-ads.csv', xs, widths, ads, header(geom, params, bulk, 'adsorption (metastable; filling by '
              'increasing mu from the empty pore, each state continued from the previous one)', dz, args.tol))
    write_csv(stem + '-eq.csv', xs, widths, eq, header(geom, params, bulk, 'equilibrium (state of lower grand '
              'potential of the adsorption branch and the desorption branch from the filled pore)', dz, args.tol))
    if args.raw:
        np.savez(args.raw, xs=xs, widths=widths,
                 **{k: np.array([r[k] for r in res]) for k in ('ads_G', 'ads_O', 'des_G', 'des_O')})
    print('wrote %s-ads.csv, %s-eq.csv (%.0f s)' % (stem, stem, time.time() - t0), flush=True)


# ---------------------------------------------------------------------------------------------- validation
def surface_tension(params, bulk, n_per_d=40, L=24.0):
    """Planar liquid-vapour tension of the model at coexistence (periodic box with a liquid slab)."""
    dz = params['d_hs'] / n_per_d
    sl = Slit(params, bulk, periodic_L=L, dz=dz)
    z = sl.z
    prof = bulk.rho_g0 + (bulk.rho_l0 - bulk.rho_g0) * 0.5 * (np.tanh((z - L / 4) / 0.3) - np.tanh((z - 3 * L / 4) / 0.3))
    mu = bulk.mu0
    rho, it, err = sl.solve(mu, prof, tol=1e-10, symmetric=False)
    om = sl.omega(rho, mu)
    gamma = (om + bulk.P0 * L) / 2           # kT / nm^2
    return gamma * KB * params['T'] * 1e18 * 1e3, rho   # mN/m


def validate(args):
    params = dict(N2_CARBON)
    bulk = Bulk(params)
    bulk.coexistence()
    M_N2 = 28.0134
    print('bulk: a = %.4f kT nm3, rho_g0 = %.6f nm^-3, rho_l0 = %.5f nm^-3 (%.4f g/cm3, %.3f mmol/cm3), '
          'P0 = %.3f kPa' % (bulk.a, bulk.rho_g0, bulk.rho_l0, bulk.rho_l0 * M_N2 / NA * 1e21,
                             bulk.rho_l0 / NA * 1e24, bulk.P0_kPa()))
    g, _ = surface_tension(params, bulk)
    print('liquid-vapour surface tension of the model: %.3f mN/m' % g)
    # hard-wall contact theorem for pure hard spheres: rho(contact) = beta P
    sl = Slit(params, bulk, H_cc=8.0)
    d = params['d_hs']
    sl.V = np.where((sl.z < d / 2) | (sl.z > 8.0 - d / 2), 100.0, 0.0)
    sl.mask = sl.V < 40
    sl.phi = sl.phi * 0
    eta = 0.35
    rb = eta * 6 / math.pi / d ** 3
    muhs = math.log(rb) + (8 * eta - 9 * eta ** 2 + 3 * eta ** 3) / (1 - eta) ** 3
    rho, it, err = sl.solve(muhs, np.where(sl.mask, rb, 0))
    i = int(np.argmax(sl.mask))
    rc = rho[i] + (rho[i + 1] - rho[i]) * (d / 2 - sl.z[i]) / (sl.z[i + 1] - sl.z[i])
    print('hard-wall contact theorem (eta = 0.35): contact density %.3f, beta P = %.3f nm^-3'
          % (rc, rb * (1 + eta + eta ** 2 - eta ** 3) / (1 - eta) ** 3))
    # Gibbs adsorption equation dOmega/dmu = -N along a pore isotherm
    sl = Slit(params, bulk, H_cc=3.34)
    rg, mu = bulk.gas_at(0.3)
    rho = np.minimum(rg * np.exp(-np.where(sl.mask, sl.V, 50)), bulk.rho_l0)
    Om, N, mus = [], [], []
    for x in np.linspace(0.3, 0.5, 41):
        rg, mu = bulk.gas_at(x)
        rho, it, err = sl.solve(mu, rho, tol=1e-11)
        Om.append(sl.omega(rho, mu))
        N.append(sl.amount(rho))
        mus.append(mu)
    N, mus = np.array(N), np.array(mus)
    print('Gibbs adsorption (w = 3 nm, x = 0.3-0.5): Omega change %.5f, -Int N dmu %.5f kT/nm^2'
          % (Om[-1] - Om[0], -np.sum(0.5 * (N[1:] + N[:-1]) * np.diff(mus))))
    # dz convergence for a few pores and states
    for w, x in [(0.6, 1e-5), (1.5, 0.01), (5.0, 0.3), (5.0, 0.99)]:
        out = []
        for npd in (20, 40, 80):
            sl = Slit(params, bulk, H_cc=w + 0.34, dz=params['d_hs'] / npd)
            rg, mu = bulk.gas_at(x)
            rho0 = np.minimum(rg * np.exp(-np.where(sl.mask, sl.V, 50)), bulk.rho_l0)
            if x > 0.9:
                rho0 = np.where(sl.mask, bulk.rho_l0 * np.exp(-np.clip(sl.V, 0, 50)), 0)
            rho, it, _ = sl.solve(mu, rho0)
            out.append(sl.amount(rho) - rg * w)
        print('dz convergence slit w = %.1f nm, x = %g: G(d/20, d/40, d/80) = %.5f %.5f %.5f nm^-2' % (w, x, *out))
    ps = dict(N2_SILICA)
    bs = Bulk(ps)
    bs.coexistence()
    for D, x in [(4.0, 0.3), (4.0, 0.9)]:
        out = []
        for npd in (20, 40, 80):
            cy, area, vol = make_pore('cyl', D, ps, bs, ps['d_hs'] / npd)
            rg, mu = bs.gas_at(x)
            rho0 = np.minimum(rg * np.exp(-np.where(cy.mask, cy.V, 50)), bs.rho_l0)
            if x > 0.6:
                rho0 = np.where(cy.mask, bs.rho_l0 * np.exp(-np.clip(cy.V, 0, 50)), 0)
            rho, it, _ = cy.solve(mu, rho0)
            out.append((cy.amount(rho) - rg * vol) / area)
        print('dr convergence cylinder D = %.1f nm, x = %g: k(d/20, d/40, d/80) = %.5f %.5f %.5f nm^-2'
              % (D, x, *out))


def read_csv(path):
    rows, widths = [], None
    for line in open(path):
        if line.startswith('#') or not line.strip():
            continue
        if widths is None:
            widths = np.array([float(v) for v in line.split(',')[1:]])
        else:
            rows.append([float(v) for v in line.split(',')])
    a = np.array(rows)
    return a[:, 0], widths, a[:, 1:]


def analyse(args):
    """Checks on the kernel files: wide-pore film (BET, thickness), filling pressures, Kelvin, mass balance."""
    geom = args.geometry
    params = dict(N2_CARBON if geom == 'slit' else N2_SILICA)
    bulk = Bulk(params)
    bulk.coexistence()
    gamma_mN, _ = surface_tension(params, bulk)
    gamma = gamma_mN * 1e-3 / (KB * params['T']) * 1e-18          # kT/nm2
    kl = gamma / bulk.rho_l0                                        # gamma v_l / kT (nm)
    stem = os.path.join(args.out, args.stem or ('n2-77-carbon-slit' if geom == 'slit' else 'n2-77-silica-cyl'))
    xs, widths, ads = read_csv(stem + '-ads.csv')
    _, _, eq = read_csv(stem + '-eq.csv')
    G_ads = ads / NM2_TO_CM3STP_M2            # molecules per nm2 of pore wall
    G_eq = eq / NM2_TO_CM3STP_M2
    print('%s: rho_l = %.4f nm^-3, gamma = %.3f mN/m, gamma v_l/kT = %.4f nm' % (stem, bulk.rho_l0, gamma_mN, kl))

    # film on the wall = widest pore on the adsorption branch before condensation
    j = len(widths) - 1
    g1 = G_ads[:, j]
    big = np.diff(g1) > 0.25 * g1[:-1] + 5
    jump = int(np.argmax(big)) if np.any(big) else len(xs) - 1
    print('film in the widest pore (w = %.1f nm, adsorption branch up to x = %.3g):' % (widths[j], xs[jump]))
    sel = (xs >= 0.05) & (xs <= 0.30)
    yb = xs[sel] / (g1[sel] * (1 - xs[sel]))
    S, I = np.polyfit(xs[sel], yb, 1)
    nm_ = 1 / (S + I)
    print('  BET 0.05-0.30: monolayer %.3f nm^-2 (area per molecule %.4f nm^2; 0.162 nm^2 is 6.17 nm^-2), C = %.0f'
          % (nm_, 1 / nm_, (S + I) / I))
    hj = lambda x: 0.1 * math.sqrt(13.99 / (0.034 - math.log10(x)))
    hal = lambda x: 0.354 * (-5 / math.log(x)) ** (1 / 3)
    stsa = lambda x: 0.1 * (0.88 * x * x + 6.45 * x + 2.98)
    print('  %8s %10s %9s %9s %9s %9s %9s' % ('x', 'G nm^-2', 't=G/rho_l', 't(0.354)', 'HJ', 'Halsey', 'STSA'))
    for xv in (1e-6, 1e-5, 1e-4, 1e-3, 0.01, 0.05, 0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9):
        i = int(np.argmin(np.abs(np.log(xs / xv))))
        if i > jump:
            continue
        print('  %8.3g %10.4f %9.3f %9.3f %9.3f %9.3f %9.3f' % (xs[i], g1[i], g1[i] / bulk.rho_l0,
                                                                0.354 * g1[i] * 0.162, hj(xs[i]), hal(xs[i]),
                                                                stsa(xs[i])))
    tfun = lambda x: np.interp(np.log(x), np.log(xs[:jump + 1]), g1[:jump + 1]) / bulk.rho_l0

    def kelvin(w, k):
        # ln x = -k gamma v_l / (kT (w/2 - t(x)))
        # first root from below, scanning while the meniscus radius w/2 - t is positive
        f = lambda lx: lx + k * kl / (w / 2 - tfun(math.exp(lx)))
        grid = np.linspace(math.log(1e-4), math.log(xs[jump]), 4000)
        prev = None
        for lx in grid:
            if w / 2 - tfun(math.exp(lx)) <= 0:
                break
            v = f(lx)
            if prev is not None and prev[1] < 0 <= v:
                return math.exp(optimize.brentq(f, prev[0], lx))
            prev = (lx, v)
        return float('nan')
    if geom == 'slit':
        print('Kelvin+t (slit): ln x = -gamma v_l/(kT (w/2 - t)); mass balance m = 2 k(x_max)/(rho_l w)')
        kel = [('Kelvin', 1)]
        mbf = 2.0
    else:
        print('Kelvin+t (cylinder): equilibrium ln x = -2 gamma v_l/(kT (D/2 - t)), adsorption (Cohan) '
              'ln x = -gamma v_l/(kT (D/2 - t)); mass balance m = 4 k(x_max)/(rho_l D)')
        kel = [('Kelvin', 2), ('Cohan', 1)]
        mbf = 4.0
    print('pore filling: x of the largest step (adsorption, equilibrium branch) and x at half of k(x_max)')
    print('  %8s %10s %10s %10s %10s' % ('w nm', 'step ads', 'step eq', 'half ads', 'half eq')
          + ''.join('%10s' % n for n, _ in kel) + '%8s' % 'm')
    for w in (0.4, 0.5, 0.6, 0.7, 0.8, 1.0, 1.2, 1.5, 2.0, 2.5, 3.0, 4.0, 6.0, 8.0, 12.0, 16.0, 24.0, 35.0):
        if w < widths[0] * 0.98:
            continue
        j = int(np.argmin(np.abs(np.log(widths / w))))
        out = []
        for G in (G_ads[:, j], G_eq[:, j]):
            d = np.diff(G)
            k = int(np.argmax(d))
            out.append(math.sqrt(xs[k] * xs[k + 1]) if d[k] > 0.15 * G[-1] else float('nan'))
        for G in (G_ads[:, j], G_eq[:, j]):
            out.append(xs[int(np.argmax(G >= 0.5 * G[-1]))])
        out += [kelvin(widths[j], k) if widths[j] >= 3.0 else float("nan") for _, k in kel]
        mb = mbf * G_eq[-1, j] / (bulk.rho_l0 * widths[j])
        print('  %8.3f' % widths[j] + ''.join('%10.3g' % v for v in out) + '%8.4f' % mb)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--out', default=os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                                                   '..', '..', 'resources', 'kernels')))
    ap.add_argument('--geometry', default='slit', choices=['slit', 'cyl'],
                    help='slit: carbon slit pores (default); cyl: cylindrical silica pores')
    ap.add_argument('--stem', default=None, help='output file stem (default from the geometry)')
    ap.add_argument('--n-per-d', type=int, default=40, help='grid points per hard-sphere diameter (default 40)')
    ap.add_argument('--tol', type=float, default=1e-9)
    ap.add_argument('--jobs', type=int, default=max(1, (os.cpu_count() or 2)))
    ap.add_argument('--quick', action='store_true', help='coarse grid and five widths (smoke test)')
    ap.add_argument('--validate', action='store_true', help='bulk, surface tension, dz convergence')
    ap.add_argument('--analyse', action='store_true', help='checks on the written kernel files')
    ap.add_argument('--raw', help='also save raw amounts and grand potentials (.npz) here')
    args = ap.parse_args()
    if args.validate:
        validate(args)
    elif args.analyse:
        analyse(args)
    else:
        build(args)


if __name__ == '__main__':
    main()

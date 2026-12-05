#!/usr/bin/env python3
"""Writes resources/examples/*.json: synthetic N2 (77 K) isotherms, one per IUPAC type and a low-area pulp, for
File ▸ Load example samples. Models, not measurements: each file says so in its comment.

Run: python3 tools/make_examples.py   (stdlib only)"""
import json
import math
import os
import random

OUT = os.path.join(os.path.dirname(__file__), "..", "resources", "examples")
DENSITY = 0.0015468          # cm³ liquid N2 per cm³ STP
P0 = 757.0                   # mmHg

ADS = [0.01, 0.025, 0.05, 0.075, 0.1, 0.125, 0.15, 0.175, 0.2, 0.25, 0.3, 0.35, 0.4, 0.45, 0.5, 0.55, 0.6, 0.65,
       0.7, 0.75, 0.8, 0.85, 0.9, 0.95, 0.975, 0.99, 0.995]
DES = [0.97, 0.95, 0.925, 0.9, 0.875, 0.85, 0.825, 0.8, 0.775, 0.75, 0.725, 0.7, 0.675, 0.65, 0.625, 0.6, 0.575,
       0.55, 0.525, 0.5, 0.475, 0.45, 0.425, 0.4, 0.35, 0.3, 0.25, 0.2, 0.15]
LOW = [1e-5, 3e-5, 1e-4, 3e-4, 1e-3, 3e-3, 6e-3]   # micropore filling


def gab(vm, c, k):           # BET with a finite number of layers (Anderson / GAB): types II and III
    return lambda x, des: vm * c * k * x / ((1 - k * x) * (1 - k * x + c * k * x))


def thickness(x):            # Harkins–Jura, Å
    return math.sqrt(13.99 / (0.034 - math.log10(x)))


def pores(ext_area, micro, meso, mode_nm, sigma, cavitation=None):
    """Cylindrical mesopores (log-normal diameters, volume meso cm³/g) + micropores + an external surface. Empty pores
    carry a film on their walls, full ones hold their volume, so the isotherm levels off once the pores are full.
    Pores fill at the Kelvin diameter of a cylindrical meniscus and empty at that of a hemispherical one (pores below
    4 nm reversibly). cavitation: P/P0 at which pores behind narrow necks empty on desorption (H2)."""
    ds, ws = [], []
    for i in range(200):
        d = 10 * math.exp(math.log(1.5) + (math.log(300) - math.log(1.5)) * (i + 0.5) / 200)   # Å
        ds.append(d)
        ws.append(math.exp(-0.5 * ((math.log(d / 10) - math.log(mode_nm)) / sigma) ** 2))
    vol = [meso * w / sum(ws) for w in ws]                        # cm³/g liquid
    wall = [4000 * v / (d / 10) for v, d in zip(vol, ds)]          # m²/g

    def f(x, des):
        x = min(x, 0.9995)
        t = thickness(x)
        rk = -9.53 / math.log(x)
        d_ads, d_des = 2 * (rk / 2 + t), 2 * (rk + t)
        liquid = micro * (3000 * x / (1 + 3000 * x)) + ext_area * t * 1e-4
        for d, v, a in zip(ds, vol, wall):
            full = d <= d_ads
            if des and d >= 40:
                full = full or (d <= d_des if cavitation is None else x > cavitation)
            liquid += v if full else min(v, a * t * 1e-4)
        return liquid / DENSITY
    return f


def dubinin(w0, e_kj, ext_area):     # type I: Dubinin–Radushkevich micropore filling + a little external film
    def f(x, des):
        a = 8.314e-3 * 77.3 * math.log(1 / x)
        return w0 / DENSITY * math.exp(-(a / e_kj) ** 2) + ext_area / (1e4 * DENSITY) * thickness(x)
    return f


# material and degas (°C, °C/min, min) of each example
MATERIAL = {'example-type-I-carbon': ('carbon', (200, 20, 120)), 'example-type-II-silica': ('silica', (200, 20, 120)), 'example-type-III-polymer': ('polymer', (60, 10, 150)), 'example-type-IVa-H1': ('silica', (200, 20, 120)), 'example-type-IVa-H2': ('silica', (200, 20, 120)), 'example-type-IVb-MCM': ('silica', (200, 20, 120)), 'example-pulp-low-area': ('cellulose', (110, 10, 180))}

EXAMPLES = [
    ("example-type-I-carbon", "Type I: microporous carbon",
     "Micropores only: the uptake rises steeply below P/P0 0.01 and levels off. BET overstates the area; "
     "Dubinin and the t-plot micropore volume are the meaningful results.",
     dubinin(0.42, 7.0, 40), 0.0502, LOW + ADS, DES[::2]),
    ("example-type-II-silica", "Type II: non-porous silica",
     "Unrestricted multilayer adsorption on a non-porous or macroporous solid: BET applies; BJH means little.",
     gab(11.5, 110, 0.86), 0.2010, ADS, DES[::2]),
    ("example-type-III-polymer", "Type III: weakly adsorbing polymer",
     "Weak adsorbent–adsorbate interaction (BET C about 2): no clear monolayer, so the BET area is unreliable.",
     gab(4.0, 2.2, 0.9), 0.5030, ADS, DES[::2]),
    ("example-type-IVa-H1", "Type IV(a), H1: ordered mesopores, 7 nm",
     "Capillary condensation in uniform cylindrical mesopores with a narrow H1 loop: BET and BJH both apply.",
     pores(30, 0.03, 0.90, 7.0, 0.10), 0.0498, ADS, DES),
    ("example-type-IVa-H2", "Type IV(a), H2: ink-bottle pores",
     "Pores behind narrow necks empty all at once at the cavitation limit (P/P0 about 0.45): the BJH desorption "
     "peak near 4 nm is an artefact; use the adsorption branch.",
     pores(25, 0.02, 0.70, 7.5, 0.14, cavitation=0.45), 0.0755, ADS, DES),
    ("example-type-IVb-MCM", "Type IV(b): narrow mesopores, 3.5 nm",
     "Pores below about 4 nm fill and empty reversibly: a step without a hysteresis loop.",
     pores(40, 0.0, 0.80, 3.5, 0.08), 0.0350, ADS, DES[::2]),
    ("example-pulp-low-area", "Kraft pulp separator: low area",
     "About 0.9 m²/g and 0.15 g in the tube, i.e. some 0.14 m² in all: below what N2 measures well "
     "(1–2 m² in the tube). The scatter is real for such samples: use more mass, or Kr.",
     gab(0.205, 45, 0.85), 0.1512, ADS, DES[::2]),
]


def main():
    os.makedirs(OUT, exist_ok=True)
    for slug, name, comment, model, mass, ads, des in EXAMPLES:
        rng = random.Random(slug)
        noise_abs = 0.012 if "pulp" in slug else 0.0
        pts, t = [], 20.0
        for branch, xs in ((0, ads), (1, des)):
            for x0 in xs:
                x = x0 * (1 + (rng.random() - 0.5) * 0.004)
                n = model(x, bool(branch)) * (1 + (rng.random() - 0.5) * 0.002) + (rng.random() - 0.5) * 2 * noise_abs
                t += 3 + 6 * x
                pts.append([round(x, 6), round(x * P0, 4), P0, round(max(n, 0.0), 5), round(t, 1), branch])
        sample = {
            "format": "libresorb-sample-1", "id": "", "name": name, "comment": comment + " Synthetic data (a model, "
            "not a measurement).", "source": "example", "status": "Imported",
            "material": MATERIAL[slug][0],
            "mass": {"before_degas_g": mass},
            "degas": {"method": {"name": "%d °C" % MATERIAL[slug][1][0], "stages": [
                {"temp_C": MATERIAL[slug][1][0], "ramp_C_min": MATERIAL[slug][1][1], "soak_min": MATERIAL[slug][1][2]}]}},
            "analysis": {"method": {"name": "N2 isotherm (example)"}, "instrument": "example (synthetic)",
                         "points_columns": "P/P0, P mmHg, P0 mmHg, quantity cm3/g STP, time min, desorption",
                         "points": pts},
        }
        with open(os.path.join(OUT, slug + ".json"), "w") as f:
            json.dump(sample, f, indent=1, ensure_ascii=False)
            f.write("\n")
        print(slug, len(pts), "points")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Draw LibreSorb's icon: a type IV gas-sorption isotherm with its hysteresis loop (adsorption up, desorption
down), on the family's pale rounded tile. Writes resources/icon.svg; render with tools/render_icon.sh."""
import math, os
X0, X1, Y0, Y1 = 40, 216, 204, 56          # plot box in the 256 tile
def base(x): return 0.30 * (1 - math.exp(-x / 0.06)) + 0.17 * x
def ads(x): return base(x) + 0.45 / (1 + math.exp(-(x - 0.84) / 0.040))
def des(x): return base(x) + 0.45 / (1 + math.exp(-(x - 0.67) / 0.032))
def pt(x, n): return X0 + (X1 - X0) * x, Y0 - (Y0 - Y1) * n
def path(f, a, b, steps=240):
    pts = [pt(a + (b - a) * i / steps, f(a + (b - a) * i / steps)) for i in range(steps + 1)]
    return 'M' + ' L'.join('%.1f,%.1f' % p for p in pts)
xmax = 0.985
ads_d = path(ads, 0.0, xmax)
des_d = path(des, xmax, 0.42)
dots = ''.join('<circle cx="%.1f" cy="%.1f" r="5.2" fill="#ffffff" stroke="url(#ga)" stroke-width="3"/>' % pt(x, ads(x))
               for x in (0.04, 0.15, 0.35, 0.6, 0.82, 0.92))
svg = f'''<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256" width="256" height="256"><!-- LibreSorb: a type IV sorption isotherm with its hysteresis loop --><defs><linearGradient id="ga" x1="{X0}" x2="{X1}" gradientUnits="userSpaceOnUse"><stop offset="0" stop-color="#18b4a6"/><stop offset="1" stop-color="#3f5fff"/></linearGradient><linearGradient id="gd" x1="{X1}" x2="{X0+70}" gradientUnits="userSpaceOnUse"><stop offset="0" stop-color="#ef3fff"/><stop offset="1" stop-color="#ff7a3f"/></linearGradient></defs><rect x="8" y="8" width="240" height="240" rx="52" fill="#f4f3f0"/><line x1="{X0}" y1="212" x2="{X1}" y2="212" stroke="#c9c6bf" stroke-width="3.0" stroke-linecap="round"/><path d="{des_d}" fill="none" stroke="url(#gd)" stroke-width="7" stroke-linecap="round" stroke-linejoin="round"/><path d="{ads_d}" fill="none" stroke="url(#ga)" stroke-width="7" stroke-linecap="round" stroke-linejoin="round"/>{dots}</svg>'''
here = os.path.dirname(os.path.abspath(__file__))
open(os.path.join(here, '..', 'resources', 'icon.svg'), 'w').write(svg)
# small sizes (16-64 px): thicker lines, no point markers
bold = svg.replace('stroke-width="7"', 'stroke-width="14"').replace(dots, '').replace('stroke-width="3.0"', 'stroke-width="6"')
open(os.path.join(here, '..', 'resources', 'icon-bold.svg'), 'w').write(bold)
print('resources/icon.svg, icon-bold.svg written')

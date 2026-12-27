"""Draws art/buttons.png, the round stone buttons for fingers, from a few shapes. Only needed to change them: buttons.py (brew install librsvg)"""

import io
import os
import re
import subprocess

from PIL import Image

ART = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'art')
SIZE = 224
ICONS = {
    'sword': '<g transform="rotate(45 50 50)"><path d="M50 8 L55.5 17 V60 H44.5 V17 Z"/><path d="M50 13 V60" class="cut"/><path d="M31 60 Q50 56 69 60 L67 67 Q50 63 33 67 Z"/><path d="M46.5 66 H53.5 V82 H46.5 Z"/><circle cx="50" cy="87" r="5.5"/></g>',
    'hand': '<path d="M43 16 Q43 10 48 10 Q53 10 53 16 V43 L55 43 Q57 38 61.5 39 Q65 40 64.5 45 Q67 41 71 42.5 Q74 44 73.5 49 Q77 46.5 80 49 Q82 51 81.5 56 L79 70 Q77 80 70 87 H46 Q40 80 34 71 L24 57 Q20 51 24.5 48 Q29 46 33 51 L43 61 Z"/><path d="M55 46 V56 M64.5 48 V57 M73 52 V59" class="cut"/>',
    'jump': '<path d="M50 6 L78 38 H62 V58 H38 V38 H22 Z"/><path d="M16 80 Q50 60 84 80 Q50 100 16 80 Z M27 80.5 Q50 68 73 80.5 Q50 92 27 80.5 Z" fill-rule="evenodd"/>',
    'bow': '<path d="M30 10 Q84 24 74 90 L68 88 Q74 32 27 17 Z"/><path d="M29 14 L71 88" class="line"/><path d="M16 78 L63 34" class="line2"/><path d="M71 26 L68 42 L55 29 Z"/><path d="M12 72 L22 74 L20 84 L10 88 Z"/>',
    'eye': '<path d="M8 50 Q50 8 92 50 Q50 92 8 50 Z M50 31 A19 19 0 1 0 50 69 A19 19 0 1 0 50 31 Z" fill-rule="evenodd"/><circle cx="50" cy="50" r="10.5"/>',
    'butterfly': None,
    'bag': '<path d="M36 26 Q36 10 50 10 Q64 10 64 26 H57 Q57 17 50 17 Q43 17 43 26 Z"/><path d="M20 30 Q20 24 27 24 H73 Q80 24 80 30 L82 50 Q66 58 50 58 Q34 58 18 50 Z"/><path d="M17 56 Q33 64 44 64 V72 H56 V64 Q67 64 83 56 L85 80 Q86 90 75 90 H25 Q14 90 15 80 Z"/>',
}


def svg(icon):
    if icon is None:
        s = open(os.path.join(ART, 'butterfly.svg')).read()
        vb = [float(v) for v in re.search(r'viewBox="([^"]+)"', s)[1].replace(',', ' ').split()]
        body = re.sub(r'\s(fill|stroke|style|class)="[^"]*"', '', s[s.index('>', s.index('<svg')) + 1 : s.rindex('</svg>')])
        k = 100 / max(vb[2:])
        icon = f'<g transform="translate(50 50) scale({k}) translate({-vb[0] - vb[2] / 2} {-vb[1] - vb[3] / 2})">{body}</g>'
    art = f'<g transform="translate(20.5 20.5) scale(.59)">{icon}</g>'
    return f"""<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 100 100"><style>.cut{{fill:none;stroke:#3a2a10;stroke-opacity:.75;stroke-width:2.4;stroke-linecap:round}}.line{{fill:none;stroke:#e9c069;stroke-width:2}}.line2{{fill:none;stroke:#e9c069;stroke-width:4.5}}</style><defs>
<radialGradient id="s" cx=".42" cy=".32" r=".78"><stop offset="0" stop-color="#4b4d55"/><stop offset=".62" stop-color="#2a2b31"/><stop offset="1" stop-color="#121317"/></radialGradient>
<linearGradient id="r" x1=".2" y1="0" x2=".8" y2="1"><stop offset="0" stop-color="#f1cf7f"/><stop offset=".45" stop-color="#a67a2c"/><stop offset="1" stop-color="#4c3512"/></linearGradient>
<linearGradient id="g" x1=".2" y1="0" x2=".8" y2="1"><stop offset="0" stop-color="#ffe6a6"/><stop offset=".5" stop-color="#d6a144"/><stop offset="1" stop-color="#8b5f1f"/></linearGradient>
<filter id="t" x="0" y="0" width="1" height="1"><feTurbulence type="fractalNoise" baseFrequency=".5" numOctaves="3" seed="4"/><feColorMatrix values="0 0 0 0 0  0 0 0 0 0  0 0 0 0 0  0 0 0 .5 -.06"/><feComposite in2="SourceGraphic" operator="in"/></filter></defs>
<circle cx="50" cy="50" r="47" fill="#000" opacity=".45"/><circle cx="50" cy="50" r="45" fill="url(#s)"/><circle cx="50" cy="50" r="45" fill="#000" filter="url(#t)" opacity=".5"/>
<circle cx="50" cy="50" r="43.2" fill="none" stroke="url(#r)" stroke-width="3.4"/><circle cx="50" cy="50" r="40.6" fill="none" stroke="#000" stroke-opacity=".55" stroke-width="1.6"/>
<g fill="#0a0a0c" stroke="#0a0a0c" stroke-width="3" stroke-linejoin="round" opacity=".9" transform="translate(.9 1.3)">{art}</g><g fill="url(#g)">{art}</g></svg>"""


def draw(icon):
    return Image.open(
        io.BytesIO(
            subprocess.run(
                ['rsvg-convert', '-w', str(SIZE), '-h', str(SIZE)], input=svg(icon).encode(), capture_output=True, check=True
            ).stdout
        )
    ).convert('RGBA')


pics = [draw(i) for i in ICONS.values()]
strip = Image.new('RGBA', (SIZE * len(pics), SIZE))
for i, p in enumerate(pics):
    strip.paste(p, (i * SIZE, 0))
strip.save(os.path.join(ART, 'buttons.png'), optimize=True)

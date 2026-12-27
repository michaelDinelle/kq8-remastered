"""The settings this version is made for, instead of the installer's. Works on a fresh copy and on one that has been played."""

import os
import re


def key(n, code, name, word):
    return f'KeyChar{n}={code}\r\nKeyName{n}={name}\r\nKeyWord{n}={word}\r\n'


SETTINGS = [  # file, what to look for, what to put there
    ('Console.cs', r'FPSLimit \d+', 'FPSLimit 60'),
    ('Options.cs', r'D3D-display', 'Glide'),
    ('Options.cs', r'setBrightness \d+', 'setBrightness 44'),
    ('Options.cs', r'setShadowMask \d+', 'setShadowMask 15'),
    ('Options.cs', r'useDynamicLighting \d', 'useDynamicLighting 1'),
    ('Connor.sae', re.escape('[KEY] make insert'), '[KEY] make space'),
    ('movekeys.kq', re.escape(key(12, 32, '#91', 'space')), key(12, 9, '#93', 'tab')),
    ('movekeys.kq', re.escape(key(8, 9, '#93', 'tab')), key(8, 77, 'M', 'm')),
    ('movekeys.kq', re.escape(key(5, 45, '#82', 'insert')), key(5, 32, '#91', 'space')),
]


def apply(folder):
    for name, was, now in SETTINGS:
        file = os.path.join(folder, name)
        text = open(file, 'rb').read()
        new, n = re.subn(was.encode(), lambda _: now.encode(), text)
        assert n == 1 or now.encode() in text, f'{name} is not as expected: no {was}'
        open(file, 'wb').write(new)

"""The app's icon, cut from the main menu of your own copy. Usage: icon.py GAMEFOLDER OUTFOLDER (writes icon.png, icon.icns, icon.ico)"""

import os
import sys

from PIL import Image
from pictures import palette, picture

game, out = sys.argv[1:3]
gui = os.path.join(game, 'GAME', '8Gui')
mask = Image.fromarray(palette(os.path.join(gui, 'Menus.ppl'))[picture(os.path.join(gui, 'Main18.pbm'))])
icon = mask.crop((190, 22, 631, 463)).resize((1024, 1024), Image.LANCZOS)
os.makedirs(out, exist_ok=True)
icon.save(os.path.join(out, 'icon.png'))
icon.save(os.path.join(out, 'icon.icns'))
icon.save(os.path.join(out, 'icon.ico'), sizes=[(s, s) for s in (16, 24, 32, 48, 64, 128, 256)])

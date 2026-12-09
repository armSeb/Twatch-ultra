import os, sys
from PIL import Image, ImageDraw
# compose.py out.png shot1 shot2 ... : écrans 410x502 en pleine taille, coins arrondis, 20 px de blanc entre eux
out, names = sys.argv[1], sys.argv[2:]
R, GAP = 96, 20
ims = []
for n in names:
    im = Image.open(os.path.join(os.environ['SHOTS'], n + '.ppm')).convert('RGB')
    m = Image.new('L', im.size, 0); ImageDraw.Draw(m).rounded_rectangle((0, 0, im.width - 1, im.height - 1), R, fill=255)
    bg = Image.new('RGB', im.size, (32, 32, 32)); bg.paste(im, (0, 0), m); ims.append(bg)
W = sum(i.width for i in ims) + GAP * (len(ims) - 1)
s = Image.new('RGB', (W, 502), (255, 255, 255)); x = 0
for i in ims: s.paste(i, (x, 0)); x += i.width + GAP
s.save(out, optimize=True)

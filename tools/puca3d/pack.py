"""
pack.py — assemble assets/puca.pak à partir des .msh, des décors et des icônes.
    python3 pack.py <msh> <décors> <icônes> <sortie.pak>
Format : "PPAK", nombre, puis {nom[16], position, longueur, taille décompressée}.
"""
import sys, os, glob, struct, zlib, io, subprocess, tempfile
import numpy as np
from PIL import Image
from palette import props_albedo

MSH, SC, ICO, OUT = sys.argv[1:5]
E = []
def raw(n, b): E.append((n, b, 0))
def pack(n, b):
    c = zlib.compressobj(9, zlib.DEFLATED, -15); E.append((n, c.compress(b) + c.flush(), len(b)))

srgb = lambda c: [round(255 * min(1, max(0, x)) ** (1 / 2.0)) for x in c]
raw('props', bytes(sum((srgb(props_albedo(t)) for t in range(64)), [])))
for p in sorted(glob.glob(MSH + '/*.msh')):
    n = os.path.basename(p)[:-4]
    if not n.startswith('i_') and n not in ('heart',): pack(n, open(p, 'rb').read())

for s in ('lande', 'foret', 'falaise'):
    for k, t in (('j', 'jour'), ('n', 'nuit')):
        a = np.array(Image.open(f'{SC}/{s}-{t}.png').convert('RGBA')).astype(np.float32)
        if k == 'j': m = a[..., 3].astype(np.uint8); m[m > 250] = 255; m[m < 5] = 0; pack(f'{s}-m', m.tobytes())
        # sous le ciel, prolonge le relief : ni halo ni détail inutile dans le JPEG
        rgb, al = a[..., :3].copy(), a[..., 3]
        for x in range(rgb.shape[1]):
            top = np.argmax(al[:, x] > 200)
            hole = al[:, x] < 200; last = rgb[top, x]
            for y in range(rgb.shape[0]):
                if hole[y]: rgb[y, x] = last
                else: last = rgb[y, x]
        o = io.BytesIO(); Image.fromarray(rgb.astype(np.uint8)).save(o, 'JPEG', quality=82, subsampling=2); raw(f'{s}-{k}', o.getvalue())

def icon(n, im):
    a = np.array(im.convert('RGBA')).astype(int)
    c = (np.minimum(a[..., 0] + 4, 255) >> 3 << 11 | np.minimum(a[..., 1] + 2, 255) >> 2 << 5 | np.minimum(a[..., 2] + 4, 255) >> 3).astype('<u2')
    c[a[..., 3] == 0] = 0; pack('@' + n, c.tobytes() + a[..., 3].astype(np.uint8).tobytes())
for p in sorted(glob.glob(ICO + '/*.png')):
    n = os.path.basename(p)[:-4]; icon(n[2:] if n.startswith('i_') else n, Image.open(p))

def write():
    with open(OUT, 'wb') as f:
        off = 8 + 28 * len(E); body = b''
        f.write(b'PPAK' + struct.pack('<I', len(E)))
        for n, b, r in E:
            while (off + len(body)) % 4: body += b'\0'
            f.write(struct.pack('<16sIII', n.encode(), off + len(body), len(b), r)); body += b
        f.write(body)
write()
# icônes des trois formes, par le moteur de la montre
H = os.path.dirname(os.path.abspath(__file__)); M = H + '/../../main'; S = H + '/../../host_tests/stubs_puca'; L = os.environ['LVGL']
with tempfile.TemporaryDirectory() as t:
    subprocess.run(['gcc', '-O2', '-w', '-DLV_CONF_INCLUDE_SIMPLE', f'-I{H}/../capture', f'-I{S}', f'-I{M}', f'-I{L}/..', f'-I{L}', H + '/formicon.c', M + '/puca3d.c', M + '/puca_actor.c', M + '/puca_pack.c',
                    L + '/src/libs/tjpgd/tjpgd.c', '-DLV_USE_TJPGD=1', '-lm', '-lz', '-o', t + '/fi'], check=True)
    for i, n in ((2, 'f_hare'), (3, 'f_horse'), (4, 'f_goat')):
        b = subprocess.run([t + '/fi', str(i)], env={'PUCA_PAK': OUT}, stdout=subprocess.PIPE, check=True).stdout
        d = np.frombuffer(b[b.index(b'ENDHDR\n') + 7:], np.uint8).reshape(288, 288, 4)
        icon(n, Image.fromarray(d).convert('RGBa').resize((72, 72), Image.BOX).convert('RGBA'))
write()
print(OUT, os.path.getsize(OUT), 'octets')
for k in ('-', '@', ''): print(k or 'maillages', sum(len(b) for n, b, _ in E if (k and k in n) or (not k and '-' not in n and '@' not in n)))

"""
icons.py — rend les icônes de l'app Púca avec Cycles à partir des maillages de mesh.py.
    python3 icons.py <dossier des .msh> <dossier de sortie>        → 72×72 RGBA
"""
import bpy, sys, math, struct, glob, os
import numpy as np
from palette import props_albedo

SRC, OUT = sys.argv[1:3]
NAMES = ['apple', 'cake', 'potion', 'clover', 'heart', 'chest', 'scarf', 'torc', 'crown', 'wisp'] + \
        sorted(os.path.basename(p)[:-4] for p in glob.glob(SRC + '/i_*.msh'))
os.makedirs(OUT, exist_ok=True)


def load(p):
    b = open(p, 'rb').read()
    _, nv, a, h, e, _, _ = struct.unpack_from('<4sHHHHHH', b)
    v = np.frombuffer(b, dtype=[('p', '<i2', 3), ('n', 'i1', 3), ('t', 'u1'), ('r', 'u1', 6)], count=nv, offset=32 + 128)
    return v['p'] / 8192, v['n'] / 127, v['t'] / 4, np.frombuffer(b, '<u2', 3 * (a + h + e), 160 + 16 * nv).reshape(-1, 3)


bpy.ops.wm.read_factory_settings(use_empty=True)
s = bpy.context.scene
s.render.engine = 'CYCLES'; s.cycles.samples = 48; s.cycles.use_denoising = True
s.render.resolution_x = s.render.resolution_y = 144; s.render.film_transparent = True
s.view_settings.view_transform = 'Standard'
s.render.image_settings.color_mode = 'RGBA'
w = bpy.data.worlds.new('w'); s.world = w; w.use_nodes = True
bg = next(x for x in w.node_tree.nodes if x.type == 'BACKGROUND'); bg.inputs[0].default_value = (.75, .82, 1, 1); bg.inputs[1].default_value = .7
for rot, e, sz in (((math.radians(50), 0, math.radians(50)), 3.2, 20), ((math.radians(80), 0, math.radians(-150)), 1.6, 5)):
    l = bpy.data.lights.new('l', 'SUN'); l.energy = e; l.angle = math.radians(sz); o = bpy.data.objects.new('l', l); o.rotation_euler = rot; s.collection.objects.link(o)
c = bpy.data.cameras.new('c'); c.type = 'ORTHO'; cam = bpy.data.objects.new('c', c); s.collection.objects.link(cam); s.camera = cam
cam.location = (6, 2.1, 1.9); cam.rotation_euler = (math.radians(75), 0, math.radians(109))
m = bpy.data.materials.new('m'); m.use_nodes = True
n, k = m.node_tree.nodes, m.node_tree.links
b = next(x for x in n if x.type == 'BSDF_PRINCIPLED'); at = n.new('ShaderNodeVertexColor'); at.layer_name = 'c'
k.new(at.outputs[0], b.inputs['Base Color']); b.inputs['Roughness'].default_value = .32; b.inputs['Coat Weight'].default_value = .35
R = np.array(cam.rotation_euler.to_matrix())
for name in NAMES:
    v, nr, t, f = load(f'{SRC}/{name}.msh')
    me = bpy.data.meshes.new(name); me.from_pydata(v.tolist(), [], f.tolist()); me.update()
    me.polygons.foreach_set('use_smooth', [True] * len(me.polygons)); me.normals_split_custom_set_from_vertices(nr.tolist())
    col = me.color_attributes.new('c', 'FLOAT_COLOR', 'POINT')
    a = np.ones((len(v), 4)); a[:, :3] = np.array([props_albedo(x) for x in t]); col.data.foreach_set('color', a.astype(np.float32).ravel())
    me.materials.append(m); o = bpy.data.objects.new(name, me); s.collection.objects.link(o)
    q = v @ R                                          # cadrage serré
    lo, hi = q.min(0), q.max(0); c.ortho_scale = max(hi[0] - lo[0], hi[1] - lo[1]) * 1.08
    ctr = R @ np.array([(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, hi[2] + 3]); cam.location = ctr
    s.render.filepath = f'{OUT}/{name}.png'; bpy.ops.render.render(write_still=True)
    bpy.data.objects.remove(o)
from PIL import Image
for name in NAMES: Image.open(f'{OUT}/{name}.png').resize((72, 72), Image.LANCZOS).save(f'{OUT}/{name}.png')

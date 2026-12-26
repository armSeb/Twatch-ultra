"""
scenes.py — rend les décors du Púca avec Cycles (Blender), de jour et de nuit.

    python3 scenes.py <dossier> [lande|foret|falaise] [jour|nuit]

La caméra est celle du moteur de la montre (main/app_puca.c, HOME_CAM) : la
créature posée à l'origine tombe pile dans le décor. Le ciel reste transparent,
la montre le dessine (heure, vrais lever et coucher du soleil, lune, étoiles).
Sortie : <scène>-<jour|nuit>.png en RGBA 410×502.
"""
import bpy, sys, math, os
import numpy as np
from mathutils import noise, Vector

OUT = sys.argv[1]
RNG = np.random.default_rng(11)


def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    s = bpy.context.scene
    s.render.engine = 'CYCLES'
    s.cycles.device = 'CPU'; s.cycles.samples = int(os.environ.get('SPP', 96)); s.cycles.use_denoising = True
    s.cycles.max_bounces = 5; s.cycles.transparent_max_bounces = 6
    s.render.resolution_x, s.render.resolution_y = 410, 502
    s.render.film_transparent = True
    s.view_settings.view_transform = 'AgX'
    try: s.view_settings.look = 'AgX - Medium High Contrast'
    except Exception: pass
    cam = bpy.data.cameras.new('c'); o = bpy.data.objects.new('c', cam); s.collection.objects.link(o); s.camera = o
    o.location = (0, -6.2, 1.75); o.rotation_euler = (math.pi / 2 - .14, 0, 0)
    cam.sensor_fit = 'HORIZONTAL'; cam.sensor_width = 36; cam.lens = 36 * 760 / 410; cam.shift_y = 11 / 410
    cam.dof.use_dof = True; cam.dof.focus_distance = 6.3; cam.dof.aperture_fstop = .9
    return s


def mat(name, col, rough=.85, emit=None, power=0, var=.25, scale=6, sub=0, trans=0):
    """matière mate, couleur légèrement variée par un bruit"""
    m = bpy.data.materials.new(name)
    try: m.use_nodes = True
    except Exception: pass
    n, l = m.node_tree.nodes, m.node_tree.links
    b = next(x for x in n if x.type == 'BSDF_PRINCIPLED')
    b.inputs['Roughness'].default_value = rough
    t = n.new('ShaderNodeTexNoise'); t.inputs['Scale'].default_value = scale; t.inputs['Detail'].default_value = 5
    g = n.new('ShaderNodeTexCoord'); l.new(g.outputs['Object'], t.inputs['Vector'])
    r = n.new('ShaderNodeValToRGB')
    c = np.array(col)
    r.color_ramp.elements[0].position = .3; r.color_ramp.elements[1].position = .7
    r.color_ramp.elements[0].color = (*(c * (1 - var)), 1); r.color_ramp.elements[1].color = (*np.minimum(c * (1 + var), 1), 1)
    l.new(t.outputs['Fac'] if 'Fac' in t.outputs else t.outputs[0], r.inputs[0]); l.new(r.outputs[0], b.inputs['Base Color'])
    if emit: b.inputs['Emission Color'].default_value = (*emit, 1); b.inputs['Emission Strength'].default_value = power
    if trans: b.inputs['Transmission Weight'].default_value = trans
    if sub: b.inputs['Subsurface Weight'].default_value = sub; b.inputs['Subsurface Radius'].default_value = (.2, .2, .2)
    return m


def obj(name, v, f, m, smooth=True, link=True, colors=None):
    me = bpy.data.meshes.new(name); me.from_pydata([tuple(map(float, x)) for x in v], [], [tuple(map(int, x)) for x in f]); me.update()
    if smooth: me.polygons.foreach_set('use_smooth', [True] * len(me.polygons))
    me.materials.append(m)
    o = bpy.data.objects.new(name, me)
    if link: bpy.context.scene.collection.objects.link(o)
    return o


def inst(o, loc, rot=(0, 0, 0), s=1):
    q = bpy.data.objects.new(o.name, o.data); q.location = loc; q.rotation_euler = rot
    q.scale = (s, s, s) if np.isscalar(s) else s
    bpy.context.scene.collection.objects.link(q); return q


def fbm(x, y, s=1.0, o=4, z=0.0):
    a, r, t = 1, 0, 0
    for i in range(o):
        r += a * noise.noise(Vector((x * s, y * s, z + i * 7.1))); t += a; a *= .5; s *= 2.03
    return r / t


def ground(h, m, x0=-30, x1=30, y0=-7, y1=60, nx=220, ny=260):
    """terrain maillé, plus fin près de la caméra ; h(x, y) = hauteur"""
    ys = y0 + (y1 - y0) * (np.linspace(0, 1, ny) ** 2.2)
    v, f = [], []
    for j, y in enumerate(ys):
        w = 2.2 + (y - y0) * .62
        for i in range(nx):
            x = max(x0, min(x1, w * (2 * i / (nx - 1) - 1))); v.append((x, y, h(x, y)))
    for j in range(ny - 1):
        for i in range(nx - 1): a = j * nx + i; f.append((a, a + 1, a + nx + 1, a + nx))
    return obj('sol', v, f, m)


def tuft(m, n=90, r=.28, h=.16, w=.008, lean=.5, name='herbe'):
    v, f = [], []
    for _ in range(n):
        a, d = RNG.uniform(0, 2 * math.pi), r * math.sqrt(RNG.uniform())
        x, y = d * math.cos(a), d * math.sin(a); b = RNG.uniform(0, 2 * math.pi); H = h * RNG.uniform(.5, 1.25)
        lx, ly = [lean * H * RNG.normal(0, .6) for _ in range(2)]
        px, py = w * math.cos(b), w * math.sin(b); k = len(v)
        for t in (0, .5, .85): v += [(x + lx * t * t - px * (1 - t * .6), y + ly * t * t - py * (1 - t * .6), H * t), (x + lx * t * t + px * (1 - t * .6), y + ly * t * t + py * (1 - t * .6), H * t)]
        v.append((x + lx, y + ly, H * .98))
        f += [(k, k + 1, k + 3, k + 2), (k + 2, k + 3, k + 5, k + 4), (k + 4, k + 5, k + 6)]
    return obj(name, v, f, m, link=False)


def scatter(tufts, h, n, y0, y1, ok=lambda x, y: True, s=(.7, 1.4), xs=.36):
    for _ in range(n):
        y = y0 + (y1 - y0) * RNG.uniform() ** 1.7; w = .8 + (y + 6.2) * xs; x = RNG.uniform(-w, w)
        k = ok(x, y)
        if not k: continue
        inst(tufts[RNG.integers(len(tufts))], (x, y, h(x, y) - .01), (0, 0, RNG.uniform(0, 6.28)), RNG.uniform(*s) * (k if k is not True else 1))


def rock(m, seed, sx=1, sy=1, sz=1, rough=.22, n=3, flat=0):
    import bmesh
    bm = bmesh.new(); bmesh.ops.create_icosphere(bm, subdivisions=5, radius=1)
    for q in bm.verts:
        p = q.co.copy(); d = 1 + rough * fbm(p.x * 1.1, p.y * 1.1, 1, 4, p.z * 1.1 + seed) * 2
        c = max(abs(p.x), abs(p.y), abs(p.z)) ; d *= 1 / (c ** .55)      # un peu équarrie
        q.co = Vector((p.x * d * sx, p.y * d * sy, p.z * d * sz))
    me = bpy.data.meshes.new('roc'); bm.to_mesh(me); bm.free()
    me.polygons.foreach_set('use_smooth', [True] * len(me.polygons)); me.materials.append(m)
    return bpy.data.objects.new('roc', me)


def put(o, loc, rot=(0, 0, 0)): o.location = loc; o.rotation_euler = rot; bpy.context.scene.collection.objects.link(o); return o


def mushroom(cap, stem, h=.3, r=.16):
    v, f = [], []
    pr = [(.18 * r + .02, 0), (.2 * r, h * .5), (.24 * r, h * .85)]
    pc = [(.2 * r, h * .84), (r, h * .78), (r * 1.02, h * .86), (r * .8, h * 1.08), (r * .42, h * 1.22), (.001, h * 1.27)]
    os_ = []
    for p, m in ((pr, stem), (pc, cap)):
        v, f = [], []
        for x, z in p:
            for j in range(20): a = 2 * math.pi * j / 20; v.append((x * math.cos(a), x * math.sin(a), z))
        for i in range(len(p) - 1):
            for j in range(20): f.append((i * 20 + j, i * 20 + (j + 1) % 20, (i + 1) * 20 + (j + 1) % 20, (i + 1) * 20 + j))
        os_.append(obj('champi', v, f, m, link=False))
    return os_


def light(day, warm=1.0, sun=(math.radians(52), 0, math.radians(-38))):
    s = bpy.context.scene
    w = bpy.data.worlds.new('w'); s.world = w
    try: w.use_nodes = True
    except Exception: pass
    bg = next(x for x in w.node_tree.nodes if x.type == 'BACKGROUND')
    bg.inputs[0].default_value = (.45, .62, .95, 1) if day else (.03, .055, .16, 1)
    bg.inputs[1].default_value = .75 if day else 1.15
    l = bpy.data.lights.new('soleil', 'SUN'); l.energy = 4.6 if day else .85; l.angle = math.radians(1.5 if day else 3)
    l.color = (1, .92, .78) if day else (.55, .68, 1)
    o = bpy.data.objects.new('soleil', l); o.rotation_euler = sun; s.collection.objects.link(o)


def lamp(loc, col, e, r=.1):
    l = bpy.data.lights.new('p', 'POINT'); l.energy = e; l.color = col; l.shadow_soft_size = r
    o = bpy.data.objects.new('p', l); o.location = loc; bpy.context.scene.collection.objects.link(o)


def haze(day, col=None, d0=8, d1=70, k=.75):
    """brume : mélange vers une couleur de lointain selon la distance (sur toutes les matières)"""
    col = col or ((.50, .66, .86) if day else (.022, .038, .11))
    for m in bpy.data.materials:
        if not m.node_tree or m.name.startswith('lueur'): continue
        n, l = m.node_tree.nodes, m.node_tree.links
        out = next(x for x in n if x.type == 'OUTPUT_MATERIAL'); src = out.inputs[0].links[0].from_socket
        e = n.new('ShaderNodeEmission'); e.inputs[0].default_value = (*col, 1); e.inputs[1].default_value = 1
        c = n.new('ShaderNodeCameraData'); r = n.new('ShaderNodeMapRange')
        r.inputs[1].default_value = d0; r.inputs[2].default_value = d1; r.inputs[3].default_value = 0; r.inputs[4].default_value = k
        mx = n.new('ShaderNodeMixShader'); p = n.new('ShaderNodeLightPath'); mu = n.new('ShaderNodeMath'); mu.operation = 'MULTIPLY'
        l.new(c.outputs['View Distance'], r.inputs[0]); l.new(r.outputs[0], mu.inputs[0]); l.new(p.outputs['Is Camera Ray'], mu.inputs[1])
        l.new(mu.outputs[0], mx.inputs[0]); l.new(src, mx.inputs[1]); l.new(e.outputs[0], mx.inputs[2]); l.new(mx.outputs[0], out.inputs[0])


def clairiere(x, y):       # place de la créature : herbe rase
    d = math.hypot(x / 1.9, (y - .4) / 1.3)
    return .32 if d < .8 else .32 + .68 * min(1, (d - .8) / .7)


def flowers(h, n, cols, y0=-3.5, y1=14, power=0):
    for c in cols:
        m = mat('fleur' if not power else 'lueur-fl', c, var=.1, emit=c if power else None, power=power)
        st = mat('tige', (.1, .22, .05))
        v, f = [], []
        for _ in range(7):
            a, d = RNG.uniform(0, 6.28), .16 * RNG.uniform(); x, y, z = d * math.cos(a), d * math.sin(a), RNG.uniform(.1, .2)
            for p in range(5):
                b = 6.28 * p / 5; k = len(v)
                v += [(x, y, z), (x + .022 * math.cos(b - .5), y + .022 * math.sin(b - .5), z + .008), (x + .034 * math.cos(b), y + .034 * math.sin(b), z + .004), (x + .022 * math.cos(b + .5), y + .022 * math.sin(b + .5), z + .008)]
                f.append((k, k + 1, k + 2, k + 3))
        o = obj('fl', v, f, m, smooth=False, link=False)
        scatter([o], h, n, y0, y1, ok=lambda x, y: math.hypot(x / 1.7, (y - .4) / 1.1) > 1)


# ------------------------------------------------------------------ décors
def lande(day):
    light(day)
    def h(x, y):
        z = .06 * fbm(x, y, .5)
        z += .9 * max(0, (y - 5) / 18) * (1 + 1.2 * fbm(x, y, .09, 3)) * (1.4 if x > 0 else .8)
        z += 5.5 * max(0, min(1, (y - 26) / 22)) ** 1.5 * (.55 + 1.3 * abs(fbm(x + 40, y, .035, 5)))
        return z
    ground(h, mat('sol', (.10, .19, .035), var=.45, scale=3))
    g = [tuft(mat('herbe%d' % i, c, rough=.6, var=.3, scale=9), h=.17) for i, c in enumerate([(.12, .27, .035), (.17, .31, .05), (.09, .21, .04), (.26, .30, .07)])]
    scatter(g, h, 9000, -4.6, 17, ok=clairiere)
    far = [tuft(mat('herbeL%d' % i, c, var=.3), n=60, r=.7, h=.32, w=.03) for i, c in enumerate([(.13, .27, .04), (.2, .3, .06), (.24, .11, .2)])]
    scatter(far, h, 5000, 12, 40, s=(.8, 1.5))
    flowers(h, 90, [(.75, .62, .9), (.95, .85, .3), (.9, .9, .95)])
    bru = tuft(mat('bruyere', (.38, .12, .34), var=.35), n=160, r=.34, h=.26, w=.014, lean=.35)
    scatter([bru], h, 130, 1.8, 15, ok=lambda x, y: abs(x) > 1 or y > 4)
    # cercle de pierres levées, avec un trilithe
    st = mat('pierre', (.33, .33, .32), var=.4, scale=2.5)
    for i, (x, y, s, r) in enumerate([(-1.35, 3.2, 1.0, .1), (-2.3, 5.2, .95, -.08), (-1.0, 7.6, .8, .05), (1.0, 8.3, .85, -.06), (2.6, 6.4, 1.0, .1), (3.6, 9, .8, 0)]):
        put(rock(st, i * 3.3, .36 * s, .24 * s, 1.0 * s, .16), (x, y, h(x, y) + .7 * s), (r * .8, r, i * .9))
    for i in range(16):
        x, y = RNG.uniform(-4, 4), RNG.uniform(1.6, 12)
        if abs(x) < 1.3 and y < 3: continue
        put(rock(st, i * 5.1 + 2, *(RNG.uniform(.06, .2, 3) * (1.2, 1, .7)), .25), (x, y, h(x, y) + .03), (0, 0, i))
    if not day:       # feux follets entre les pierres
        w = mat('lueur-w', (.4, .8, 1), emit=(.35, .75, 1), power=5)
        for x, y, z in [(-1.75, 3.9, .8), (.9, 6.2, 1.0), (1.9, 4.4, .55), (-.3, 9, 1.3)]:
            put(rock(w, 1, .035, .035, .045, 0), (x, y, h(x, y) + z)); lamp((x, y, h(x, y) + z), (.4, .75, 1), 14)
    haze(day, d0=13, d1=75, k=.72)


def foret(day):
    light(day, sun=(math.radians(38), 0, math.radians(-32)))
    if day: bpy.context.scene.world.node_tree.nodes['Background'].inputs[0].default_value = (.5, .7, .55, 1)
    def h(x, y): return .08 * fbm(x, y, .45) + .05 * max(0, y - 3) * (1 + fbm(x, y, .15)) + .25 * max(0, abs(x) - 1.6) * .4
    ground(h, mat('mousse', (.07, .15, .03), var=.6, scale=2.2))
    g = [tuft(mat('h%d' % i, c, rough=.6, var=.3), h=.15, n=70) for i, c in enumerate([(.10, .25, .04), (.15, .3, .05), (.07, .18, .04)])]
    scatter(g, h, 5200, -4.6, 15, ok=clairiere)
    fe = mat('fougere', (.08, .26, .05), rough=.55, var=.35, sub=.1)
    v, f = [], []
    for a in np.linspace(0, 6.28, 9)[:-1]:
        for t in np.linspace(.08, 1, 20):
            r = .85 * t; z = .75 * t - .62 * t * t; w = .17 * math.sin(math.pi * min(1, t * .92 + .08)) + .01
            c = np.array([r * math.cos(a), r * math.sin(a), z]); s = np.array([-math.sin(a), math.cos(a), 0]); u = np.array([math.cos(a), math.sin(a), 0])
            for q in (-1, 1): k = len(v); v += [c, c + s * q * w * .5 + u * .03 + (0, 0, .015), c + s * q * w - (0, 0, .03), c + s * q * w * .5 - u * .012 + (0, 0, .015)]; f.append((k, k + 1, k + 2, k + 3))
    fo = obj('foug', v, f, fe, smooth=False, link=False)
    scatter([fo], h, 150, 1.6, 14, ok=lambda x, y: abs(x) > 1.5 or y > 4.2, s=(.6, 1.25))
    for x, y, s in [(-1.75, .6, .75), (1.85, 1.0, .8), (-1.6, -1.6, .55), (1.6, -1.9, .5)]: inst(fo, (x, y, h(x, y)), (0, 0, x), s)
    # vieux arbres tordus
    ec = mat('ecorce', (.13, .085, .05), rough=.95, var=.55, scale=5)
    def trunk(x, y, r, H, seed, lean=0):
        v, f = [], []; nu, nv = 40, 60
        for j in range(nv):
            t = j / (nv - 1); z = H * t; cx = x + lean * t * t + .25 * r * math.sin(z * 1.1 + seed); cy = y + .2 * r * math.cos(z * .9 + seed)
            for i in range(nu):
                a = 6.283 * i / nu
                R = r * (1 - .35 * t) * (1 + 1.1 * math.exp(-z * 2.4) * (.55 + .45 * math.sin(a * 5 + seed))) * (1 + .22 * fbm(math.cos(a) * 1.6 + seed, math.sin(a) * 1.6, 1.4, 4, z * .35) + .1 * math.sin(a * 9 + z * .8 + 3 * fbm(z, a, .6)))
                v.append((cx + R * math.cos(a), cy + R * math.sin(a), z + h(x, y) - .1))
        for j in range(nv - 1):
            for i in range(nu): f.append((j * nu + i, j * nu + (i + 1) % nu, (j + 1) * nu + (i + 1) % nu, (j + 1) * nu + i))
        obj('tronc', v, f, ec)
    trunk(-2.05, 3.0, .5, 7, 1, -.3); trunk(2.35, 3.9, .6, 7, 4, .4)
    for i, (x, y, r) in enumerate([(-.95, 8.5, .36), (.85, 10, .4), (-3.4, 7, .5), (3.9, 8.6, .5), (-2.2, 12, .4), (2.3, 13, .42), (0, 15, .4), (-4.6, 11, .5), (-1.1, 17, .4), (1.2, 18, .4), (3.4, 16, .4), (-3.2, 17, .4), (4.8, 14, .4)]): trunk(x, y, r, 12, i * 2.3 + 7, (-1) ** i * .5)
    # feuillage : nuages de feuilles
    le = mat('feuille', (.10, .26, .04), rough=.5, var=.45, scale=1.2, sub=.15)
    v, f = [], []
    for _ in range(900):
        p = RNG.normal(0, 1, 3); p = p / np.linalg.norm(p) * RNG.uniform(.4, 1) ** .5; a, b = RNG.normal(0, 1, (2, 3)); a /= np.linalg.norm(a); b = np.cross(a, b); b /= np.linalg.norm(b)
        k = len(v); s = RNG.uniform(.06, .11); v += [p - a * s, p + b * s * .5, p + a * s, p - b * s * .5]; f.append((k, k + 1, k + 2, k + 3))
    lf = obj('feu', v, f, le, smooth=False, link=False)
    for _ in range(190):
        y = RNG.uniform(3.5, 20); w = 1 + (y + 6) * .33
        inst(lf, (RNG.uniform(-w, w), y, 2.45 + y * .13 + RNG.uniform(0, 1.8) ** 1.5), tuple(RNG.uniform(0, 6, 3)), RNG.uniform(.5, .95))
    # champignons lumineux
    e = .35 if day else 1.7
    cp = [mat('lueur-c%d' % i, c, rough=.4, emit=c, power=e * p, var=.15) for i, (c, p) in enumerate([((.10, .75, .85), 1), ((.45, .25, .95), 1.2)])]
    stm = mat('lueur-pied', (.8, .85, .8), emit=(.3, .7, .8), power=.05 if day else .35)
    for i, (x, y, H) in enumerate([(-1.25, 1.75, .5), (-1.5, 1.4, .32), (-1.02, 1.95, .28), (1.4, 2.2, .55), (1.68, 1.9, .34), (1.15, 2.5, .26), (-1.5, -.9, .22), (1.55, -.6, .26), (1.38, -.85, .16), (.5, 5.2, .5), (-.4, 6, .4), (-2.4, 5.2, .6), (2.6, 6.4, .6)]):
        a, b = mushroom(cp[i % 2], stm, H, H * .52)
        for q in (a, b): put(q, (x, y, h(x, y) - .01), (0, .08 * (-1) ** i, i))
        if not day: lamp((x, y, h(x, y) + H * .7), (.2, .8, .95) if i % 2 == 0 else (.5, .35, 1), 34 * H * H * 4, .05)
    haze(day, col=(.42, .60, .40) if day else (.012, .035, .06), d0=7, d1=26, k=.88)


def falaise(day):
    light(day, sun=(math.radians(55), 0, math.radians(-50)))
    def edge(x): return 5.2 + 1.6 * fbm(x, 0, .22) - .25 * x
    def h(x, y):
        z = .06 * fbm(x, y, .5) + .05 * max(0, y)
        d = y - edge(x)
        return z if d < 0 else z - 9 * min(1, d / .5) ** .7
    ground(h, mat('sol', (.12, .20, .04), var=.45, scale=3), y1=9, ny=300)
    g = [tuft(mat('h%d' % i, c, rough=.6, var=.3), h=.17) for i, c in enumerate([(.14, .29, .04), (.2, .33, .06), (.28, .32, .09)])]
    scatter(g, h, 7000, -4.6, 7, ok=lambda x, y: clairiere(x, y) if y < edge(x) - .1 else False)
    flowers(h, 170, [(.95, .45, .65), (.95, .92, .95)], y1=5.5)        # arméries roses
    # falaises stratifiées qui s'éloignent
    st = mat('strates', (.20, .17, .13), var=.5, scale=1.4)
    gr = mat('dessus', (.16, .27, .06), var=.3, scale=.8)
    for k, (x0, y0, w, L, H) in enumerate([(-6.5, 15, 6.5, 9, 2.0), (-12, 27, 10.5, 12, 3.4), (-20, 44, 17, 18, 5.2), (12.5, 40, 6, 16, 3.6)]):
        v, f = [], []; nu, nv = 120, 60
        for j in range(nv):
            t = j / (nv - 1); z = -6 + (H + 6) * t
            for i in range(nu):
                a = 6.283 * i / nu; ca, sa = math.cos(a), math.sin(a); q = (abs(ca) ** 3 + abs(sa) ** 3) ** (-1 / 3)
                st_ = .05 * math.sin(z * 9 + fbm(ca * 3, sa * 3, 1) * 3) + .03 * math.sin(z * 23)
                R = 1 + .16 * fbm(ca * 2.5 + k, sa * 2.5, 1.5, 5, z * .12) + st_ + .1 * (1 - t)
                v.append((x0 + w * .5 * q * ca * R, y0 + L * .5 * q * sa * R, z + .3 * fbm(ca * 2, sa * 2, 1) * t))
        for j in range(nv - 1):
            for i in range(nu): f.append((j * nu + i, j * nu + (i + 1) % nu, (j + 1) * nu + (i + 1) % nu, (j + 1) * nu + i))
        obj('fal', v, f, st)
        top = [v[(nv - 1) * nu + i] for i in range(nu)]; c = np.mean(top, 0) + (0, 0, .35)
        v2 = top + [tuple(np.array(p) * .55 + c * .45 + (0, 0, .1)) for p in top] + [tuple(c)]
        obj('des', v2, [(i, (i + 1) % nu, nu + (i + 1) % nu, nu + i) for i in range(nu)] + [(nu + i, nu + (i + 1) % nu, 2 * nu) for i in range(nu)], gr)
    # mer
    se = mat('mer', (.01, .13, .20) if day else (.01, .03, .06), rough=.12, var=.2)
    v, f = [], []; nx, ny = 260, 300
    for j in range(ny):
        y = 4 + 150 * (j / (ny - 1)) ** 2.4
        for i in range(nx): x = (2 * i / (nx - 1) - 1) * (6 + y * .5); v.append((x, y, -4.2 + .10 * fbm(x * 1.6, y * .8, .7, 4)))
    for j in range(ny - 1):
        for i in range(nx - 1): a = j * nx + i; f.append((a, a + 1, a + nx + 1, a + nx))
    obj('mer', v, f, se)
    # tour ronde en ruine sur la falaise
    pi = mat('tour', (.36, .34, .30), var=.45, scale=6)
    v, f = [], []; tx, ty, tz = -5.2, 14.5, 2.2
    for j in range(40):
        t = j / 39
        for i in range(48): a = 6.283 * i / 48; R = .62 * (1 - .18 * t) * (1 + .03 * math.sin(j * 2.1) * math.sin(i * 1.7 + j)); v.append((tx + R * math.cos(a), ty + R * math.sin(a), tz + min(3.6 * t, 3.1 + .35 * math.sin(a * 2 + 1) + .18 * math.sin(a * 7))))
    for j in range(39):
        for i in range(48): f.append((j * 48 + i, j * 48 + (i + 1) % 48, (j + 1) * 48 + (i + 1) % 48, (j + 1) * 48 + i))
    obj('tour', v, f, pi)
    if not day:
        fe = mat('lueur-fen', (1, .7, .3), emit=(1, .6, .2), power=6)
        put(rock(fe, 1, .1, .1, .17, 0), (tx + .22, ty - .58, tz + 2.1)); lamp((tx + .5, ty - 1.4, tz + 2.1), (1, .6, .25), 60)
    r = mat('roc', (.3, .29, .27), var=.4)
    for i in range(12):
        x, y = RNG.uniform(-3, 3), RNG.uniform(1.8, 4.8)
        if y < edge(x) - .2: put(rock(r, i * 4.1, *(RNG.uniform(.07, .24, 3) * (1.2, 1, .7)), .25), (x, y, h(x, y) + .04), (0, 0, i))
    haze(day, col=(.30, .52, .85) if day else None, d0=14, d1=150, k=.62)


for sc in ([sys.argv[2]] if len(sys.argv) > 2 else ['lande', 'foret', 'falaise']):
    for t in ([sys.argv[3]] if len(sys.argv) > 3 else ['jour', 'nuit']):
        RNG = np.random.default_rng(11); noise.seed_set(5)
        s = reset(); {'lande': lande, 'foret': foret, 'falaise': falaise}[sc](t == 'jour')
        s.render.image_settings.file_format = 'PNG'; s.render.image_settings.color_mode = 'RGBA'
        s.render.filepath = f'{OUT}/{sc}-{t}.png'; bpy.ops.render.render(write_still=True)

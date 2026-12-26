"""
mesh.py — sculpte les cinq formes du Púca, l'œuf, les accessoires et les objets.

Chaque corps est une somme de volumes lissés (champ de distance), chaque volume
étant attaché à un os : les poids du squelette, la longueur du poil et la
teinte se déduisent des volumes voisins. Le champ est converti en triangles
(marching cubes) puis simplifié (modificateur Decimate de Blender).

Repère : +X vers l'avant du púca, +Y vers sa gauche, +Z vers le haut, sol à Z = 0.
Sortie : <dossier>/<nom>.msh (format décrit dans main/puca3d.h).

    python3 mesh.py <dossier> [nom…]        (Python 3.13, bpy, scikit-image)
"""
import math, struct, sys, os
import numpy as np
from skimage import measure
import bpy

# os (mêmes numéros que main/puca3d.h)
ROOT, CHEST, NECK, HEAD, JAW, EARL, EARR, TAIL1, TAIL2, \
    FLU, FLL, FRU, FRL, BLU, BLL, BRU, BRL, LIDL, LIDR, EYEL, EYER = range(21)
NB = 21
PARENT = [-1, ROOT, CHEST, NECK, HEAD, HEAD, HEAD, ROOT, TAIL1,
          CHEST, FLU, CHEST, FRU, ROOT, BLU, ROOT, BRU, HEAD, HEAD, HEAD, HEAD]

# matières (enum de main/puca3d.h) : poil, dur (teinte seule), œil
M_FUR, M_HARD, M_EYE = 0, 1, 2
# teintes 0..63 de la table d'éclairage
T_DARK, T_BODY, T_LIGHT, T_TIP = 3, 15, 29, 38    # rampe du pelage 0..39
T_HORN, T_HOOF, T_PINK, T_ACC = 44, 41, 51, 58


def rot(rx=0, ry=0, rz=0):
    rx, ry, rz = [math.radians(a) for a in (rx, ry, rz)]
    cx, sx, cy, sy, cz, sz = math.cos(rx), math.sin(rx), math.cos(ry), math.sin(ry), math.cos(rz), math.sin(rz)
    X = np.array([[1, 0, 0], [0, cx, -sx], [0, sx, cx]])
    Y = np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]])
    Z = np.array([[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]])
    return Z @ Y @ X


class Ell:
    def __init__(s, c, r, bone, tone=T_BODY, fur=0.5, R=None, k=None):
        s.c, s.r, s.bone, s.tone, s.fur, s.R, s.k = np.array(c, float), np.array(r, float), bone, tone, fur, R, k

    def d(s, p):
        q = p - s.c
        if s.R is not None: q = q @ s.R
        k0 = np.linalg.norm(q / s.r, axis=-1)
        k1 = np.linalg.norm(q / (s.r * s.r), axis=-1)
        return k0 * (k0 - 1) / np.maximum(k1, 1e-6)

    def box(s): m = s.r.max(); return s.c - m, s.c + m


class Cone:
    """capsule à deux rayons ; flat aplatit selon Y"""
    def __init__(s, a, b, ra, rb, bone, tone=T_BODY, fur=0.5, tone2=None, k=None, flat=1.0):
        s.a, s.b, s.ra, s.rb = np.array(a, float), np.array(b, float), ra, rb
        s.bone, s.tone, s.fur, s.tone2, s.k, s.flat = bone, tone, fur, tone2, k, flat

    def h(s, p):
        ba = s.b - s.a
        return np.clip(((p - s.a) @ ba) / max(ba @ ba, 1e-9), 0, 1)

    def d(s, p):
        h = s.h(p)
        q = p - s.a - h[..., None] * (s.b - s.a)
        if s.flat != 1.0: q = q * np.array([1, 1 / s.flat, 1])
        d = np.linalg.norm(q, axis=-1) - (s.ra + (s.rb - s.ra) * h)
        return d * min(1, s.flat)

    def box(s): m = max(s.ra, s.rb); return np.minimum(s.a, s.b) - m, np.maximum(s.a, s.b) + m


def mirror(prims, bones={FLU: FRU, FLL: FRL, BLU: BRU, BLL: BRL, EARL: EARR, EYEL: EYER, LIDL: LIDR}):
    out = []
    for p in prims:
        import copy
        q = copy.deepcopy(p)
        q.bone = bones.get(p.bone, p.bone)
        f = np.array([1, -1, 1])
        if isinstance(q, Ell):
            q.c = q.c * f
            if q.R is not None: q.R = np.diag(f) @ q.R @ np.diag(f)
        else: q.a, q.b = q.a * f, q.b * f
        out.append(q)
    return prims + out


def field(prims, p, k):
    """union lissée (minimum polynomial)"""
    d = None
    for pr in prims:
        e = pr.d(p)
        if d is None: d = e; continue
        kk = pr.k or k
        h = np.maximum(kk - np.abs(d - e), 0) / kk
        d = np.minimum(d, e) - h * h * kk * 0.25
    return d


def polygonise(prims, k, tris, res=84, cut=None):
    lo = np.min([p.box()[0] for p in prims], 0) - 0.06
    hi = np.max([p.box()[1] for p in prims], 0) + 0.06
    st = (hi - lo).max() / res
    n = np.ceil((hi - lo) / st).astype(int) + 1
    g = np.stack(np.meshgrid(*[lo[i] + st * np.arange(n[i]) for i in range(3)], indexing='ij'), -1)
    d = field(prims, g, k)
    if cut is not None: d = np.maximum(d, cut(g))
    v, f, _, _ = measure.marching_cubes(d.astype(np.float32), 0, spacing=(st,) * 3)
    v = v + lo
    v, f = decimate(v, f, tris)
    # recale les sommets sur la surface, normales exactes par le gradient
    fn = lambda q: field(prims, q, k)
    e = 1e-3
    def grad(q):
        return np.stack([(fn(q + np.eye(3)[i] * e) - fn(q - np.eye(3)[i] * e)) / (2 * e) for i in range(3)], -1)
    if cut is None:
        for _ in range(2):
            gr = grad(v); gn = np.maximum((gr * gr).sum(-1, keepdims=True), 0.05)
            v = v - gr * fn(v)[:, None] / gn
    nr = grad(v)
    nr /= np.maximum(np.linalg.norm(nr, axis=-1, keepdims=True), 1e-6)
    return v, f, nr


def decimate(v, f, tris):
    if len(f) <= tris: return v, f
    me = bpy.data.meshes.new('m'); me.from_pydata(v.tolist(), [], f.tolist()); me.update()
    ob = bpy.data.objects.new('m', me); bpy.context.collection.objects.link(ob)
    mo = ob.modifiers.new('d', 'DECIMATE'); mo.ratio = tris / len(f)
    ev = ob.evaluated_get(bpy.context.evaluated_depsgraph_get()); m2 = ev.to_mesh()
    v2 = np.array([x.co[:] for x in m2.vertices]); m2.calc_loop_triangles()
    f2 = np.array([t.vertices[:] for t in m2.loop_triangles])
    bpy.data.objects.remove(ob); bpy.data.meshes.remove(me)
    return v2, f2


def attributes(prims, v, nr, k, tint=None, ao=True):
    """poids des os, teinte, longueur du poil d'après les volumes proches"""
    D = np.stack([p.d(v) for p in prims], -1)
    W = np.exp(-np.maximum(D - D.min(-1, keepdims=True), 0) / (k * 0.45))
    bw = np.zeros((len(v), NB))
    tone = np.zeros(len(v)); fur = np.zeros(len(v))
    for i, p in enumerate(prims):
        bw[:, p.bone] += W[:, i]
        t = np.full(len(v), float(p.tone))
        if isinstance(p, Cone) and p.tone2 is not None: t += (p.tone2 - p.tone) * p.h(v)
        tone += W[:, i] * t; fur += W[:, i] * p.fur
    s = W.sum(-1); tone /= s; fur /= s
    if tint is not None: tone = tint(v, nr, tone)
    if ao:    # occultation : le champ remonte moins vite dans les creux
        occ = np.zeros(len(v))
        for h in (0.05, 0.12, 0.22):
            occ += np.clip(h - field(prims, v + nr * h, k), 0, h) / h
        occ += np.clip(0.18 - v[:, 2], 0, 0.18) * 1.2 * np.clip(-nr[:, 2] + 0.4, 0, 1)
        tone = tone * (1 - np.clip(occ * 0.34, 0, 0.72))
    o = np.argsort(-bw, -1)[:, :2]
    a = np.take_along_axis(bw, o, -1); a = a / a.sum(-1, keepdims=True)
    return o, a[:, 0], tone, fur


class Mesh:
    def __init__(s): s.sockets = []; s.v = []; s.g = {M_FUR: [], M_HARD: [], M_EYE: []}; s.n = 0; s.joint = np.zeros((NB, 3)); s.meta = [0] * 8

    def add(s, mat, v, f, n, bones, w, tone, fur, uv=None):
        # le sens des triangles suit les normales (face visible = antihoraire)
        a, b, c = v[f[:, 0]], v[f[:, 1]], v[f[:, 2]]
        fl = (np.cross(b - a, c - a) * (n[f[:, 0]] + n[f[:, 1]] + n[f[:, 2]])).sum(-1) < 0
        f = f.copy(); f[fl] = f[fl][:, [0, 2, 1]]
        s.v.append((v, n, bones, w, tone, fur, uv if uv is not None else np.zeros((len(v), 2)) - 1))
        s.g[mat].append(f + s.n); s.n += len(v)

    def body(s, prims, k, tris, tint=None, res=84):
        s.skin = (prims, k)
        v, f, n = polygonise(prims, k, tris, res)
        o, w, t, fu = attributes(prims, v, n, k, tint)
        s.add(M_FUR, v, f, n, o, w, t, fu)

    def hard(s, prims, k, tris, res=40, tint=None):
        v, f, n = polygonise(prims, k, tris, res)
        o, w, t, fu = attributes(prims, v, n, k, tint, ao=False)
        s.add(M_HARD, v, f, n, o, w, t, fu * 0)

    def leafy(s, prims, k, tris, res=40, tint=None, fur=1):
        """feuillage : même technique que le pelage, en mèches larges (p3_inst_t.coarse) ;
        fur=0 : pas de mèches, seulement le grain (pierre, écorce)"""
        v, f, n = polygonise(prims, k, tris, res)
        o, w, t, fu = attributes(prims, v, n, k, tint, ao=False)
        s.add(M_FUR, v, f, n, np.zeros((len(v), 2)), np.ones(len(v)), t, np.full(len(v), float(fur)))

    def rigid(s, mat, v, f, n, bone, tone, fur=0, uv=None):
        t = np.broadcast_to(np.asarray(tone, float), (len(v),)).copy()
        s.add(mat, v, f, n, np.full((len(v), 2), bone), np.ones(len(v)), t, np.full(len(v), float(fur)), uv)

    def eye(s, c, r, side, look=(1, 0, 0), lid_tone=T_BODY):
        """globe texturé (os œil) et paupière mobile (os paupière)"""
        eb, lb = (EYEL, LIDL) if side > 0 else (EYER, LIDR)
        c = np.array(c, float); L = np.array(look, float); L /= np.linalg.norm(L)
        # posé sur la peau : on cherche la surface le long du regard
        t = np.linspace(-.5, .5, 2001)[:, None]
        d = field(s.skin[0], c + t * L, s.skin[1])
        c = c + L * (t[np.where(d < 0)[0].max(), 0] - r * .52)
        s.sockets.append((c, r))
        up = np.array([0, 0, 1.0]); S = np.cross(up, L); S /= np.linalg.norm(S); U = np.cross(L, S)
        v, f = sphere(12, 6)                 # pôle = +X local
        P = np.stack([v[:, 0], v[:, 1], v[:, 2]], -1)
        w = c + r * (P[:, :1] * L + P[:, 1:2] * S + P[:, 2:3] * U)
        n = (w - c) / r
        ang = np.arccos(np.clip(P[:, 0], -1, 1)); rr = np.maximum(np.hypot(P[:, 1], P[:, 2]), 1e-6)
        q = np.minimum(ang / 1.75, 1) * 0.5
        uv = np.stack([0.5 + q * P[:, 1] / rr, 0.5 - q * P[:, 2] / rr], -1)
        s.rigid(M_EYE, w, f, n, eb, 0, uv=uv)
        # paupière supérieure : calotte, ouverte au repos (tournée vers l'arrière)
        v, f = sphere(10, 4, cap=math.radians(84))      # pôle = +X ; on la relève vers le haut-arrière
        P = v
        w = c + r * 1.10 * (P[:, 2:3] * -L + P[:, 1:2] * S + P[:, 0:1] * U)
        n = (w - c) / (r * 1.10)
        s.rigid(M_HARD, w, f, n, lb, lid_tone)
        s.joint[eb] = c; s.joint[lb] = c
        s.meta[4 + (0 if side > 0 else 2)] = int(round(math.degrees(math.atan2(L[1], L[0]))))
        s.meta[5 + (0 if side > 0 else 2)] = int(round(r * 1000))

    def write(s, path):
        for c, r in s.sockets:      # poil ras autour des yeux, cerne sombre
            v0 = s.v[0]; d = np.linalg.norm(v0[0] - c, axis=-1) / r
            v0[5][:] *= np.clip((d - 1.0) / 1.1, .05, 1); v0[4][:] *= np.clip((d - .6) / 1.0, .45, 1)
        cat = lambda i: np.concatenate([x[i] for x in s.v])
        v, n, b, w, t, fu, uv = [cat(i) for i in range(7)]
        tri = [np.concatenate(s.g[m]) if s.g[m] else np.zeros((0, 3), int) for m in range(3)]
        assert len(v) < 65536
        with open(path, 'wb') as o:
            o.write(struct.pack('<4sHHHHHH', b'PM3D', len(v), len(tri[0]), len(tri[1]), len(tri[2]), 0, 0))
            o.write(struct.pack('<8h', *s.meta))
            o.write(np.round(s.joint * 8192).astype('<i2').tobytes())
            if len(s.joint) % 2: o.write(b'\0\0')
            q = np.round(v * 8192)
            assert np.abs(q).max() < 32767, np.abs(v).max()
            # sommet, 16 octets : pos 3×i16, normale 3×i8, teinte u8, os 2×u8, poids u8, poil u8, uv 2×u8
            rec = np.zeros(len(v), dtype=[('p', '<i2', 3), ('n', 'i1', 3), ('t', 'u1'), ('b', 'u1', 2), ('w', 'u1'), ('f', 'u1'), ('uv', 'u1', 2)])
            rec['p'] = q; rec['n'] = np.round(n * 127); rec['t'] = np.clip(np.round(t * 4), 0, 255)
            rec['b'] = b; rec['w'] = np.round(w * 255); rec['f'] = np.clip(np.round(fu * 255), 0, 255)
            rec['uv'] = np.clip(np.round(uv * 255), 0, 255)
            o.write(rec.tobytes())
            for f in tri: o.write(f.astype('<u2').tobytes())
        print(os.path.basename(path), len(v), 'sommets', [len(f) for f in tri], 'triangles', v.min(0).round(2), v.max(0).round(2))


def sphere(nu, nv, cap=math.pi):
    """sphère unité, pôle +X, éventuellement une calotte"""
    v = [(1, 0, 0)]; f = []
    for j in range(1, nv + 1):
        a = cap * j / nv
        for i in range(nu):
            b = 2 * math.pi * i / nu
            v.append((math.cos(a), math.sin(a) * math.cos(b), math.sin(a) * math.sin(b)))
    for i in range(nu): f.append((0, 1 + i, 1 + (i + 1) % nu))
    for j in range(nv - 1):
        for i in range(nu):
            a, b = 1 + j * nu + i, 1 + j * nu + (i + 1) % nu
            f += [(a, a + nu, b), (b, a + nu, b + nu)]
    return np.array(v, float), np.array(f)


# ---------------------------------------------------------------- les formes
def fade(x, a, b): return np.clip((x - a) / (b - a), 0, 1)


def frost(scale=1.0, belly=0.5):
    """robe : dessous clair, dos sombre, extrémités givrées"""
    def f(v, n, t):
        u = np.clip(-n[:, 2], 0, 1)
        return t + belly * 14 * u * fade(v[:, 2], 0.1 * scale, 0.4 * scale)
    return f


def baby():
    m = Mesh(); J = m.joint
    J[ROOT] = (0, 0, .42); J[CHEST] = (.05, 0, .42); J[NECK] = (.08, 0, .5); J[HEAD] = (.08, 0, .52); J[JAW] = (.4, 0, .44)
    J[EARL] = (.02, .24, .86); J[EARR] = (.02, -.24, .86); J[TAIL1] = (-.4, 0, .36); J[TAIL2] = (-.52, 0, .42)
    J[FLU] = (.2, .2, .2); J[FLL] = (.22, .21, .08); J[BLU] = (-.16, .21, .2); J[BLL] = (-.16, .22, .08)
    for a, b in ((FLU, FRU), (FLL, FRL), (BLU, BRU), (BLL, BRL)): J[b] = J[a] * (1, -1, 1)
    side = [
        Cone((.02, .23, .82), (-.06, .37, 1.13), .105, .035, EARL, T_BODY, .45, T_TIP, k=.07),
        Cone((.2, .2, .2), (.24, .21, .07), .1, .085, FLL, T_BODY, .35, T_LIGHT),
        Cone((-.16, .21, .2), (-.13, .22, .07), .11, .09, BLL, T_BODY, .35, T_LIGHT),
        Ell((.33, .13, .47), (.12, .12, .1), HEAD, T_LIGHT, .35),
    ]
    body = mirror(side) + [
        Ell((0, 0, .46), (.43, .4, .38), ROOT, T_BODY, .9),
        Ell((.06, 0, .6), (.37, .37, .33), HEAD, T_BODY, .85),
        Ell((.05, 0, .95), (.09, .06, .12), HEAD, T_TIP, 1.0, rot(ry=-25)),
        Cone((-.38, 0, .36), (-.58, 0, .5), .1, .05, TAIL1, T_BODY, 1.0, T_TIP),
    ]
    m.body(body, .13, 900, frost(.8, .8))
    m.hard([Ell((.45, 0, .535), (.03, .045, .03), HEAD, T_PINK)], .05, 60, 14)
    for s in (1, -1): m.eye((.325, s * .165, .65), .135, s, (1, s * .42, .1))
    m.meta[:4] = [900, 420, 640, 0]
    return m


def teen():
    m = Mesh(); J = m.joint
    J[ROOT] = (-.2, 0, .55); J[CHEST] = (.1, 0, .57); J[NECK] = (.24, 0, .68); J[HEAD] = (.32, 0, .88); J[JAW] = (.5, 0, .85)
    J[EARL] = (.24, .15, 1.2); J[EARR] = J[EARL] * (1, -1, 1); J[TAIL1] = (-.46, 0, .62); J[TAIL2] = (-.68, 0, .74)
    J[FLU] = (.18, .15, .48); J[FLL] = (.19, .16, .24); J[BLU] = (-.3, .16, .48); J[BLL] = (-.34, .17, .24)
    for a, b in ((FLU, FRU), (FLL, FRL), (BLU, BRU), (BLL, BRL)): J[b] = J[a] * (1, -1, 1)
    side = [
        Cone((.23, .15, 1.16), (.12, .29, 1.52), .095, .03, EARL, T_BODY, .4, T_TIP, k=.07, flat=.8),
        Cone((.18, .15, .46), (.19, .16, .25), .115, .075, FLU, T_BODY, .35),
        Cone((.19, .16, .25), (.21, .16, .07), .075, .08, FLL, T_BODY, .3, T_LIGHT),
        Cone((-.3, .16, .48), (-.35, .17, .25), .15, .08, BLU, T_BODY, .35),
        Cone((-.35, .17, .25), (-.32, .17, .07), .075, .085, BLL, T_BODY, .3, T_LIGHT),
        Ell((.55, .1, .9), (.1, .09, .085), HEAD, T_LIGHT, .3),
    ]
    body = mirror(side) + [
        Ell((-.2, 0, .58), (.29, .24, .235), ROOT, T_BODY, .6),
        Ell((.1, 0, .6), (.24, .225, .235), CHEST, T_BODY, .7),
        Cone((.2, 0, .66), (.3, 0, .9), .18, .17, NECK, T_BODY, .75),
        Ell((.33, 0, 1.01), (.29, .275, .26), HEAD, T_BODY, .55),
        Ell((.22, 0, 1.28), (.12, .07, .1), HEAD, T_TIP, 1.0, rot(ry=-30)),
        Cone((.05, 0, 1.12), (-.04, 0, .82), .075, .06, NECK, T_TIP, 1.0, T_LIGHT, flat=.6),
        Cone((-.44, 0, .62), (-.68, 0, .76), .075, .1, TAIL1, T_BODY, 1.0, T_LIGHT),
        Cone((-.68, 0, .76), (-.8, 0, .95), .1, .03, TAIL2, T_LIGHT, 1.0, T_TIP),
    ]
    m.body(body, .11, 1150, frost(1.2, .7))
    m.hard([Ell((.655, 0, .95), (.03, .045, .03), HEAD, T_PINK)], .05, 60, 14)
    for s in (1, -1): m.eye((.515, s * .14, 1.06), .112, s, (1, s * .5, .08))
    m.meta[:4] = [1250, 700, 1040, 0]
    return m


def hare():
    m = Mesh(); J = m.joint
    J[ROOT] = (-.26, 0, .5); J[CHEST] = (.1, 0, .56); J[NECK] = (.24, 0, .72); J[HEAD] = (.32, 0, .95); J[JAW] = (.52, 0, .88)
    J[EARL] = (.22, .1, 1.2); J[EARR] = J[EARL] * (1, -1, 1); J[TAIL1] = (-.58, 0, .5); J[TAIL2] = (-.68, 0, .58)
    J[FLU] = (.2, .14, .48); J[FLL] = (.22, .15, .25); J[BLU] = (-.3, .2, .46); J[BLL] = (-.4, .22, .14)
    for a, b in ((FLU, FRU), (FLL, FRL), (BLU, BRU), (BLL, BRL)): J[b] = J[a] * (1, -1, 1)
    side = [
        Cone((.2, .1, 1.18), (.04, .16, 1.62), .07, .1, EARL, T_BODY, .3, T_BODY, k=.06, flat=.62),
        Cone((.04, .16, 1.62), (-.04, .2, 1.9), .1, .025, EARL, T_BODY, .3, T_TIP, k=.06, flat=.62),
        Cone((.2, .14, .46), (.22, .15, .25), .1, .062, FLU, T_BODY, .35),
        Cone((.22, .15, .25), (.26, .15, .06), .06, .065, FLL, T_BODY, .3, T_TIP),
        Ell((-.28, .19, .42), (.26, .14, .27), BLU, T_BODY, .55, rot(ry=20)),
        Cone((-.42, .22, .12), (-.05, .23, .065), .075, .075, BLL, T_BODY, .35, T_TIP),
        Ell((.53, .08, .93), (.1, .08, .08), HEAD, T_LIGHT, .35),
    ]
    body = mirror(side) + [
        Ell((-.24, 0, .52), (.32, .26, .28), ROOT, T_BODY, .7),
        Ell((.1, 0, .58), (.24, .21, .25), CHEST, T_BODY, .9),
        Cone((.2, 0, .7), (.3, 0, .95), .17, .15, NECK, T_LIGHT, .95),
        Ell((.33, 0, 1.03), (.25, .205, .21), HEAD, T_BODY, .5),
        Ell((-.62, 0, .56), (.12, .11, .12), TAIL1, T_TIP, 1.0),
    ]
    m.body(body, .1, 1250, frost(1.2, .7))
    m.hard([Ell((.64, 0, .97), (.026, .04, .026), HEAD, T_PINK)], .05, 60, 14)
    for s in (1, -1): m.eye((.45, s * .132, 1.085), .1, s, (1, s * .8, .06))
    m.meta[:4] = [1300, 720, 1060, 0]
    return m


def horse():
    m = Mesh(); J = m.joint
    J[ROOT] = (-.34, 0, .84); J[CHEST] = (.14, 0, .86); J[NECK] = (.34, 0, 1.0); J[HEAD] = (.56, 0, 1.42); J[JAW] = (.72, 0, 1.3)
    J[EARL] = (.45, .1, 1.62); J[EARR] = J[EARL] * (1, -1, 1); J[TAIL1] = (-.68, 0, .98); J[TAIL2] = (-.86, 0, .72)
    J[FLU] = (.26, .17, .76); J[FLL] = (.27, .17, .4); J[BLU] = (-.42, .18, .78); J[BLL] = (-.5, .18, .42)
    for a, b in ((FLU, FRU), (FLL, FRL), (BLU, BRU), (BLL, BRL)): J[b] = J[a] * (1, -1, 1)
    side = [
        Cone((.44, .1, 1.6), (.4, .15, 1.8), .055, .016, EARL, T_BODY, .2, T_LIGHT, k=.05),
        Cone((.26, .16, .78), (.27, .17, .42), .13, .062, FLU, T_BODY, .25),
        Cone((.27, .17, .42), (.28, .17, .15), .06, .062, FLL, T_BODY, .3, T_LIGHT),
        Ell((.28, .17, .13), (.085, .08, .07), FLL, T_TIP, 1.0),
        Cone((-.42, .17, .8), (-.51, .18, .44), .17, .068, BLU, T_BODY, .25),
        Cone((-.51, .18, .44), (-.46, .18, .15), .064, .062, BLL, T_BODY, .3, T_LIGHT),
        Ell((-.46, .18, .13), (.085, .08, .07), BLL, T_TIP, 1.0),
        Ell((.92, .055, 1.27), (.09, .065, .08), HEAD, T_LIGHT, .12),
    ]
    mane = []
    # crinière : mèches le long de l'encolure, pointes lumineuses
    for i, (x, z, r, b) in enumerate([(.44, 1.66, .075, HEAD), (.31, 1.56, .085, NECK), (.2, 1.42, .09, NECK),
                                      (.11, 1.27, .09, NECK), (.03, 1.13, .08, CHEST)]):
        mane.append(Cone((x + .03, 0, z), (x - .13, .05 * (-1) ** i, z - .07), r, .03, b, T_LIGHT, 1.0, T_TIP, flat=.62, k=.06))
    body = mirror(side) + mane + [
        Ell((-.34, 0, .86), (.32, .255, .255), ROOT, T_BODY, .35),
        Ell((-.05, 0, .84), (.36, .235, .235), ROOT, T_BODY, .35),
        Ell((.2, 0, .88), (.26, .235, .27), CHEST, T_BODY, .4),
        Cone((.28, 0, 1.0), (.5, 0, 1.4), .2, .135, NECK, T_BODY, .35),
        Ell((.56, 0, 1.45), (.2, .165, .185), HEAD, T_BODY, .25),
        Cone((.62, 0, 1.42), (.88, 0, 1.29), .145, .095, HEAD, T_BODY, .18, T_LIGHT),
        Ell((.58, 0, 1.66), (.13, .06, .07), HEAD, T_TIP, 1.0, rot(ry=35)),
        Cone((-.64, 0, 1.0), (-.86, 0, .78), .06, .105, TAIL1, T_BODY, 1.0, T_LIGHT),
        Cone((-.86, 0, .78), (-.95, 0, .36), .105, .035, TAIL2, T_LIGHT, 1.0, T_TIP),
    ]
    m.body(body, .1, 1500, frost(1.6, .4), res=96)
    hoof = mirror([Cone((.285, .17, .065), (.29, .17, .04), .062, .075, FLL, T_HOOF), Cone((-.455, .18, .065), (-.45, .18, .04), .062, .075, BLL, T_HOOF)])
    for h in hoof: m.hard([h], .02, 90, 14)
    for s in (1, -1):
        m.hard([Ell((.985, s * .045, 1.3), (.02, .02, .028), HEAD, T_DARK)], .02, 36, 9)
        m.eye((.65, s * .128, 1.49), .096, s, (1, s * 1.0, .06))
    m.meta[:4] = [1650, 960, 1480, 0]
    return m


def goat():
    m = Mesh(); J = m.joint
    J[ROOT] = (-.3, 0, .72); J[CHEST] = (.1, 0, .74); J[NECK] = (.28, 0, .88); J[HEAD] = (.44, 0, 1.18); J[JAW] = (.62, 0, 1.08)
    J[EARL] = (.38, .18, 1.24); J[EARR] = J[EARL] * (1, -1, 1); J[TAIL1] = (-.58, 0, .86); J[TAIL2] = (-.68, 0, .96)
    J[FLU] = (.2, .16, .64); J[FLL] = (.21, .17, .34); J[BLU] = (-.36, .17, .66); J[BLL] = (-.42, .18, .36)
    for a, b in ((FLU, FRU), (FLL, FRL), (BLU, BRU), (BLL, BRL)): J[b] = J[a] * (1, -1, 1)
    side = [
        Cone((.38, .16, 1.24), (.32, .38, 1.17), .06, .028, EARL, T_BODY, .3, T_LIGHT, k=.05, flat=1.),
        Cone((.2, .15, .66), (.21, .17, .36), .125, .06, FLU, T_BODY, .5),
        Cone((.21, .17, .36), (.23, .17, .13), .058, .058, FLL, T_BODY, .25, T_LIGHT),
        Cone((-.36, .16, .68), (-.43, .18, .38), .155, .064, BLU, T_BODY, .5),
        Cone((-.43, .18, .38), (-.39, .18, .13), .06, .058, BLL, T_BODY, .25, T_LIGHT),
        Ell((.72, .05, 1.08), (.085, .065, .075), HEAD, T_LIGHT, .15),
    ]
    body = mirror(side) + [
        Ell((-.3, 0, .73), (.29, .25, .245), ROOT, T_BODY, .9),
        Ell((-.02, 0, .7), (.33, .245, .245), ROOT, T_BODY, 1.0),
        Ell((.16, 0, .76), (.25, .235, .27), CHEST, T_BODY, 1.0),
        Cone((.24, 0, .88), (.4, 0, 1.14), .19, .145, NECK, T_BODY, .9),
        Ell((.44, 0, 1.21), (.19, .165, .175), HEAD, T_BODY, .35),
        Cone((.5, 0, 1.19), (.7, 0, 1.09), .135, .09, HEAD, T_BODY, .2, T_LIGHT),
        Cone((.68, 0, 1.0), (.63, 0, .76), .06, .02, JAW, T_LIGHT, 1.0, T_TIP),
        Ell((.42, 0, 1.4), (.1, .07, .06), HEAD, T_TIP, 1.0),
        Cone((-.56, 0, .86), (-.7, 0, 1.0), .06, .035, TAIL1, T_BODY, 1.0, T_TIP),
    ]
    m.body(body, .1, 1350, frost(1.4, .5), res=90)
    # cornes : grande courbe vers l'arrière, annelées
    hp = []
    pts = [(.42 - .30 * (1 - math.cos(a)) - .1 * a * a * .4, .075 + .085 * a, 1.36 + .32 * math.sin(a)) for a in np.linspace(0, 2.5, 9)]
    for i in range(8):
        r = .058 * (1 - i / 9.5); hp.append(Cone(pts[i], pts[i + 1], r * 1.06, r * .8, HEAD, T_HORN - 1 + 3 * (i / 8), 0))
    m.hard(hp, .012, 200, 64); m.hard([type(c)(c.a * (1, -1, 1), c.b * (1, -1, 1), c.ra, c.rb, c.bone, c.tone, 0) for c in hp], .012, 200, 64)
    hoof = mirror([Cone((.232, .17, .06), (.24, .17, .038), .056, .068, FLL, T_HOOF), Cone((-.385, .18, .06), (-.38, .18, .038), .056, .068, BLL, T_HOOF)])
    for h in hoof: m.hard([h], .02, 80, 14)
    m.hard([Ell((.79, 0, 1.12), (.022, .05, .028), HEAD, T_DARK)], .02, 44, 12)
    for s in (1, -1): m.eye((.54, s * .125, 1.255), .092, s, (1, s * .95, .06))
    m.meta[:4] = [1550, 840, 1240, 1]           # 1 : pupille horizontale
    return m


# ---------------------------------------------------------------- objets
def lathe(prof, nu, tone, bone=0, y=1.0):
    """solide de révolution d'axe Z ; prof = [(rayon, z)…] du bas vers le haut"""
    prof = np.array(prof, float); n = len(prof)
    v, nr, f, t = [], [], [], []
    tz = np.gradient(prof, axis=0)
    for i, (r, z) in enumerate(prof):
        a = math.atan2(-tz[i][1], tz[i][0])
        for j in range(nu):
            b = 2 * math.pi * j / nu
            v.append((r * math.cos(b), r * math.sin(b) * y, z))
            m = np.array([tz[i][1] * math.cos(b), tz[i][1] * math.sin(b), -tz[i][0]]); nr.append(m / max(np.linalg.norm(m), 1e-6))
            t.append(tone[i] if hasattr(tone, '__len__') else tone)
    for i in range(n - 1):
        for j in range(nu):
            a, b = i * nu + j, i * nu + (j + 1) % nu
            f += [(a, b, a + nu), (b, b + nu, a + nu)]
    return np.array(v), np.array(f), np.array(nr), np.array(t, float)


def egg():
    m = Mesh()
    prof = []
    for a in np.linspace(-math.pi / 2, math.pi / 2, 19):
        z = math.sin(a); r = math.cos(a) * (1 - .16 * z); prof.append((max(r, .002) * .33, .44 + .44 * z))
    v, f, n, t = lathe(prof, 26, T_HORN)
    # taches et spirale dorée
    ang = np.arctan2(v[:, 1], v[:, 0]); z = v[:, 2]
    m.rigid(M_EYE, v, f, n, 0, 0, uv=np.stack([(ang / (2 * math.pi) + .5) * .999, 1 - z / .9], -1))
    m.meta[:4] = [900, 440, 440, 2]
    return m


def props():
    """objets : chacun un maillage, teintes de la table d'objets (0..63)"""
    P = {}
    def one(name, build):
        m = Mesh(); build(m); m.meta[0] = 0; P[name] = m
    def apple(m):
        m.hard([Ell((0, 0, .5), (.42, .42, .38), 0, 5)], .1, 260, 24, tint=lambda v, n, t: 3.4 + 2.2 * fade(v[:, 2], .1, .8))
        m.hard([Cone((0, 0, .82), (.06, 0, 1.02), .04, .03, 0, 17)], .02, 40, 12)
        m.hard([Ell((.17, 0, .98), (.16, .08, .03), 0, 12, R=rot(ry=-20))], .02, 60, 14)
    def cake(m):
        v, f, n, t = lathe([(.001, 0), (.42, 0), (.46, .04), (.46, .3), (.44, .32)], 18, 20); m.rigid(M_HARD, v, f, n, 0, t)
        v, f, n, t = lathe([(.44, .3), (.5, .34), (.5, .42), (.4, .5), (.2, .54), (.001, .55)], 18, 27); m.rigid(M_HARD, v, f, n, 0, t)
        m.hard([Ell((0, 0, .64), (.11, .11, .11), 0, 5)], .05, 90, 14)
    def potion(m):
        v, f, n, t = lathe([(.001, .02), (.3, .02), (.4, .14), (.42, .3), (.34, .48), (.16, .58), (.13, .78), (.17, .8), (.17, .86), (.001, .86)], 18,
                           [44, 44, 44, 45, 46, 38, 38, 38, 38, 38]); m.rigid(M_HARD, v, f, n, 0, t)
        v, f, n, t = lathe([(.1, .84), (.12, 1.0), (.001, 1.02)], 12, 17); m.rigid(M_HARD, v, f, n, 0, t)
    def poop(m):
        m.hard([Ell((0, 0, .14), (.4, .4, .15), 0, 17), Ell((.02, 0, .34), (.29, .29, .13), 0, 17), Ell((0, 0, .5), (.17, .17, .11), 0, 18), Cone((0, 0, .58), (.05, 0, .74), .08, .02, 0, 18)], .06, 300, 26)
    def clover(m):
        L = []
        for a in (0, 120, 240):
            r = math.radians(a + 90)
            for s in (-1, 1):
                q = r + s * .42; L.append(Ell((0, .33 * math.cos(q), .62 + .33 * math.sin(q)), (.07, .21, .21), 0, 12))
        m.hard(L, .05, 420, 34, tint=lambda v, n, t: 11 + 4 * fade(np.hypot(v[:, 1], v[:, 2] - .62), .1, .5))
        m.hard([Cone((0, 0, .55), (0, .1, .02), .035, .05, 0, 11)], .02, 40, 14)
    def wisp(m):      # feu follet : goutte lumineuse
        m.hard([Ell((0, 0, .3), (.27, .27, .27), 0, 52), Cone((0, 0, .4), (0, 0, .92), .2, .015, 0, 52, tone2=56)], .1, 200, 22)
    def menhir(m):
        rng = np.random.default_rng(3)
        m.leafy([Cone((0, 0, .1), (.03, .05, 1.35), .4, .26, 0, 33, flat=1.0), Ell((0, .1, .5), (.38, .42, .5), 0, 34), Ell((.05, -.06, 1.3), (.24, .26, .3), 0, 34)], .15, 200, 30, fur=0,
               tint=lambda v, n, t: 32 + 4 * fade(np.sin(v[:, 0] * 9) * np.sin(v[:, 1] * 8 + 2) * np.sin(v[:, 2] * 7), -.6, .8) - 1.5 * fade(v[:, 2], .5, 0))
        m.leafy([Ell((.03, .02, 1.5), (.23, .25, .15), 0, 12), Ell((.18, .1, 1.33), (.12, .15, .2), 0, 11), Ell((-.12, -.17, 1.36), (.13, .12, .16), 0, 11)], .08, 90, 24)
    def log(m):       # tronc couché en travers du chemin
        m.leafy([Cone((0, -.95, .3), (0, .95, .3), .27, .24, 0, 17), Cone((0, .3, .45), (.12, .5, .72), .08, .05, 0, 17)], .08, 180, 36, fur=0,
               tint=lambda v, n, t: np.where(np.abs(v[:, 1]) > .99, 20, 16 + 2 * fade(np.sin(v[:, 0] * 30 + v[:, 2] * 40), -1, 1)))
        m.leafy([Ell((-.03, -.45, .5), (.17, .4, .09), 0, 12), Ell((.04, .62, .5), (.15, .25, .08), 0, 11)], .05, 80, 24)
    def shroom(m):
        v, f, n, t = lathe([(.14, 0), (.11, .1), (.09, .3), (.1, .42)], 12, 28); m.rigid(M_HARD, v, f, n, 0, t)
        v, f, n, t = lathe([(.1, .4), (.4, .36), (.46, .4), (.42, .56), (.28, .72), (.12, .8), (.001, .82)], 16, [28, 28, 3, 4, 5, 5, 5]); m.rigid(M_HARD, v, f, n, 0, t)
        for a, z, r in ((0, .62, .37), (2.1, .66, .32), (4.2, .6, .39), (1., .76, .16), (3.2, .52, .43), (5.3, .72, .24)):
            m.hard([Ell((r * math.cos(a), r * math.sin(a), z), (.07, .07, .06), 0, 30)], .02, 40, 9)
    def bush(m):
        rng = np.random.default_rng(5)
        L = [Ell((rng.uniform(-.25, .25), rng.uniform(-.5, .5), rng.uniform(.18, .42)), np.full(3, rng.uniform(.2, .3)), 0, 11) for _ in range(9)]
        m.leafy(L, .05, 220, 30, tint=lambda v, n, t: 9 + 5 * fade(v[:, 2] + .15 * np.sin(v[:, 1] * 25) * np.sin(v[:, 0] * 25), .1, .7))
    def tree(m):
        rng = np.random.default_rng(8)
        m.hard([Cone((0, 0, 0), (.05, 0, 1.2), .16, .09, 0, 17), Cone((.03, 0, .9), (.0, .4, 1.5), .07, .04, 0, 17)], .06, 60, 24)
        L = [Ell((rng.uniform(-.4, .4), rng.uniform(-.6, .6), rng.uniform(1.4, 2.2)), np.full(3, rng.uniform(.32, .45)), 0, 11) for _ in range(9)]
        m.leafy(L, .08, 230, 30, tint=lambda v, n, t: 8 + 6 * fade(v[:, 2] + .2 * np.sin(v[:, 1] * 14) * np.sin(v[:, 0] * 14), 1.2, 2.5))
    def chest(m):
        def box(c, h, tone):
            v, f, n = [], [], []
            for ax in range(3):
                for s in (-1, 1):
                    a, b = [i for i in range(3) if i != ax]; k = len(v)
                    for p, q in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                        x = [0, 0, 0]; x[ax] = s; x[a] = p; x[b] = q
                        v.append(np.array(c) + np.array(x) * h); nn = [0, 0, 0]; nn[ax] = s; n.append(nn)
                    f += [(k, k + 1, k + 2), (k, k + 2, k + 3)]
            m.rigid(M_HARD, np.array(v), np.array(f), np.array(n, float), 0, tone)
        box((0, 0, .22), (.3, .45, .22), 17)
        for y in (-.36, .36): box((0, y, .23), (.32, .05, .24), 24)
        m.hard([Cone((0, -.43, .44), (0, .43, .44), .3, .3, 0, 18)], .02, 200, 22)
        for y in (-.36, .36): m.hard([Cone((0, y - .03, .44), (0, y + .03, .44), .32, .32, 0, 24)], .02, 120, 18)
        box((.31, 0, .42), (.05, .08, .1), 25)
    def heart(m):
        m.hard([Cone((0, .16, .62), (0, 0, .2), .2, .06, 0, 4, flat=1), Cone((0, -.16, .62), (0, 0, .2), .2, .06, 0, 4)], .05, 180, 24)
    for n, b in list(locals().items()):
        if callable(b) and n not in ('one',): one(n, b)
    return P


def icons():
    """objets qui n'existent qu'en icône (icons.py) : actions, jauges, trésors"""
    P = {}
    C, E = Cone, Ell
    def one(name, parts, cut=None, tint=None):
        m = Mesh()
        for prims, k, res in parts: m.hard(prims, k, 6000, res, tint=tint)
        P['i_' + name] = m
    arc = lambda c, R, a0, a1, r, t, n=14, ax=(1, 2), r1=None: [C(*[tuple(np.array(c) + R * (math.cos(a) * np.eye(3)[ax[0]] + math.sin(a) * np.eye(3)[ax[1]])) for a in np.linspace(math.radians(a0), math.radians(a1), n + 1)[i:i + 2]],
                                                             r + ((r1 if r1 is not None else r) - r) * i / n, r + ((r1 if r1 is not None else r) - r) * (i + 1) / n, 0, t) for i in range(n)]
    B = lambda c, r, t, **k: E(c, r, 0, t, **k)
    one('ball', [([B((0, 0, .5), (.45, .45, .45), 4)], .05, 60)], tint=lambda v, n, t: np.where(np.abs(np.sin(np.arctan2(v[:, 1], v[:, 2] - .5) * 2 + v[:, 0] * 2)) > .7, 29, np.where(v[:, 1] > 0, 4, 42)))
    one('drop', [([B((0, 0, .34), (.3, .33, .33), 43), C((0, 0, .45), (0, 0, 1.02), .27, .02, 0, 43, tone2=52)], .12, 60)])
    def moon(m):
        L = [B((0, 0, .5), (.24, .45, .45), 27)]
        v, f, n = polygonise(L, .02, 9000, 90, cut=lambda q: -(np.linalg.norm(q - np.array([0, .24, .6]), axis=-1) - .38))
        c = np.linalg.norm(v - np.array([0, .24, .6]), axis=-1) < .385
        n[c] = -(v[c] - np.array([0, .24, .6])) / .38
        m.rigid(M_HARD, v, f, n, 0, 27)
    m = Mesh(); moon(m); P['i_moon'] = m
    one('sun', [([B((0, 0, .5), (.27, .27, .27), 26)], .05, 40)] + [([C((0, .37 * math.cos(a), .5 + .37 * math.sin(a)), (0, .5 * math.cos(a), .5 + .5 * math.sin(a)), .06, .035, 0, 59)], .02, 24) for a in np.linspace(0, 2 * math.pi, 8, endpoint=False)])
    one('bolt', [([C((0, -.12, 1), (0, .16, .52), .06, .11, 0, 26), C((0, .16, .52), (0, -.16, .5), .1, .1, 0, 26), C((0, -.16, .5), (0, .1, .02), .11, .02, 0, 26)], .06, 60)])
    one('scroll', [([C((0, -.36, .84), (0, .36, .84), .1, .1, 0, 26)], .02, 50), ([C((0, -.3, .16), (0, .42, .16), .1, .1, 0, 26)], .02, 50), ([E((0, .03, .5), (.045, .33, .34), 0, 28)], .02, 50)] +
        [([C((.07, -.16, z), (.07, .22, z), .022, .022, 0, 17)], .01, 40) for z in (.64, .52, .4)])
    one('hanger', [(arc((0, 0, .84), .1, -60, 200, .03, 38), .02, 40), ([C((0, 0, .74), (0, -.45, .42), .05, .045, 0, 17), C((0, 0, .74), (0, .45, .42), .05, .045, 0, 17), C((0, -.45, .42), (0, .45, .42), .04, .04, 0, 17)], .03, 70)])
    one('trophy', [([B((0, 0, .68), (.27, .27, .28), 25)], .03, 50), ([C((0, 0, .45), (0, 0, .2), .07, .05, 0, 25), C((0, 0, .1), (0, 0, .16), .22, .15, 0, 24)], .05, 50), (arc((0, .27, .7), .14, -110, 110, .04, 25), .02, 40), (arc((0, -.27, .7), .14, 70, 290, .04, 25), .02, 40)])
    # douze trésors
    one('t_plume', [(arc((0, -.7, .1), .95, 5, 62, .02, 28, r1=.03), .02, 70), ([E((.0, .13, .56), (.035, .17, .4), 0, 41, R=rot(rx=28))], .03, 70)], tint=lambda v, n, t: np.where(np.sin(v[:, 2] * 60 + v[:, 1] * 50) > .75, 1, t))
    one('t_piece', [([C((-.05, 0, .5), (.05, 0, .5), .42, .42, 0, 25)], .02, 70), (arc((.42, 0, .5), .26, 0, 360, .04, 24, n=18), .02, 60)] + [([C((.43, .2 * math.cos(a), .5 + .2 * math.sin(a)), (.43, 0, .5), .05, .03, 0, 26)], .02, 26) for a in (1.57, 3.67, 5.76)])
    one('t_fer', [(arc((0, 0, .52), .32, -58, 238, .1, 36, n=20), .03, 70)] + [([B((.09, .32 * math.cos(a), .52 + .32 * math.sin(a)), (.03, .03, .03), 1)], .01, 14) for a in (-.4, .3, 1.0, 2.1, 2.8, 3.5)])
    one('t_coquille', [([C((0, 0, .08), (0, .42 * math.sin(a), .12 + .75 * math.cos(a)), .06, .12, 0, 60 if i % 2 else 62) for i, a in enumerate(np.linspace(-1.05, 1.05, 9))], .05, 90)])
    one('t_cle', [(arc((0, 0, .78), .16, 0, 360, .05, 25, n=16), .02, 50), ([C((0, 0, .62), (0, 0, .06), .05, .05, 0, 25)], .02, 50), ([C((0, 0, .1), (0, .2, .1), .045, .045, 0, 25), C((0, 0, .24), (0, .15, .24), .045, .045, 0, 25)], .02, 40)])
    one('t_cristal', [([E((0, 0, .5), (.17, .17, .5), 0, 52)], .02, 12), ([E((0, .24, .32), (.1, .1, .32), 0, 45, R=rot(rx=-22))], .02, 10), ([E((0, -.23, .3), (.11, .11, .3), 0, 43, R=rot(rx=20))], .02, 10)])
    one('t_gland', [([B((0, 0, .36), (.24, .24, .33), 25), C((0, 0, .1), (0, 0, .0), .05, .02, 0, 25)], .06, 60), ([B((0, 0, .66), (.31, .31, .17), 17), C((0, 0, .8), (0, .06, 1), .04, .035, 0, 17)], .05, 60)])
    one('t_rune', [([B((0, 0, .5), (.17, .36, .48), 34)], .02, 60)] + [([C((.17, y0, z0), (.17, y1, z1), .035, .035, 0, 52)], .01, 40) for y0, z0, y1, z1 in ((0, .22, 0, .78), (0, .74, .17, .6), (0, .56, .17, .42), (0, .4, -.15, .54))])
    one('t_cloche', [([C((0, 0, .82), (0, 0, .3), .12, .33, 0, 25), C((0, 0, .26), (0, 0, .24), .4, .4, 0, 24)], .03, 70), (arc((0, 0, .94), .09, 0, 360, .035, 25, n=10), .02, 30), ([B((0, 0, .02 + .06), (.1, .1, .1), 24)], .02, 30)])
    one('t_flute', [([C((0, -.38, .18), (0, .36, .86), .075, .06, 0, 17)], .02, 80)] + [([B((.07, -.2 + .13 * i, .345 + .12 * i), (.03, .035, .035), 1)], .01, 16) for i in range(4)] + [([C((0, -.33, .226), (0, -.29, .262), .09, .09, 0, 25)], .01, 26), ([C((0, .28, .79), (0, .31, .815), .08, .08, 0, 25)], .01, 26)])
    one('t_harpe', [([C((0, -.34, .1), (0, -.3, .92), .06, .05, 0, 25), C((0, -.34, .1), (0, .34, .62), .1, .06, 0, 24)] + arc((0, .02, .84), .33, 165, -5, .05, 25, n=12) + [C((0, .34, .62), (0, .35, .82), .05, .05, 0, 25)], .03, 90)] + [([C((0, y, .22 + (y + .3) * .7), (0, y, .92 + .1 * math.cos((y) * 4)), .013, .013, 0, 28)], .005, 70) for y in (-.18, -.07, .04, .15, .25)])
    one('t_couronne', [(arc((0, 0, .3), .4, 0, 360, .07, 25, n=24, ax=(0, 1)), .02, 80)] + [([C((.4 * math.cos(a), .4 * math.sin(a), .32), (.44 * math.cos(a), .44 * math.sin(a), .74), .075, .02, 0, 25), B((.445 * math.cos(a), .445 * math.sin(a), .8), (.06, .06, .06), 52)], .015, 44) for a in np.linspace(0, 2 * math.pi, 7, endpoint=False)])
    return P


def accessories():
    """portés : dessinés autour de l'origine, posés à l'exécution sur l'os du cou ou de la tête"""
    P = {}
    def torus(R, r, tone, nu=26, nv=9, y=1.0, twist=0):
        v, n, f, t = [], [], [], []
        for i in range(nu):
            a = 2 * math.pi * i / nu
            for j in range(nv):
                b = 2 * math.pi * j / nv
                rr = r * (1 + twist * math.sin(3 * b + a * 9))
                e = np.array([math.cos(a), math.sin(a) * y, 0]); w = e * math.cos(b) + np.array([0, 0, math.sin(b)])
                v.append(e * R + w * rr); n.append(w / np.linalg.norm(w)); t.append(tone + (3 * math.sin(3 * b + a * 9) if twist else 0))
                c, d = ((i + 1) % nu) * nv, (j + 1) % nv
                f += [(i * nv + j, c + j, i * nv + d), (c + j, c + d, i * nv + d)]
        return np.array(v), np.array(f), np.array(n), np.array(t)
    m = Mesh(); v, f, n, t = torus(1, .2, 4); t = 3 + 26 * ((np.arctan2(v[:, 1], v[:, 0]) * 3 % 1.0) > .5); m.rigid(M_HARD, v, f, n, 0, t)
    m.hard([Cone((.95, .35, -.05), (1.15, .5, -.95), .17, .2, 0, 4, flat=.9)], .02, 120, 20, tint=lambda v, n, t: np.where(v[:, 2] < -.8, 29, 4)); P['scarf'] = m
    m = Mesh(); v, f, n, t = torus(1, .11, 24, twist=.25, nu=34); m.rigid(M_HARD, v, f, n, 0, t)
    for s in (-1, 1): m.hard([Ell((1.02, s * .2, 0), (.19, .19, .19), 0, 25)], .02, 90, 13)
    P['torc'] = m
    m = Mesh(); v, f, n, t = torus(1, .1, 12); m.rigid(M_HARD, v, f, n, 0, t)
    cols = [4, 30, 26, 49, 4, 30, 26, 49]
    for i in range(8):
        a = 2 * math.pi * i / 8; c = np.array([math.cos(a), math.sin(a), .06])
        L = [Ell(c + .17 * (math.cos(q) * np.array([-math.sin(a), math.cos(a), 0]) + math.sin(q) * np.array([0, 0, 1])) + .06 * np.array([math.cos(a), math.sin(a), 0]), (.12, .12, .12), 0, cols[i]) for q in np.linspace(0, 2 * math.pi, 5, endpoint=False)]
        m.hard(L, .03, 110, 16)
        m.hard([Ell(c * (1.16, 1.16, 1), (.08, .08, .08), 0, 26 if cols[i] != 26 else 5)], .02, 30, 8)
    P['crown'] = m
    return P


if __name__ == '__main__':
    out = sys.argv[1]; only = sys.argv[2:]
    os.makedirs(out, exist_ok=True)
    for n, b in dict(baby=baby, teen=teen, hare=hare, horse=horse, goat=goat, egg=egg).items():
        if not only or n in only: b().write(f'{out}/{n}.msh')
    if 'icons' in only:
        for n, m in icons().items(): m.write(f'{out}/{n}.msh')
    if not only or 'props' in only:
        for n, m in {**props(), **accessories()}.items(): m.write(f'{out}/{n}.msh')

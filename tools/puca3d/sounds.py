"""
sounds.py — effets sonores du Púca, entièrement synthétisés ici (aucun
échantillon extérieur) : harpe, verre, bois, souffle, eau, dans une même
gamme (ré pentatonique) et une même petite salle.
    python3 sounds.py <dossier>        (numpy, scipy) → un .wav par son
pack.py les range dans assets/puca.pak en ADPCM IMA 4 bits, 24 kHz mono.
Le haut-parleur de la montre ne rend rien sous ~300 Hz : tout vit au-dessus.
"""
import sys, os, wave
import numpy as np
from scipy.signal import butter, sosfilt, fftconvolve

SR = 24000
rng = np.random.default_rng(7)
N = {n: i for i, n in enumerate(('C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'))}
hz = lambda n: 440 * 2 ** ((N[n[:-1]] + 12 * (int(n[-1]) - 4) - 9) / 12)
T = lambda d: np.arange(int(SR * d)) / SR
def band(x, lo=None, hi=None, o=2):
    if lo: x = sosfilt(butter(o, lo, 'high', fs=SR, output='sos'), x)
    if hi: x = sosfilt(butter(o, min(hi, SR * .48), 'low', fs=SR, output='sos'), x)
    return x
noise = lambda d: rng.standard_normal(int(SR * d))
def fade(x, a=.002, r=.01):
    n, m = max(1, int(a * SR)), max(1, int(r * SR)); x = x.copy()
    x[:n] *= np.linspace(0, 1, n); x[-m:] *= np.linspace(1, 0, m) ** 2; return x

# ------------------------------------------------------------------ instruments
def harp(note, d=.9, bright=1.0):
    """corde pincée : partiels légèrement étirés, les aigus s'éteignent d'abord"""
    f, t = hz(note), T(d); y = np.zeros(len(t))
    for k in range(1, 14):
        fk = f * k * np.sqrt(1 + 2e-4 * k * k)
        if fk > 10500: break
        a = abs(np.sin(np.pi * k * .23)) / k ** (1.25 / bright)
        y += a * np.exp(-t * (3.2 + 1.7 * k)) * np.sin(2 * np.pi * fk * t * (1 + 0 * t) + k)
    p = band(noise(.02), 1500, 7000); y[:len(p)] += .22 * bright * p * np.exp(-T(.02) * 250)
    return fade(y, .0012, .06)
def glass(note, d=.8, soft=1.0):
    """verre et célesta : trois modes inharmoniques, voile de battement"""
    f, t = hz(note), T(d); y = np.zeros(len(t))
    for r, a, k in ((1, 1, 5), (1.0035, .5, 5), (2.756, .32, 11), (5.404, .12, 22)):
        if f * r < 10500: y += a / soft ** (r - 1) * np.exp(-t * k) * np.sin(2 * np.pi * f * r * t)
    return fade(y, .002, .06)
def wood(note, d=.22):
    f, t = hz(note), T(d)
    y = np.exp(-t * 26) * np.sin(2 * np.pi * f * t) + .35 * np.exp(-t * 70) * np.sin(2 * np.pi * 3.93 * f * t)
    p = band(noise(.008), 800, 5000); y[:len(p)] += .15 * p * np.exp(-T(.008) * 500)
    return fade(y, .001, .03)
def air(f0, f1, d, q=.5, up=.5):
    """souffle : bruit dans une bande qui glisse de f0 à f1"""
    n = int(SR * d); x = noise(d); u = np.linspace(0, 1, n); fc = f0 * (f1 / f0) ** u
    for _ in range(2):                                     # deux filtres à état variable à la suite
        y = np.zeros(n); lo = bp = 0.0
        for i in range(n):
            g = 2 * np.sin(np.pi * min(fc[i], 3800) / SR)
            lo += g * bp; hp = x[i] - lo - q * bp; bp += g * hp; y[i] = bp
        x = y * q
    y = x * 1.6
    env = np.where(u < up, np.sin(np.pi / 2 * u / up), np.cos(np.pi / 2 * (u - up) / (1 - up))) ** 2
    return y * env
def pad(notes, d, a=.3):
    t = T(d); y = np.zeros(len(t))
    for n in notes:
        for det in (-.004, .0, .005):
            f = hz(n) * (1 + det)
            for k in range(1, 7): y += np.sin(2 * np.pi * f * k * t + 9 * det * k * 100) / k ** 2
    u = t / d; env = np.minimum(1, u / a) ** 1.5 * np.minimum(1, (1 - u) / .55) ** 1.5
    return band(y, 280, 4200) * env / len(notes)
def drop(f, d=.09, k=.9):
    """bulle : sinus qui remonte vite"""
    t = T(d); return fade(np.sin(2 * np.pi * f * (t + k * t * t / d / 2)) * np.exp(-t * 32), .003, .02)
def glide(f0, f1, d, dec=9):
    t = T(d); f = f1 + (f0 - f1) * np.exp(-t * 14); ph = 2 * np.pi * np.cumsum(f) / SR
    return fade((np.sin(ph) + .3 * np.sin(2 * ph) + .1 * np.sin(3 * ph)) * np.exp(-t * dec), .003, .04)

# ------------------------------------------------------------------ mixage
def mix(*ev):
    n = max(int(SR * t) + len(x) for t, x, g in ev); y = np.zeros(n)
    for t, x, g in ev: i = int(SR * t); y[i:i + len(x)] += g * x
    return y
def room(x, d=.5, wet=.16):
    """petite salle claire : bruit décroissant, premières réflexions"""
    n = int(SR * d); t = np.arange(n) / SR
    ir = np.random.default_rng(3).standard_normal(n) * np.exp(-t * 6.9 / d) * np.minimum(1, t / .012)
    ir = band(ir, 450, 6000)
    for ms, g in ((11, .5), (19, -.4), (31, .3)): ir[int(SR * ms / 1000)] += g * 3
    ir /= np.sqrt((ir ** 2).sum())
    y = wet * 2.2 * np.append(fftconvolve(x, ir), 0); y[:len(x)] += x
    return y
def arp(ins, notes, step, g=1.0, **k): return [(i * step, ins(n, **k), g * (.8 + .2 * i / max(1, len(notes) - 1))) for i, n in enumerate(notes)]
def at(t0, ev): return [(t + t0, x, g) for t, x, g in ev]

def crunch(t0, g):
    return [(t0 + rng.uniform(0, .045), fade(band(noise(.012), 1400 + 900 * rng.random(), 6500), .0005, .008), g * rng.uniform(.3, 1)) for _ in range(7)]
def twinkle(t0, d, n, g):
    return [(t0 + d * i / n + rng.uniform(0, .02), glass(rng.choice(['A6', 'B6', 'D7', 'E7', 'F#7']), .35), g * rng.uniform(.4, 1)) for i in range(n)]

# nom : (son, salle s, part de salle, niveau dB)
S = {
    'tap':     lambda: (mix((0, wood('A5', .12), .8), (0, glass('A6', .25), .25)), .2, .08, -5),
    'hatch':   lambda: (mix(*crunch(0, .5), *crunch(.13, .7), *crunch(.24, 1), *at(.36, arp(harp, ['D5', 'F#5', 'A5', 'D6', 'F#6'], .065)), (.62, glass('A6', .9), .5), *twinkle(.7, .4, 5, .16), (.34, pad(['D5', 'A5'], 1.0), .35)), .6, .2, 0),
    'eat':     lambda: (mix(*crunch(0, 1), *crunch(.17, .8), *crunch(.33, .65), (.5, wood('D5'), .5), (.57, wood('A5'), .45)), .25, .06, -2),
    'treat':   lambda: (mix(*arp(glass, ['F#6', 'A6', 'D7'], .075), (.0, harp('D5', .8), .5)), .5, .18, -1),
    'happy':   lambda: (mix(*arp(harp, ['D5', 'A5', 'B5', 'F#6'], .07), (.21, glass('F#6', .6), .3)), .45, .16, -1),
    'refuse':  lambda: (mix((0, wood('F#5', .2), 1), (.13, wood('D5', .25), 1), (.13, wood('A4', .25), .6)), .25, .1, -3),
    'clean':   lambda: (mix(*[(.045 * i + rng.uniform(0, .02), drop(rng.uniform(600, 1100) * (1 + .06 * i), .08), rng.uniform(.4, .9)) for i in range(13)], (0, air(900, 3400, .75, .8), .10), (.62, glass('D7', .6), .4), (.7, glass('A7', .5), .25)), .45, .17, -2),
    'heal':    lambda: (mix((0, pad(['D5', 'F#5', 'A5'], 1.2, .25), .8), *at(.1, arp(glass, ['A5', 'D6', 'E6', 'F#6', 'A6', 'D7'], .06, .5))), .6, .2, -1),
    'evolve':  lambda: (mix((0, air(500, 3600, .95, .5, .9), .16), (0, pad(['D5', 'A5', 'E6'], 2.0, .45), .8), *at(.15, arp(harp, ['D5', 'E5', 'F#5', 'A5', 'B5', 'D6', 'E6', 'F#6', 'A6', 'B6'], .075, .8)), (.95, harp('D5', 1.2), .9), (.95, harp('A5', 1.2), .8), (.95, glass('D6', 1.2), .7), (.97, glass('F#6', 1.1), .5), *twinkle(1.05, .6, 7, .16)), .8, .22, 0),
    'win':     lambda: (mix(*arp(harp, ['A5', 'B5', 'D6', 'F#6'], .08), (.36, harp('D5', 1.0), .8), (.36, harp('A6', .9), .8), (.36, glass('D7', .8), .4), *twinkle(.45, .35, 5, .13)), .55, .18, 0),
    'lose':    lambda: (mix((0, harp('B5', .8, .8), .9), (.16, harp('A5', .8, .8), .85), (.34, harp('F#5', 1.0, .7), .85), (.34, harp('B4', 1.0, .7), .6)), .6, .2, -2),
    'right':   lambda: (mix((0, glass('A6', .4), .8), (.08, glass('D7', .7), 1)), .4, .15, -2),
    'wrong':   lambda: (mix((0, wood('D5', .2), 1), (.1, wood('C#5', .25), 1)), .2, .1, -3),
    'clover':  lambda: (mix((0, glass('D6', .6), .7), (.05, glass('B6', .6), .8), (.11, glass('F#7', .7), .6), (0, harp('D6', .6, 1.2), .4)), .45, .18, -1),
    'light':   lambda: (mix((0, wood('A6', .06), .4), (.03, glass('A5', .6), .7), (.13, glass('D5', .9), .8)), .5, .2, -4),
    'level':   lambda: (mix(*arp(harp, ['D5', 'F#5', 'A5', 'B5', 'D6'], .06), (.33, harp('D5', 1.2), .8), (.33, harp('F#6', 1.1), .8), (.33, glass('A6', 1.0), .6), (.25, pad(['D5', 'F#5', 'A5'], 1.3, .2), .55), *twinkle(.42, .5, 6, .14)), .65, .2, 0),
    'treasure': lambda: (mix((0, wood('D5', .15), .7), (.05, air(700, 3300, .4, .6, .8), .12), *at(.28, arp(glass, ['E6', 'A6', 'B6', 'E7'], .07, .8)), (.42, pad(['E5', 'A5', 'B5'], 1.3, .15), .6), (.49, harp('E5', 1.1), .8), *twinkle(.6, .6, 9, .16)), .7, .22, 0),
    'purr':    lambda: ((lambda t: fade(band(noise(.55), 330, 900) * (.5 + .5 * np.sin(2 * np.pi * 23 * t)) ** 2 * np.sin(np.pi * t / .55) ** .6, .02, .05))(T(.55)), .1, .03, -7),
    'step':    lambda: (air(900, 2400, .13, .7, .35), .12, .05, -9),
    'jump':    lambda: (mix((0, air(700, 3000, .24, .6, .3), .35), (0, glide(420, 760, .2, 14), .55), (.03, harp('A5', .3), .3)), .2, .08, -5),
    'bounce':  lambda: (mix((0, glide(330, 1050, .4, 7), .8), (0, wood('D5'), .7), (.07, glass('D6', .5), .35), (.12, glass('A6', .5), .35)), .35, .14, -2),
    'crash':   lambda: (mix((0, glide(700, 300, .3, 11), 1), (0, band(noise(.16), 350, 2600) * np.exp(-T(.16) * 26), .55), *crunch(.05, .3), *crunch(.12, .22), (.16, harp('F#5', .7, .7), .5), (.27, harp('D5', .7, .7), .5), (.4, harp('B4', 1.0, .7), .55)), .5, .17, 0),
    'ghost':   lambda: (mix((0, air(500, 3700, .45, .4, .95), .22), (.05, pad(['D5', 'A5', 'E6', 'F#6'], 1.6, .2), .9), *at(.3, arp(glass, ['D6', 'E6', 'A6', 'B6', 'E7'], .05, .55)), *twinkle(.6, .6, 7, .13)), .7, .24, -1),
    'through': lambda: (mix((0, air(3200, 1100, .2, .5, .15), .3), (0, glass('E7', .4), .4), (.03, glass('B6', .4), .3)), .35, .2, -5),
    'wisp':    lambda: (mix((0, glass('D6', .45, 1.3), .9), (0, drop(hz('D6') * .75, .05, .7), .35)), .3, .17, -5),
}

def master(y, db):
    """même niveau perçu pour tous : la tranche de 60 ms la plus forte"""
    y = band(y, 260, None)
    w = band(y, 500, 6000); e = np.sqrt(np.convolve(w ** 2, np.ones(1440) / 1440, 'same').max())
    y = y * (.23 * 10 ** (db / 20) / e)
    y = np.where(abs(y) > .6, np.sign(y) * (.6 + .34 * np.tanh((abs(y) - .6) / .34)), y)
    a = np.abs(y) > .005; end = min(len(y), len(y) - int(np.argmax(a[::-1])) + 1)      # coupe la fin inaudible
    y = y[:end]; m = min(len(y) // 3, 1200); y[-m:] *= np.linspace(1, 0, m)
    return np.concatenate([y, [0]])

if __name__ == '__main__':
    d = sys.argv[1]; os.makedirs(d, exist_ok=True); tot = 0
    for n, f in S.items():
        rng = np.random.default_rng(sum(n.encode()))
        x, r, wet, db = f(); y = master(room(x, r, wet), db); tot += len(y)
        with wave.open(f'{d}/{n}.wav', 'wb') as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(SR); w.writeframes((y * 32767).astype('<i2').tobytes())
        print(f'{n:9s}{len(y) / SR:6.2f} s  crête {abs(y).max():.2f}')
    print(f'{tot / SR:.1f} s, {tot // 2048} Ko en ADPCM')

#!/usr/bin/env python3
"""Gera os wallpapers de exemplo em wallpapers/ (PPM binario P6).

Arte gerada por codigo para este projeto (sem imagem de terceiros):
- lagoa.ppm    640x960 (tamanho nativo): ceu, sol, serras e lago.
- floresta.ppm 480x720 (menor de proposito, prova o cover-crop +
  reamostragem bilinear do n81-ui-v2): mata escura, bokeh e vagalumes.

Uso: python3 tools/make_wallpapers.py [pasta-de-saida]
Sem dependencias alem da biblioteca padrao.
"""
import math
import os
import random
import sys


def clamp(v):
    return max(0, min(255, int(v)))


def mix(a, b, t):
    return tuple(clamp(a[i] + (b[i] - a[i]) * t) for i in range(3))


class Img:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.px = bytearray(w * h * 3)

    def set(self, x, y, c):
        if 0 <= x < self.w and 0 <= y < self.h:
            i = (y * self.w + x) * 3
            self.px[i:i + 3] = bytes(c)

    def blend(self, x, y, c, a):
        if 0 <= x < self.w and 0 <= y < self.h:
            i = (y * self.w + x) * 3
            for k in range(3):
                self.px[i + k] = clamp(self.px[i + k] * (1 - a) + c[k] * a)

    def vgrad(self, y0, y1, c0, c1, c2=None):
        for y in range(y0, y1):
            t = (y - y0) / max(1, y1 - y0 - 1)
            c = mix(c0, c1, t * 2) if (c2 and t < 0.5) else \
                mix(c1, c2, (t - 0.5) * 2) if c2 else mix(c0, c1, t)
            row = bytes(c) * self.w
            i = y * self.w * 3
            self.px[i:i + self.w * 3] = row

    def glow(self, cx, cy, r, c, strength):
        for y in range(max(0, cy - r), min(self.h, cy + r)):
            for x in range(max(0, cx - r), min(self.w, cx + r)):
                d = math.hypot(x - cx, y - cy) / r
                if d < 1:
                    self.blend(x, y, c, strength * (1 - d) ** 2)

    def circle(self, cx, cy, r, c, a=1.0):
        for y in range(max(0, cy - r), min(self.h, cy + r + 1)):
            for x in range(max(0, cx - r), min(self.w, cx + r + 1)):
                if math.hypot(x - cx, y - cy) <= r:
                    self.blend(x, y, c, a)

    def save(self, path):
        with open(path, "wb") as f:
            f.write(b"P6\n# gerado por tools/make_wallpapers.py\n%d %d\n255\n"
                    % (self.w, self.h))
            f.write(self.px)
        print(path, self.w, "x", self.h, os.path.getsize(path), "bytes")


def lagoa():
    w, h = 640, 960
    im = Img(w, h)
    horizon = 560
    im.vgrad(0, horizon, (16, 42, 92), (38, 110, 150), (244, 164, 96))
    im.glow(430, 430, 300, (255, 190, 110), 0.85)
    im.circle(430, 430, 62, (255, 226, 170))
    # serras em camadas (silhuetas por seno)
    for base, amp, freq, phase, col in [
            (470, 46, 0.011, 0.0, (44, 74, 116)),
            (520, 38, 0.017, 2.1, (28, 58, 92)),
            (horizon, 26, 0.023, 4.0, (18, 44, 74))]:
        for x in range(w):
            top = int(base - abs(math.sin(x * freq + phase)) * amp
                      - abs(math.sin(x * freq * 2.7 + phase)) * amp * 0.35)
            for y in range(top, horizon):
                im.set(x, y, col)
    # lago: gradiente + reflexo do sol + cintilacao deterministica
    im.vgrad(horizon, h, (232, 150, 92), (30, 90, 128), (10, 34, 66))
    rng = random.Random(42)
    for _ in range(900):
        y = rng.randint(horizon + 6, h - 4)
        spread = 30 + (y - horizon) * 0.55
        x = int(rng.gauss(430, spread / 2))
        ln = rng.randint(6, 42)
        a = rng.uniform(0.12, 0.5) * (1 - (y - horizon) / (h - horizon) * 0.6)
        for dx in range(ln):
            im.blend(x + dx, y, (255, 214, 150), a)
    for _ in range(260):  # brilho geral da agua
        x, y = rng.randrange(w), rng.randint(horizon + 4, h - 2)
        im.blend(x, y, (190, 225, 240), rng.uniform(0.05, 0.22))
    return im


def floresta():
    w, h = 480, 720
    im = Img(w, h)
    im.vgrad(0, h, (6, 34, 30), (12, 74, 58), (4, 22, 26))
    rng = random.Random(7)
    # luz filtrada + bokeh
    im.glow(150, 120, 260, (150, 230, 170), 0.5)
    for _ in range(46):
        x, y = rng.randrange(w), rng.randrange(h)
        r = rng.randint(10, 54)
        im.glow(x, y, r, rng.choice([(120, 220, 160), (240, 220, 140),
                                     (90, 190, 190)]), rng.uniform(0.10, 0.30))
    # troncos e copas em silhueta
    for tx, tw, top in [(40, 26, 90), (128, 18, 150), (330, 30, 60),
                        (430, 20, 130), (232, 14, 210)]:
        for y in range(top, h):
            for x in range(tx, tx + tw):
                im.blend(x, y, (4, 18, 16), 0.92)
        for _ in range(26):
            im.circle(tx + tw // 2 + rng.randint(-70, 70),
                      top + rng.randint(-30, 90), rng.randint(22, 52),
                      (6, 40, 34), 0.55)
    # chao com neblina
    for y in range(h - 150, h):
        a = (y - (h - 150)) / 150 * 0.55
        for x in range(w):
            im.blend(x, y, (170, 220, 200), a * 0.35)
    # vagalumes
    for _ in range(90):
        x, y = rng.randrange(w), rng.randint(180, h - 30)
        im.glow(x, y, rng.randint(5, 11), (255, 240, 150), 0.9)
        im.set(x, y, (255, 252, 210))
    return im


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "..", "wallpapers")
    os.makedirs(out, exist_ok=True)
    lagoa().save(os.path.join(out, "lagoa.ppm"))
    floresta().save(os.path.join(out, "floresta.ppm"))


if __name__ == "__main__":
    main()

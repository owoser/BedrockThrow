# SPDX-License-Identifier: GPL-3.0-only
"""Original pixel-art blast layers. Writes only blast particles and textures."""
from pathlib import Path
from math import atan2, cos, hypot, pi, sin, tau
import json
from PIL import Image

ROOT = Path(__file__).resolve().parents[1] / "resource_pack"
SIZE = 32
TRANSPARENT = (0, 0, 0, 0)
FADE = "math.min(1, (1 - variable.particle_age / variable.particle_lifetime) * {})"


def blank():
    return Image.new("RGBA", (SIZE, SIZE), TRANSPARENT)


def put(im, x, y, color):
    if 0 <= x < SIZE and 0 <= y < SIZE:
        im.putpixel((x, y), color)


def hash01(x, y, seed=0):
    n = (x * 374761393 + y * 668265263 + seed * 1442695041) & 0xFFFFFFFF
    n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
    n ^= n >> 16
    return (n & 0xFFFF) / 65535.0


def core_frames():
    frames = []
    for f in range(4):
        im = blank()
        for y in range(SIZE):
            for x in range(SIZE):
                dx, dy = x + .5 - 16.0, y + .5 - 16.0
                r = hypot(dx, dy)
                ang = atan2(dy, dx)
                if f == 0:
                    v = max(0.0, 1.0 - r / 5.2)
                    v = max(
                        v,
                        max(0.0, 1.0 - abs(dx) / 1.5) * max(0.0, 1.0 - abs(dy) / 7.5),
                        max(0.0, 1.0 - abs(dy) / 1.5) * max(0.0, 1.0 - abs(dx) / 7.5),
                    )
                elif f == 1:
                    disk = max(0.0, 1.0 - r / (9.8 + .7 * cos(8 * ang)))
                    rays = 0.0
                    for k in range(8):
                        a = k * pi / 4.0 + (.18 if k % 2 else 0.0)
                        along = dx * cos(a) + dy * sin(a)
                        perp = abs(-dx * sin(a) + dy * cos(a))
                        if along > 1.0:
                            rays = max(rays, max(0.0, 1.0 - perp / (2.4 - .08 * along)) *
                                       max(0.0, 1.0 - along / 15.2))
                    v = max(disk * 1.12, rays * 1.05)
                elif f == 2:
                    ring_r = 10.3 + 1.5 * sin(3 * ang + .8) + .7 * cos(5 * ang - .4)
                    ring = max(0.0, 1.0 - abs(r - ring_r) / 2.6)
                    rays = 0.0
                    for k, angle in enumerate((.25, 1.35, 2.75, 4.1, 5.35)):
                        reach = 11.0 + 2.2 * sin(k * 1.7 + f)
                        along = dx * cos(angle) + dy * sin(angle)
                        perp = abs(-dx * sin(angle) + dy * cos(angle))
                        if 3.0 < along < reach:
                            rays = max(rays, max(0.0, 1.0 - perp / (1.6 - (along - 3.0) / 8.0)) *
                                       max(0.0, (reach - along) / 4.0))
                    v = max(ring * .72, rays * .88, max(0.0, 1.0 - r / 4.2) * .48)
                else:
                    v = 0.0
                    for k in range(8):
                        a = k * pi / 4.0 + .24
                        rad = 11.0 + 1.8 * sin(k * 2.3)
                        d = abs(x + .5 - (16.0 + cos(a) * rad)) + abs(y + .5 - (16.0 + sin(a) * rad))
                        if d < 1.55:
                            v = max(v, 1.0 - d / 2.0)
                    if abs(r - 13.0) < 1.0 and hash01(x, y, 903) > .46:
                        v = max(v, .34 * (.5 + .5 * hash01(x, y, 19)))
                if v > .045:
                    if v >= .82:
                        color = (255, 254, 238, 255)
                    elif v >= .62:
                        color = (255, 245, 188, 255)
                    elif v >= .42:
                        color = (255, 216, 92, 248)
                    elif v >= .22:
                        color = (255, 170, 42, 226)
                    else:
                        color = (224, 102, 24, 168 if f < 3 else 112)
                    if f == 3:
                        color = (*color[:3], max(36, int(color[3] * .72)))
                    put(im, x, y, color)
        frames.append(im)
    return frames




def fireball_frames():
    frames = []
    for f in range(6):
        im = blank()
        t = f / 6.0
        phase = t * tau
        for y in range(SIZE):
            for x in range(SIZE):
                dx, dy = (x + .5 - 16.0) / 12.2, (y + .5 - 16.0) / 12.2
                r = hypot(dx, dy)
                if r > 1.25:
                    continue
                ang = atan2(dy, dx)
                edge = 1.0 + .085 * sin(5 * ang + phase) + .055 * sin(3 * ang - phase * .8 + .5) + \
                       .03 * cos(8 * ang - phase)
                if r > edge:
                    if r < edge + .13 and abs(sin(6 * ang + phase * 1.7)) > .78 and hash01(x, y, 220 + f) > .32:
                        put(im, x, y, (206, 73, 15, 165))
                    continue
                rim = r / edge
                if rim > .94 and hash01(x, y, 230 + f) < .22:
                    continue
                swirl = ang + phase * 1.1 + rim * .7
                heat = (1 - rim) * 1.12 + .115 * sin(3 * swirl + rim * 4.5) + \
                       .07 * cos(5 * swirl - rim * 6.2 + f * .6)
                core = hypot(dx + .10, dy - .12)
                heat += .24 * max(0.0, 1 - core / .62)
                if rim > .52 and sin(2 * swirl - phase * .6 + rim * 7.0) < -.30:
                    heat -= .15
                heat += .09 * sin(4 * ang - phase * 1.3 + rim * 8.0) * (1 - .5 * rim)
                heat += (hash01(x, y, 240 + f) - .5) * .075
                if heat > 1.03:
                    color = (255, 248, 204, 255)
                elif heat > .80:
                    color = (255, 226, 104, 255)
                elif heat > .58:
                    color = (255, 190, 48, 255)
                elif heat > .37:
                    color = (250, 137, 23, 255)
                elif heat > .22:
                    color = (226, 92, 15, 255)
                elif heat > .11:
                    color = (174, 57, 11, 248)
                else:
                    color = (126, 37, 9, 235)
                put(im, x, y, color)
        frames.append(im)
    return frames




def wave_frames(air):
    frames = []
    for f in range(7):
        im = blank()
        t = f / 6.0
        base = (5.9 + 8.5 * t) if air else (5.6 + 8.8 * t)
        width = (3.1 * (1 - t) + 1.0) * (.86 if air else 1.0)
        for y in range(SIZE):
            for x in range(SIZE):
                dx, dy = x + .5 - 16.0, y + .5 - 16.0
                r, ang = hypot(dx, dy), atan2(dy, dx)
                slope = 0.0 if air else .8
                wobble = .72 * sin(3 * ang + f * .55 + slope) + .48 * cos(7 * ang - f * .8 + slope)
                cr = base + wobble * .42
                dr = abs(r - cr)
                if dr > width * .5:
                    continue
                breakup = hash01(x, y, 310 + f + (100 if air else 0))
                if f >= 1 and breakup < .06 + .20 * t:
                    continue
                strength = max(0.0, 1.0 - dr / max(.1, width * .5))
                if air:
                    if strength > .67:
                        color = (250, 254, 255, int(225 - 100 * t))
                    elif strength > .36:
                        color = (203, 232, 247, int(210 - 95 * t))
                    elif strength > .17:
                        color = (143, 191, 219, int(185 - 85 * t))
                    else:
                        color = (91, 135, 169, int(132 - 70 * t))
                else:
                    if strength > .66:
                        color = (255, 239, 192, int(238 - 110 * t))
                    elif strength > .38:
                        color = (228, 196, 148, int(220 - 100 * t))
                    elif strength > .17:
                        color = (178, 145, 111, int(190 - 95 * t))
                    else:
                        color = (121, 94, 76, int(142 - 78 * t))
                if strength < .24 and breakup > .68:
                    continue
                put(im, x, y, (*color[:3], max(16, color[3])))
        frames.append(im)
    return frames


def debris_frames():
    frames = []
    for f in range(16):
        im = blank()
        angle = f / 16.0 * tau
        ca, sa = cos(angle), sin(angle)
        for y in range(SIZE):
            for x in range(SIZE):
                sx, sy = x + .5 - 16.0, y + .5 - 16.0
                px, py = sx * ca - sy * sa, sx * sa + sy * ca
                r, ang = hypot(px, py), atan2(py, px)
                radius = 7.4 + 1.25 * sin(3 * ang + .6) + .85 * cos(5 * ang - .4)
                if r > radius:
                    continue
                if r > radius - .9 and hash01(x, y, 410 + f) < .22:
                    continue
                shade = -(sx * .58 + sy * .66) / 8.0 + .12 * sin(px * 1.4 - py * .9)
                if abs(px - 2.1) < .72 and abs(py + 1.6) < .72:
                    color = (226, 196, 131, 255)
                elif shade > .18:
                    color = (178, 151, 112, 255)
                elif shade > -.10:
                    color = (124, 104, 82, 255)
                elif shade > -.32:
                    color = (83, 71, 60, 255)
                else:
                    color = (54, 47, 43, 255)
                if r > radius - .7:
                    color = (46, 39, 35, 178)
                put(im, x, y, color)
        frames.append(im)
    return frames


def dust_frames():
    frames = []
    for f in range(16):
        im = blank()
        t = f / 15.0
        blobs = [
            (16.0, 17.6 - 1.8 * t, 8.0 + 4.5 * t, 0.0),
            (11.0 - 1.2 * t, 16.8 - 1.0 * t, 5.8 + 3.5 * t, 1.6),
            (21.0 + 1.2 * t, 16.2 - 1.2 * t, 6.0 + 3.4 * t, 2.9),
        ]
        for y in range(SIZE):
            for x in range(SIZE):
                dens = 0.0
                for bx, by, radius, ph in blobs:
                    dx, dy = x + .5 - bx, y + .5 - by
                    d = hypot(dx, dy) / radius
                    if d < 1:
                        dens = max(dens, (1 - d) * (.82 + .18 * cos(4 * atan2(dy, dx) + ph + t * 2.2)))
                dens += (hash01(x, y, 520 + f) - .5) * .16 - .18 * t
                if dens < .11 or hash01(x, y, 540 + f) < .02 + .32 * t:
                    continue
                alpha = max(18, int(round(min(240.0, dens / .78 * 240.0 * (1 - .24 * t)) / 16.0) * 16))
                if dens > .60:
                    color = (210, 188, 158, alpha)
                elif dens > .40:
                    color = (176, 154, 126, alpha)
                elif dens > .22:
                    color = (139, 119, 98, alpha)
                else:
                    color = (102, 87, 74, alpha)
                put(im, x, y, color)
        frames.append(im)
    return frames




def ember_frames():
    frames = []
    for f in range(8):
        im = blank()
        t = f / 8.0
        phase = t * tau
        length = 4.1 + 1.3 * sin(phase)
        width = 1.25 + .42 * cos(phase * .5)
        cx, cy = 16.0 + .6 * cos(phase), 16.0 + .5 * sin(phase * 1.5)
        rot = .35 * phase
        cr, sr = cos(rot), sin(rot)
        for y in range(SIZE):
            for x in range(SIZE):
                dx, dy = x + .5 - cx, y + .5 - cy
                rx, ry = dx * cr + dy * sr, -dx * sr + dy * cr
                cross = max(
                    (1 - abs(rx) / (length * 2.2)) * max(0, 1 - abs(ry) / width),
                    (1 - abs(ry) / (length * 2.2)) * max(0, 1 - abs(rx) / width),
                )
                v = max(cross, max(0.0, 1 - hypot(dx, dy) / 2.7) * 1.15)
                if v > .12:
                    if v > .78:
                        color = (255, 249, 208, 255)
                    elif v > .50:
                        color = (255, 216, 93, 250)
                    elif v > .28:
                        color = (255, 159, 38, 235)
                    else:
                        color = (221, 94, 22, 185)
                    put(im, x, y, color)
        sx = int(round(16 + 5.2 * cos(phase * 1.4 + 1.1)))
        sy = int(round(16 + 4.4 * sin(phase * 1.4 + 1.1)))
        put(im, sx, sy, (255, 225, 114, 245))
        if f % 2 == 0:
            put(im, sx + 1, sy, (255, 170, 45, 190))
        frames.append(im)
    return frames


def smoke_frames():
    frames = []
    for f in range(24):
        im = blank()
        t = f / 23.0
        cx = 16.0 + .75 * sin(t * pi * 1.2)
        cy = 19.0 - 4.5 * t
        blobs = [
            (cx, cy, 8.2 + 5.1 * t, 0.0),
            (cx - 5.0 - 1.6 * t, cy + 1.1 + .4 * t, 5.8 + 3.8 * t, 1.4),
            (cx + 4.9 + 1.7 * t, cy + .5 - .6 * t, 5.9 + 3.8 * t, 2.7),
            (cx + .2 - .8 * t, cy - 4.7 - 1.1 * t, 5.2 + 3.5 * t, 3.8),
        ]
        for y in range(SIZE):
            for x in range(SIZE):
                dens = 0.0
                for bx, by, radius, ph in blobs:
                    dx, dy = x + .5 - bx, y + .5 - by
                    d = hypot(dx, dy) / radius
                    if d < 1:
                        dens = max(dens, (1 - d) * (.86 + .14 * cos(3 * atan2(dy, dx) + ph + t * 2.4)))
                dens += (hash01(x, y, 610 + f) - .5) * .17 - .29 * t
                if dens < .12 or hash01(x, y, 630 + f // 2) < .02 + .38 * t:
                    continue
                alpha = max(18, min(230, int((dens / .78) * 235 * (1 - .68 * t))))
                if t < .35 and y + .5 > cy + .3 and hash01(x, y, 650) < .55 and dens > .50:
                    color = (142, 102, 70, alpha)
                elif t < .35 and y + .5 > cy + .3 and hash01(x, y, 650) < .55:
                    color = (104, 79, 57, alpha)
                elif dens > .64:
                    color = (122, 110, 98, alpha)
                elif dens > .46:
                    color = (96, 90, 84, alpha)
                elif dens > .28:
                    color = (70, 66, 63, alpha)
                else:
                    color = (48, 47, 48, alpha)
                if t > .55:
                    mixv = (t - .55) * .55
                    color = (
                        int(color[0] + (140 - color[0]) * mixv),
                        int(color[1] + (142 - color[1]) * mixv),
                        int(color[2] + (146 - color[2]) * mixv),
                        alpha,
                    )
                put(im, x, y, color)
        frames.append(im)
    return frames




def splash_frames():
    frames = []
    for f in range(13):
        im = blank()
        t = f / 12.0
        fade = 1.0 if f < 10 else max(.35, 1 - (f - 10) * .22)
        cx, cy = 16.0, 20.5
        for k in range(-3, 4):
            angle = k * .235
            reach = (5.0 + 10.5 * t) * (1.0 - .10 * abs(k))
            steps = int(max(3, reach * 1.6))
            for i in range(steps):
                u = (i + 1) / steps
                px = cx + sin(angle) * reach * (u ** 1.15)
                py = cy - cos(angle) * reach * u + (2.3 * t + 1.2) * u * u * abs(sin(angle))
                ix, iy = int(px // 1), int(py // 1)
                if not (0 <= ix < SIZE and 0 <= iy < SIZE):
                    continue
                if u < .35 or (k == 0 and u < .60):
                    color = (243, 253, 255)
                elif u < .68:
                    color = (185, 234, 252)
                elif u < .88:
                    color = (95, 192, 235)
                else:
                    color = (45, 141, 204)
                alpha = int((255 if u < .8 else 220) * fade)
                put(im, ix, iy, (*color, alpha))
                if u < .45 and k % 2 == 0:
                    put(im, ix + 1, iy, (*color, max(60, int(alpha * .8))))
        cr = 1.7 + 2.2 * t
        for y in range(SIZE):
            for x in range(SIZE):
                dist = hypot(x + .5 - cx, y + .5 - cy)
                if dist <= cr:
                    if dist < cr * .48:
                        color = (246, 254, 255)
                    elif dist < cr * .78:
                        color = (174, 231, 251)
                    else:
                        color = (83, 181, 230)
                    alpha = int((245 - 80 * t) * fade)
                    if alpha > 10:
                        put(im, x, y, (*color, alpha))
        if f >= 2:
            for k in range(7):
                ang = -.95 + k * .315
                d = 3.0 + 7.8 * t + .8 * sin(k * 2.1 + f * .6)
                px = cx + sin(ang) * d
                py = cy - cos(ang) * d + (1.6 * t + .8) * sin(ang) ** 2 * d * .22
                ix, iy = int(round(px)), int(round(py))
                if (k + f) % 3 == 0 and 0 <= ix < SIZE and 0 <= iy < SIZE:
                    color = (215, 244, 255) if k % 2 else (121, 204, 239)
                    put(im, ix, iy, (*color, max(42, int(220 * fade))))
        frames.append(im)
    return frames


def bubble_frames():
    frames = []
    for f in range(18):
        im = blank()
        t = f / 17.0
        fade = 1.0 if f < 14 else max(.25, 1 - (f - 14) * .18)
        bubbles = [
            (-4.6, 25.4, 13.0, 2.55, 0.0),
            (1.4, 26.3, 14.6, 3.35, 1.5),
            (5.0, 25.6, 13.7, 2.05, 2.9),
        ]
        for ox, oy, rise, r0, ph in bubbles:
            bx = 16.0 + ox + 1.35 * sin(t * tau * 1.15 + ph)
            by = oy - rise * t - .6 * cos(t * tau + ph)
            radius = r0 * (.88 + .12 * sin(t * pi + ph))
            for y in range(SIZE):
                for x in range(SIZE):
                    dx, dy = x + .5 - bx, y + .5 - by
                    d = hypot(dx, dy)
                    if abs(d - radius) <= .82:
                        if dx + dy < -radius * .25:
                            color, base = (238, 252, 255), 225
                        elif abs(d - radius) < .45:
                            color, base = (176, 232, 252), 200
                        else:
                            color, base = (91, 186, 232), 195
                        alpha = int(base * fade)
                        if alpha > 18:
                            put(im, x, y, (*color, alpha))
                    elif d < radius * .45 and dx < 0 and dy < 0:
                        alpha = int(170 * fade)
                        if alpha > 18:
                            put(im, x, y, (224, 247, 255, alpha))
        frames.append(im)
    return frames


def foam_frames():
    frames = []
    for f in range(24):
        im = blank()
        t = f / 23.0
        cx = 16.0 + .7 * sin(t * pi * 1.2 + .4)
        cy = 19.0 - 3.8 * t
        blobs = [
            (cx, cy, 8.0 + 4.7 * t, 0.0),
            (cx - 4.8 - 1.5 * t, cy + 1.0 + .3 * t, 5.7 + 3.6 * t, 1.3),
            (cx + 4.9 + 1.6 * t, cy + .6 - .5 * t, 5.8 + 3.6 * t, 2.5),
            (cx + .1 - .5 * t, cy - 4.4 - 1.0 * t, 4.9 + 3.3 * t, 3.4),
        ]
        for y in range(SIZE):
            for x in range(SIZE):
                dens = 0.0
                for bx, by, radius, ph in blobs:
                    dx, dy = x + .5 - bx, y + .5 - by
                    d = hypot(dx, dy) / radius
                    if d < 1:
                        dens = max(dens, (1 - d) * (.80 + .20 * cos(4 * atan2(dy, dx) + ph + t * 2.6)))
                dens += (hash01(x, y, 760 + f) - .5) * .17 - .23 * t
                if dens < .13 or hash01(x, y, 780 + f // 2) < .035 + .41 * t:
                    continue
                alpha = max(17, min(228, int((dens / .80) * 232 * (1 - .68 * t))))
                if dens > .62:
                    color = (238, 251, 255, alpha)
                elif dens > .44:
                    color = (190, 230, 246, alpha)
                elif dens > .27:
                    color = (133, 199, 227, alpha)
                elif dens > .17:
                    color = (87, 157, 192, alpha)
                else:
                    color = (53, 112, 153, alpha)
                if hash01(x, y, 790) < .06:
                    color = (246, 254, 255, alpha) if dens > .35 else (167, 224, 245, alpha)
                put(im, x, y, color)
        frames.append(im)
    return frames




def effect(name, texture, frames, fps, lifetime, size, mode, count=1, offset=(0, 0, 0),
           radius=0, speed=None, accel=None, alpha="(1 - variable.particle_age / variable.particle_lifetime)"):
    if isinstance(size, (int, float)):
        size = [size, size]
    elif isinstance(size, str):
        size = [size, size]
    else:
        size = list(size)
    parts = {
        "minecraft:emitter_rate_instant": {"num_particles": count},
        "minecraft:emitter_lifetime_once": {"active_time": .05},
        "minecraft:particle_lifetime_expression": {"max_lifetime": lifetime},
        "minecraft:particle_appearance_billboard": {
            "size": size,
            "facing_camera_mode": mode,
            "uv": {
                "texture_width": SIZE * frames,
                "texture_height": SIZE,
                "flipbook": {
                    "base_UV": [0, 0],
                    "size_UV": [SIZE, SIZE],
                    "step_UV": [SIZE, 0],
                    "frames_per_second": fps,
                    "max_frame": frames,
                    "loop": False,
                },
            },
        },
        "minecraft:particle_appearance_tinting": {"color": [1, 1, 1, alpha]},
    }
    if radius:
        parts["minecraft:emitter_shape_sphere"] = {
            "offset": list(offset), "radius": radius, "direction": "outwards"}
    else:
        parts["minecraft:emitter_shape_point"] = {"offset": list(offset), "direction": [0, 1, 0]}
    if speed is not None:
        parts["minecraft:particle_initial_speed"] = speed
    if accel is not None:
        parts["minecraft:particle_motion_dynamic"] = {"linear_acceleration": list(accel)}
    return {
        "format_version": "1.10.0",
        "particle_effect": {
            "description": {
                "identifier": "bedrock_throw:" + name,
                "basic_render_parameters": {
                    "material": "particles_blend",
                    "texture": "textures/particle/" + texture,
                },
            },
            "components": parts,
        },
    }


EFFECTS = (
    ("blast_core", "bt_blast_core", core_frames, dict(
        frames=4, fps=50, lifetime=.08,
        size="1.55 * (0.55 + 0.75 * variable.particle_age / variable.particle_lifetime)",
        mode="lookat_xyz", offset=(0, .15, 0), alpha=FADE.format("8"))),
    ("blast_fireball", "bt_blast_fireball", fireball_frames, dict(
        frames=6, fps=24, lifetime=.25,
        size="1.85 * (0.78 + 0.34 * variable.particle_age / variable.particle_lifetime)",
        mode="lookat_y", offset=(0, .30, 0), alpha=FADE.format("5"))),
    ("blast_wave_ground", "bt_blast_wave", lambda: wave_frames(False), dict(
        frames=7, fps=20, lifetime=.35,
        size="3.2 * (0.72 + 0.38 * variable.particle_age / variable.particle_lifetime)",
        mode="emitter_transform_xz", offset=(0, .02, 0), alpha=FADE.format("4"))),
    ("blast_wave_air", "bt_blast_wave_air", lambda: wave_frames(True), dict(
        frames=7, fps=20, lifetime=.35,
        size="3.1 * (0.70 + 0.42 * variable.particle_age / variable.particle_lifetime)",
        mode="lookat_xyz", offset=(0, .15, 0), alpha=FADE.format("4"))),
    ("blast_debris", "bt_blast_debris", debris_frames, dict(
        frames=16, fps=20, lifetime=.8, size=[.16, .16], mode="lookat_xyz",
        count=10, offset=(0, .30, 0), radius=.25, speed=3.3, accel=(0, -9.0, 0), alpha=FADE.format("4"))),
    ("blast_dust", "bt_blast_dust", dust_frames, dict(
        frames=16, fps=20, lifetime=.8,
        size="0.9 * (0.55 + 0.85 * variable.particle_age / variable.particle_lifetime)",
        mode="lookat_y", count=5, offset=(0, .22, 0), radius=.48, speed=1.25,
        accel=(0, .46, 0), alpha=FADE.format("3.2"))),
    ("blast_ember", "bt_blast_ember", ember_frames, dict(
        frames=8, fps=20, lifetime=.4, size=[.13, .13], mode="lookat_xyz",
        count=7, offset=(0, .35, 0), radius=.22, speed=3.4, accel=(0, -3.2, 0))),
    ("blast_smoke", "bt_blast_smoke", smoke_frames, dict(
        frames=24, fps=10, lifetime=2.4,
        size="1.05 * (0.65 + 0.90 * variable.particle_age / variable.particle_lifetime)",
        mode="lookat_y", count=5, offset=(0, .45, 0), radius=.52, speed=.62,
        accel=(0, .30, 0), alpha=FADE.format("2.8"))),
    ("blast_splash", "bt_blast_splash", splash_frames, dict(
        frames=13, fps=20, lifetime=.65,
        size="1.6 * (0.65 + 0.65 * variable.particle_age / variable.particle_lifetime)",
        mode="lookat_y", count=3, offset=(0, .15, 0), radius=.28, speed=2.1,
        accel=(0, -7.2, 0), alpha=FADE.format("4.5"))),
    ("blast_bubble", "bt_blast_bubble", bubble_frames, dict(
        frames=18, fps=20, lifetime=.9, size=[.36, .36], mode="lookat_xyz",
        count=10, offset=(0, .15, 0), radius=.50, speed=.8, accel=(0, 1.7, 0))),
    ("blast_foam", "bt_blast_foam", foam_frames, dict(
        frames=24, fps=10, lifetime=2.4,
        size="1.1 * (0.65 + 0.85 * variable.particle_age / variable.particle_lifetime)",
        mode="lookat_y", count=4, offset=(0, .25, 0), radius=.46, speed=.45,
        accel=(0, .24, 0), alpha=FADE.format("2.7"))),
)


def build(root=ROOT):
    root = Path(root)
    textures = root / "textures/particle"
    particles = root / "particles"
    textures.mkdir(parents=True, exist_ok=True)
    particles.mkdir(parents=True, exist_ok=True)
    for name, texture, make_frames, options in EFFECTS:
        frames = make_frames()
        assert len(frames) == options["frames"]
        sheet = Image.new("RGBA", (SIZE * len(frames), SIZE), TRANSPARENT)
        for index, frame in enumerate(frames):
            sheet.paste(frame, (index * SIZE, 0))
        sheet.save(textures / (texture + ".png"))
        data = effect(name, texture, **options)
        (particles / (name + ".particle.json")).write_text(
            json.dumps(data, indent=2) + "\n", encoding="utf8", newline="\n")


if __name__ == "__main__":
    build()

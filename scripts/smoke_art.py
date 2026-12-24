# SPDX-License-Identifier: GPL-3.0-only
"""Deterministic art and definitions for authoritative voxel smoke layers."""
import json
import math
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parents[1] / "resource_pack"
SIZE = 32
TINTS = {
    "white": (0.84, 0.87, 0.86),
    "red": (0.82, 0.27, 0.24),
    "green": (0.40, 0.74, 0.48),
    "purple": (0.66, 0.44, 0.86),
}


def hash01(x, y, seed=0):
    n = (x * 374761393 + y * 668265263 + seed * 1442695041) & 0xFFFFFFFF
    n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
    n ^= n >> 16
    return (n & 0xFFFF) / 65535.0


def clamp01(value):
    return max(0.0, min(1.0, value))


def smooth(edge0, edge1, x):
    if edge1 == edge0:
        return 0.0 if x < edge0 else 1.0
    t = clamp01((x - edge0) / (edge1 - edge0))
    return t * t * (3.0 - 2.0 * t)


def border_fade(x, y):
    return smooth(0.025, 0.105, 1.0 - max(abs(x), abs(y)))


def shade_rgb(rgb, factor):
    return tuple(clamp01(channel * factor) for channel in rgb)


def write_rgba(image, x, y, body, shade, alpha_scale):
    if x in (0, SIZE - 1) or y in (0, SIZE - 1) or body <= 0.015:
        return
    alpha = int(255.0 * clamp01(body * alpha_scale))
    if alpha <= 2:
        return
    grain = 0.035 * (hash01(x, y, 37) - 0.5)
    grey = int(round(255.0 * clamp01(0.30 + 0.72 * shade + grain)))
    image.putpixel((x, y), (grey, grey, grey, alpha))


def volume_texture():
    # One coherent, lumpy puff rather than a bouquet of separate dots. The
    # silhouette bulges asymmetrically and folds into shadow toward its base.
    image = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    for y in range(SIZE):
        for x in range(SIZE):
            u = (x + 0.5 - SIZE / 2) / (SIZE / 2)
            v = -(y + 0.5 - SIZE / 2) / (SIZE / 2)
            wx = u * 1.03 + 0.035 * math.sin(v * 5.0 + 0.4)
            wy = v * 1.05 + 0.032 * math.cos(u * 4.7 - 0.3)
            theta = math.atan2(wy, wx)
            radius = math.hypot(wx, wy)
            edge = 0.76 + 0.115 * math.sin(3.0 * theta + 0.55) + 0.065 * math.sin(5.0 * theta - 1.0)
            edge += 0.050 * math.sin(2.0 * theta + wy * 2.1) + 0.025 * math.sin(7.0 * theta + wx)
            bulge = 0.17 * math.exp(-((wx + 0.27) ** 2 / 0.085 + (wy - 0.30) ** 2 / 0.075))
            bulge += 0.14 * math.exp(-((wx - 0.30) ** 2 / 0.080 + (wy + 0.05) ** 2 / 0.085))
            body = 1.0 - radius / max(0.20, edge) + bulge
            body = smooth(0.015, 0.60, body + 0.045 * (hash01(x, y, 71) - 0.5))
            body *= border_fade(u, v)
            # Low-contrast interior lighting keeps overlapping puffs from
            # reading as separate bright dots.
            light = 0.64 + 0.15 * (-wx * 0.55 + wy * 0.76)
            light += 0.045 * math.sin(wx * 5.3 + wy * 3.8) - 0.055 * max(0.0, 0.5 - 0.5 * wy) ** 1.6
            write_rgba(image, x, y, body, clamp01(light), 0.76)
    return image


def crown_texture():
    # Tall asymmetric cumulus with connected bases and several clear upper
    # lobes. Shading is global (sun from upper-left) instead of per-lobe spots.
    image = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    lobes = (
        (-0.31, 0.18, 0.35, 0.42, 0.96),
        (0.01, 0.34, 0.39, 0.39, 1.00),
        (0.32, 0.19, 0.36, 0.43, 0.98),
        (-0.04, -0.18, 0.58, 0.44, 1.00),
    )
    for y in range(SIZE):
        for x in range(SIZE):
            u = (x + 0.5 - SIZE / 2) / (SIZE / 2)
            v = -(y + 0.5 - SIZE / 2) / (SIZE / 2)
            wx = u + 0.035 * math.sin(v * 5.2 + 0.8)
            wy = v + 0.030 * math.cos(u * 5.5 - 0.4)
            coverage = 0.0
            for cx, cy, rx, ry, weight in lobes:
                dx = (wx - cx) / rx
                dy = (wy - cy) / ry
                coverage = max(coverage, weight * (1.0 - dx * dx - dy * dy))
            coverage += 0.07 * math.exp(-((wx + 0.08) ** 2 / 0.12 + (wy + 0.22) ** 2 / 0.11))
            body = smooth(0.005, 0.62, coverage + 0.035 * (hash01(x, y, 131) - 0.5))
            body *= border_fade(u, v)
            light = 0.62 + 0.25 * (-wx * 0.50 + wy * 0.82)
            light += 0.055 * math.sin(wx * 7.0 - wy * 3.2)
            # Two soft saddles separate the billows without creating petals.
            light -= 0.10 * math.exp(-((wx + 0.15) / 0.075) ** 2 - ((wy - 0.20) / 0.30) ** 2)
            light -= 0.09 * math.exp(-((wx - 0.16) / 0.075) ** 2 - ((wy - 0.18) / 0.28) ** 2)
            light -= 0.13 * max(0.0, 0.5 - 0.5 * wy) ** 1.7
            write_rgba(image, x, y, body, clamp01(light), 0.74)
    return image


def wisp_texture():
    # Curled strand for core parallax and thin recovery smoke. The central
    # ridge is bright and the edges roll off to transparent.
    image = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    for y in range(SIZE):
        for x in range(SIZE):
            u = (x + 0.5 - SIZE / 2) / (SIZE / 2)
            v = -(y + 0.5 - SIZE / 2) / (SIZE / 2)
            centerline = 0.16 * math.sin(v * 3.4 + 0.4) + 0.055 * math.sin(v * 6.2)
            width = 0.24 * (0.60 + 0.40 * math.cos(v * 2.4 + 0.2))
            ridge = 1.0 - abs(u - centerline) / max(0.07, width)
            body = ridge - 0.16 * abs(v) ** 1.4
            shade = clamp01(0.34 + 0.62 * max(0.0, ridge) + 0.08 * math.sin(v * 5.0))
            grain = 0.055 * (hash01(x, y, 173) - 0.5)
            body = smooth(0.04, 0.74, body + grain) * border_fade(u, v)
            write_rgba(image, x, y, body, shade, 0.60)
    return image


def vortex_texture():
    # Short torn crescent thrown off the rim of a newly opened or regrowing
    # hole. It gives edge displacement without filling the opening.
    image = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    for y in range(SIZE):
        for x in range(SIZE):
            u = (x + 0.5 - SIZE / 2) / (SIZE / 2)
            v = -(y + 0.5 - SIZE / 2) / (SIZE / 2)
            angle = math.atan2(v, u)
            radius = math.hypot(u * 0.94, v * 1.04)
            ring = 1.0 - abs(radius - (0.38 + 0.045 * math.sin(2.0 * angle + 0.6))) / 0.15
            opening = smooth(-0.25, 0.80, math.cos(angle + 0.45))
            tail_center = 0.16 + 0.12 * math.sin(v * 4.1 + 0.8)
            tail = 1.0 - abs(u - tail_center) / 0.12 - 0.24 * abs(v)
            body = max(ring * (0.18 + 0.82 * opening), tail * 0.58)
            shade = clamp01(0.38 + 0.48 * max(0.0, ring) + 0.20 * (0.5 + 0.5 * math.sin(angle * 2.0)))
            grain = 0.05 * (hash01(x, y, 211) - 0.5)
            body = smooth(0.055, 0.66, body + grain) * border_fade(u, v)
            write_rgba(image, x, y, body, shade, 0.64)
    return image


def validate_texture(image, name):
    if image.size != (SIZE, SIZE) or image.mode != "RGBA":
        raise ValueError(f"{name}: expected {SIZE}x{SIZE} RGBA")
    for x in range(SIZE):
        for y in (0, SIZE - 1):
            if image.getpixel((x, y))[3] != 0:
                raise ValueError(f"{name}: border {(x, y)} is not transparent")
    for y in range(SIZE):
        for x in (0, SIZE - 1):
            if image.getpixel((x, y))[3] != 0:
                raise ValueError(f"{name}: border {(x, y)} is not transparent")
    peak = 0
    visible = 0
    for y in range(SIZE):
        for x in range(SIZE):
            r, g, b, alpha = image.getpixel((x, y))
            if not (r == g == b):
                raise ValueError(f"{name}: RGB must be neutral so pack tint stays accurate")
            peak = max(peak, alpha)
            visible += alpha > 16
    if peak == 0 or peak >= 245:
        raise ValueError(f"{name}: invalid peak alpha {peak}")
    opaque_ratio = visible / float(SIZE * SIZE)
    if opaque_ratio > 0.72:
        raise ValueError(f"{name}: silhouette is too rectangular ({opaque_ratio:.2f})")


def particle(name, texture, rgb, lifetime, alpha_expr, size_from, size_to, speed, accel, drag,
             spin, collision=False):
    component = {
        "minecraft:emitter_rate_instant": {"num_particles": 1},
        "minecraft:emitter_lifetime_once": {"active_time": 0.05},
        "minecraft:particle_lifetime_expression": {"max_lifetime": lifetime},
        "minecraft:emitter_shape_point": {"offset": [0, 0, 0], "direction": [0, 1, 0]},
        "minecraft:particle_initial_speed": speed,
        "minecraft:particle_motion_dynamic": {
            "linear_acceleration": [0, accel, 0],
            "linear_drag_coefficient": drag,
        },
        "minecraft:particle_initial_spin": {
            "rotation": f"math.random(-{spin}, {spin})",
            "rotation_rate": f"math.random(-{max(1, spin // 3)}, {max(1, spin // 3)})",
        },
        "minecraft:particle_appearance_billboard": {
            "size": [
                f"{size_from} + {round(size_to - size_from, 3)} * (variable.particle_age / variable.particle_lifetime)",
                f"{size_from} + {round(size_to - size_from, 3)} * (variable.particle_age / variable.particle_lifetime)",
            ],
            "facing_camera_mode": "lookat_xyz",
            "uv": {
                "texture_width": SIZE,
                "texture_height": SIZE,
                "uv": [0, 0],
                "uv_size": [SIZE, SIZE],
            },
        },
        "minecraft:particle_appearance_tinting": {
            "color": [rgb[0], rgb[1], rgb[2], f"{alpha_expr} * {fade}"],
        },
    }
    if collision:
        component["minecraft:particle_motion_collision"] = {
            "enabled": True,
            "collision_drag": 0.8,
            "coefficient_of_restitution": 0.0,
            "collision_radius": 0.06,
            "expire_on_contact": False,
        }
    return {
        "format_version": "1.10.0",
        "particle_effect": {
            "description": {
                "identifier": f"bedrock_throw:{name}",
                "basic_render_parameters": {
                    "material": "particles_blend",
                    "texture": f"textures/particle/{texture}",
                },
            },
            "components": component,
        },
    }


fade = "(math.min(1, variable.particle_age * 12) * math.min(1, (1 - variable.particle_age / variable.particle_lifetime) * 3))"


def definitions():
    out = {}
    for color, rgb in TINTS.items():
        # Main body: soft overlapping puffs form one continuous cloud mass.
        out[f"smoke_cloud_{color}"] = particle(
            f"smoke_cloud_{color}", "bt_smoke_volume", rgb, 0.46, 0.42,
            1.55, 2.75, 0.08, 0.12, 0.40, 24, False,
        )
        # Ground-hugging root puffs: darker than the sunlit crown.
        out[f"smoke_root_{color}"] = particle(
            f"smoke_root_{color}", "bt_smoke_volume", shade_rgb(rgb, 0.81), 0.48, 0.45,
            1.65, 2.65, 0.03, 0.05, 0.46, 16, True,
        )
        # Dense interior billows add depth without repeated bright spots.
        out[f"smoke_inner_{color}"] = particle(
            f"smoke_inner_{color}", "bt_smoke_volume", shade_rgb(rgb, 0.84), 0.40, 0.31,
            1.40, 2.45, 0.05, 0.08, 0.34, 18, False,
        )
        # Sparse curls give interior parallax without covering the mass.
        out[f"smoke_wisp_{color}"] = particle(
            f"smoke_wisp_{color}", "bt_smoke_wisp", shade_rgb(rgb, 0.82), 0.30, 0.16,
            0.48, 0.88, 0.04, 0.07, 0.38, 20, False,
        )
        # Asymmetric crown clusters stay restrained so the top reads as
        # billows rather than a row of bright balls.
        out[f"smoke_edge_{color}"] = particle(
            f"smoke_edge_{color}", "bt_smoke_crown", shade_rgb(rgb, 1.04), 0.50, 0.34,
            1.60, 2.75, 0.10, 0.12, 0.26, 10, False,
        )
        # Partial-density and wake-recovery puffs remain legible as mist.
        out[f"smoke_thin_{color}"] = particle(
            f"smoke_thin_{color}", "bt_smoke_volume", shade_rgb(rgb, 0.96), 0.44, 0.39,
            1.40, 2.45, 0.04, 0.06, 0.40, 18, False,
        )
        # Short-lived rim curls stay well inside the 0.6 s carve hold.
        out[f"smoke_vortex_{color}"] = particle(
            f"smoke_vortex_{color}", "bt_smoke_vortex", shade_rgb(rgb, 1.04), 0.21, 0.48,
            0.42, 0.86, 0.04, 0.05, 0.38, 42, False,
        )
    return out


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8", newline="\n")


def build(root=ROOT):
    root = Path(root)
    (root / "textures/particle").mkdir(parents=True, exist_ok=True)
    (root / "particles").mkdir(parents=True, exist_ok=True)
    textures = {
        "bt_smoke_volume.png": volume_texture(),
        "bt_smoke_crown.png": crown_texture(),
        "bt_smoke_wisp.png": wisp_texture(),
        "bt_smoke_vortex.png": vortex_texture(),
    }
    for name, image in textures.items():
        validate_texture(image, name)
        image.save(root / "textures/particle" / name)
    for name, definition in definitions().items():
        write(root / f"particles/{name}.particle.json", json.dumps(definition, indent=2) + "\n")


if __name__ == "__main__":
    build()

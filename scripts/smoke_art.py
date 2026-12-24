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


def lobe_field(wx, wy, lobes):
    values = []
    for cx, cy, rx, ry, weight in lobes:
        dx = (wx - cx) / rx
        dy = (wy - cy) / ry
        values.append(max(0.0, weight * (1.0 - dx * dx - dy * dy)))
    values.sort(reverse=True)
    top = values[0] if values else 0.0
    second = values[1] if len(values) > 1 else 0.0
    rest = sum(values[2:]) if len(values) > 2 else 0.0
    return top, second, rest


def shade_rgb(rgb, factor):
    return tuple(clamp01(channel * factor) for channel in rgb)


def write_rgba(image, x, y, body, shade, alpha_scale):
    if x in (0, SIZE - 1) or y in (0, SIZE - 1) or body <= 0.015:
        return
    alpha = int(255.0 * clamp01(body * alpha_scale))
    if alpha <= 2:
        return
    grain = 0.028 * (hash01(x, y, 37) - 0.5)
    grey = int(round(255.0 * clamp01(0.22 + 0.74 * shade + grain)))
    image.putpixel((x, y), (grey, grey, grey, alpha))


def volume_texture():
    # Connected multi-lobe cumulus. The dark saddle lines are soft internal
    # folds, while the silhouette fades to zero alpha without a bright rim.
    image = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    lobes = (
        (-0.18, 0.10, 0.54, 0.46, 0.98),
        (0.25, 0.27, 0.38, 0.32, 0.94),
        (0.32, -0.19, 0.40, 0.36, 0.95),
        (-0.20, -0.32, 0.34, 0.30, 0.90),
        (-0.43, 0.00, 0.26, 0.29, 0.80),
    )
    for y in range(SIZE):
        for x in range(SIZE):
            u = (x + 0.5 - SIZE / 2) / (SIZE / 2)
            v = -(y + 0.5 - SIZE / 2) / (SIZE / 2)
            wx = u + 0.040 * math.sin(v * 4.7 + 0.4)
            wy = v + 0.032 * math.cos(u * 4.2 - 0.3)
            top, second, rest = lobe_field(wx, wy, lobes)
            coverage = top + 0.13 * second + 0.06 * rest
            body = smooth(0.012, 0.54, coverage + 0.035 * (hash01(x, y, 71) - 0.5))
            body *= border_fade(u, v)
            fold = clamp01(1.0 - abs(top - second) / 0.21) * smooth(0.10, 0.43, top)
            light = 0.52 + 0.32 * (-0.42 * wx + 0.80 * wy)
            light -= 0.11 * fold
            light += 0.055 * math.sin(wx * 4.3 + wy * 3.1)
            light -= 0.16 * smooth(0.15, 0.90, -wy)
            write_rgba(image, x, y, body, clamp01(light), 0.68)
    return image


def crown_texture():
    # Asymmetric upper cumulus with connected bases. Broad folds keep the
    # billows readable without per-lobe bright spots or a hard outline.
    image = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    lobes = (
        (-0.34, 0.14, 0.35, 0.38, 0.94),
        (-0.05, 0.34, 0.36, 0.37, 1.00),
        (0.30, 0.13, 0.34, 0.40, 0.96),
        (0.04, -0.20, 0.59, 0.36, 1.00),
        (-0.41, -0.13, 0.24, 0.24, 0.68),
        (0.38, -0.16, 0.28, 0.22, 0.70),
    )
    for y in range(SIZE):
        for x in range(SIZE):
            u = (x + 0.5 - SIZE / 2) / (SIZE / 2)
            v = -(y + 0.5 - SIZE / 2) / (SIZE / 2)
            wx = u + 0.035 * math.sin(v * 5.1 + 0.6)
            wy = v + 0.026 * math.cos(u * 4.9 - 0.4)
            top, second, rest = lobe_field(wx, wy, lobes)
            coverage = top + 0.12 * second + 0.05 * rest
            body = smooth(0.010, 0.56, coverage + 0.032 * (hash01(x, y, 131) - 0.5))
            body *= border_fade(u, v)
            fold = clamp01(1.0 - abs(top - second) / 0.20) * smooth(0.12, 0.46, top)
            light = 0.53 + 0.34 * (-0.38 * wx + 0.86 * wy)
            light -= 0.13 * fold
            light += 0.050 * math.sin(wx * 5.3 - wy * 2.4)
            light -= 0.16 * smooth(0.10, 0.85, -wy)
            write_rgba(image, x, y, body, clamp01(light), 0.66)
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
            body = ridge - 0.18 * abs(v) ** 1.35
            body = smooth(0.03, 0.72, body + 0.05 * (hash01(x, y, 173) - 0.5)) * border_fade(u, v)
            shade = clamp01(0.38 + 0.42 * max(0.0, ridge) + 0.07 * math.sin(v * 4.8)
                            + 0.08 * (-0.35 * u + 0.55 * v))
            write_rgba(image, x, y, body, shade, 0.54)
    return image


def vortex_texture():
    # Loose, wind-sheared fragments with broad soft cores. No stroked arc,
    # hard highlights or closed outline when several wisps overlap.
    image = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    for y in range(SIZE):
        for x in range(SIZE):
            u = (x + 0.5) / (SIZE / 2) - 1.0
            v = 1.0 - (y + 0.5) / (SIZE / 2)
            a = u + 0.13 * math.sin(4.0 * v + 0.3)
            b = v - 0.27 * u + 0.07 * math.sin(6.0 * u + v)
            fog = 0.0
            light_sum = 0.0
            for cx, cy, rx, ry, gain in (
                (-0.18, -0.07, 0.47, 0.36, 0.70),
                (0.25, 0.11, 0.36, 0.27, 0.58),
                (-0.08, 0.32, 0.29, 0.26, 0.36),
                (0.36, -0.31, 0.25, 0.17, 0.30),
            ):
                weight = math.exp(-((a - cx) / rx) ** 2 - ((b - cy) / ry) ** 2)
                fog += gain * weight
                light_sum += gain * weight * (0.52 + 0.34 * (-0.45 * (a - cx) + 0.65 * (b - cy)))
            fog *= 0.88 + 0.08 * math.sin(8.8 * a + 5.1 * b) + 0.04 * (hash01(x, y, 211) - 0.5) * 2
            shade = clamp01(0.36 + 0.42 * light_sum / max(0.08, fog) + 0.08 * v)
            write_rgba(image, x, y, fog * border_fade(u, v), shade, 0.60)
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
            f"smoke_cloud_{color}", "bt_smoke_volume", rgb, 0.20, 0.52,
            1.45, 2.20, 0.07, 0.09, 0.45, 28, False,
        )
        # Ground-hugging root puffs: darker than the sunlit crown.
        out[f"smoke_root_{color}"] = particle(
            f"smoke_root_{color}", "bt_smoke_volume", shade_rgb(rgb, 0.79), 0.21, 0.54,
            1.48, 2.18, 0.025, 0.04, 0.50, 20, True,
        )
        # Dense interior billows add depth without repeated bright spots.
        out[f"smoke_inner_{color}"] = particle(
            f"smoke_inner_{color}", "bt_smoke_volume", shade_rgb(rgb, 0.70), 0.17, 0.38,
            1.22, 1.86, 0.04, 0.055, 0.48, 24, False,
        )
        # Sparse curls give interior parallax without covering the mass.
        out[f"smoke_wisp_{color}"] = particle(
            f"smoke_wisp_{color}", "bt_smoke_wisp", shade_rgb(rgb, 0.80), 0.15, 0.25,
            0.46, 0.82, 0.03, 0.045, 0.48, 30, False,
        )
        # Asymmetric crown clusters stay restrained so the top reads as
        # billows rather than a row of bright balls.
        out[f"smoke_edge_{color}"] = particle(
            f"smoke_edge_{color}", "bt_smoke_crown", shade_rgb(rgb, 1.04), 0.21, 0.48,
            1.50, 2.28, 0.07, 0.08, 0.43, 26, False,
        )
        # Partial-density and wake-recovery puffs remain legible as mist.
        out[f"smoke_thin_{color}"] = particle(
            f"smoke_thin_{color}", "bt_smoke_volume", shade_rgb(rgb, 0.93), 0.17, 0.40,
            1.20, 1.84, 0.035, 0.05, 0.46, 24, False,
        )
        # Short-lived fragments turn as they rise and fade within the carve hold.
        out[f"smoke_vortex_{color}"] = particle(
            f"smoke_vortex_{color}", "bt_smoke_vortex", shade_rgb(rgb, 0.92), 0.12, 0.42,
            0.36, 0.80, 0.12, 0.10, 0.46, 140, False,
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

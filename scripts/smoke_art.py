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
    return smooth(0.04, 0.20, 1.0 - max(abs(x), abs(y)))


def neutral_rgb(body, value=0.0):
    level = int(222.0 + 33.0 * clamp01(0.55 * body + value))
    level = max(0, min(255, level))
    return level, level, level


def write_rgba(image, x, y, body, alpha_scale):
    if body <= 0.015:
        return
    alpha = int(255.0 * clamp01(body * alpha_scale))
    if alpha <= 2:
        return
    rgb = neutral_rgb(body, hash01(x, y, 37) * 0.12 - 0.06)
    image.putpixel((x, y), (*rgb, alpha))


def volume_texture():
    # Soft multi-lobed body puff. Neutral greyscale RGB lets Bedrock's tint
    # component produce pack colors without baking a colored halo.
    image = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    lobes = (
        (-0.31, 0.07, 0.43, 0.40, 0.50),
        (0.25, -0.18, 0.42, 0.43, 0.47),
        (0.12, 0.28, 0.42, 0.39, 0.46),
        (-0.10, -0.35, 0.37, 0.31, 0.36),
    )
    for y in range(SIZE):
        for x in range(SIZE):
            u = (x + 0.5 - SIZE / 2) / (SIZE / 2)
            v = (y + 0.5 - SIZE / 2) / (SIZE / 2)
            wx = u + 0.075 * math.sin(v * 4.7 + 0.4)
            wy = v + 0.070 * math.cos(u * 5.1 - 0.3)
            angle = math.atan2(wy, wx)
            edge = 0.82 + 0.075 * math.sin(3 * angle + 0.7) + 0.045 * math.sin(5 * angle - 0.4)
            body = 1.0 - math.hypot(wx, wy) / edge
            for cx, cy, rx, ry, weight in lobes:
                lobe = weight * (1.0 - ((wx - cx) / rx) ** 2 - ((wy - cy) / ry) ** 2)
                body = max(body, lobe)
            grain = 0.085 * (hash01(x, y, 71) - 0.5) + 0.035 * math.sin(wx * 8.0 + wy * 5.0)
            body = smooth(0.04, 0.72, body + grain) * border_fade(u, v)
            write_rgba(image, x, y, body, 0.76)
    return image


def crown_texture():
    # Ragged upward billows with visible valleys so the upper layer breaks into
    # clusters instead of producing a flat cap.
    image = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    lobes = (
        (0.00, -0.33, 0.68, 0.32, 0.56),
        (-0.38, -0.02, 0.36, 0.40, 0.52),
        (-0.08, 0.25, 0.34, 0.42, 0.58),
        (0.24, 0.11, 0.34, 0.40, 0.54),
        (0.43, -0.16, 0.30, 0.32, 0.46),
        (0.00, -0.06, 0.58, 0.41, 0.56),
    )
    for y in range(SIZE):
        for x in range(SIZE):
            u = (x + 0.5 - SIZE / 2) / (SIZE / 2)
            v = -(y + 0.5 - SIZE / 2) / (SIZE / 2)
            wx = u + 0.055 * math.sin(v * 5.2 + 1.1)
            wy = v + 0.050 * math.cos(u * 5.6 - 0.7)
            field = -1.0
            for cx, cy, rx, ry, weight in lobes:
                d = ((wx - cx) / rx) ** 2 + ((wy - cy) / ry) ** 2
                field = max(field, weight * (1.0 - d))
            # The lower centre lobe keeps the billows connected while the
            # upper silhouette remains split into distinct crowns.
            grain = 0.08 * (hash01(x, y, 131) - 0.5) + 0.04 * math.sin(wx * 9.0 - wy * 4.0)
            body = smooth(0.08, 0.76, field + grain) * border_fade(u, -v)
            write_rgba(image, x, y, body, 0.74)
    return image


def wisp_texture():
    # Vertical S-curled wisp used for interior parallax instead of another
    # round blob. The ends taper to transparent and every border pixel is clear.
    image = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    curls = (
        (-0.15, -0.46, 0.25, 0.24, 0.35),
        (0.04, -0.18, 0.29, 0.30, 0.44),
        (0.20, 0.14, 0.26, 0.29, 0.42),
        (0.07, 0.45, 0.23, 0.25, 0.34),
    )
    for y in range(SIZE):
        for x in range(SIZE):
            u = (x + 0.5 - SIZE / 2) / (SIZE / 2)
            v = -(y + 0.5 - SIZE / 2) / (SIZE / 2)
            centerline = 0.15 * math.sin(v * 3.4 + 0.4) + 0.055 * math.sin(v * 6.2)
            width = 0.25 * (0.62 + 0.38 * math.cos(v * 2.4 + 0.2))
            body = 1.0 - abs(u - centerline) / max(0.08, width)
            body -= 0.18 * abs(v) ** 1.4
            for cx, cy, rx, ry, weight in curls:
                lobe = weight * (1.0 - ((u - cx) / rx) ** 2 - ((v - cy) / ry) ** 2)
                body = max(body, lobe)
            grain = 0.075 * (hash01(x, y, 173) - 0.5) + 0.03 * math.sin((u + v) * 16.0)
            body = smooth(0.05, 0.70, body + grain) * border_fade(u, v)
            write_rgba(image, x, y, body, 0.68)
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


fade = "(math.min(1, variable.particle_age * 6) * math.min(1, (1 - variable.particle_age / variable.particle_lifetime) * 2.2))"


def definitions():
    out = {}
    for color, rgb in TINTS.items():
        # Dense near-ground and body puffs. The short lifetime keeps the active
        # particle population bounded while overlapping ticks form a volume.
        out[f"smoke_cloud_{color}"] = particle(
            f"smoke_cloud_{color}", "bt_smoke_volume", rgb, 0.90, 0.42,
            0.66, 1.08, 0.16, 0.24, 0.18, 24, True,
        )
        # Interior parallax wisps. Used when the camera is close to or inside
        # smoke, keeping depth visible without adding an opaque screen layer.
        out[f"smoke_inner_{color}"] = particle(
            f"smoke_inner_{color}", "bt_smoke_wisp", rgb, 0.68, 0.23,
            0.50, 0.80, 0.06, 0.12, 0.30, 16, False,
        )
        # Raised crown clusters that billow upward and break the flat top line.
        out[f"smoke_edge_{color}"] = particle(
            f"smoke_edge_{color}", "bt_smoke_crown", rgb, 1.12, 0.48,
            0.48, 0.94, 0.24, 0.34, 0.08, 38, True,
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
    }
    for name, image in textures.items():
        validate_texture(image, name)
        image.save(root / "textures/particle" / name)
    for name, definition in definitions().items():
        write(root / f"particles/{name}.particle.json", json.dumps(definition, indent=2) + "\n")


if __name__ == "__main__":
    build()

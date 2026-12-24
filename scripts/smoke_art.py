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
    t = clamp01((x - edge0) / (edge1 - edge0))
    return t * t * (3.0 - 2.0 * t)


def volume_texture():
    # One soft, internally varied puff. RGB stays neutral white so the Bedrock
    # tint component can supply pack colors without introducing a colored halo.
    image = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    for y in range(SIZE):
        for x in range(SIZE):
            dx = (x + 0.5 - 16.0) / 14.8
            dy = (y + 0.5 - 16.0) / 14.8
            radius = math.hypot(dx, dy)
            angle = math.atan2(dy, dx)
            edge = 0.84 + 0.09 * math.sin(3.0 * angle + 0.6) + 0.055 * math.sin(5.0 * angle - 0.9)
            n = hash01(x, y, 71)
            grain = 0.88 + 0.12 * n + 0.055 * math.sin(dx * 9.0 + dy * 6.0)
            lobes = 0.0
            for cx, cy, weight in ((-0.32, -0.16, 0.42), (0.26, -0.23, 0.36), (0.08, 0.27, 0.40)):
                lobes = max(lobes, 1.0 - math.hypot(dx - cx, dy - cy) / 0.74)
            body = max(1.0 - radius / edge, lobes * 0.72) * grain
            alpha = smooth(0.03, 0.70, body)
            if alpha <= 0.025:
                continue
            rgb = int(224 + 31 * clamp01(body))
            a = int(218 * alpha)
            image.putpixel((x, y), (rgb, rgb, rgb, a))
    return image


def wisp_texture():
    image = Image.new("RGBA", (SIZE, SIZE), (0, 0, 0, 0))
    for y in range(SIZE):
        for x in range(SIZE):
            u = (x + 0.5 - 16.0) / 14.5
            v = (y + 0.5 - 16.0) / 14.5
            curl = 0.16 * math.sin(v * 7.0) + 0.08 * math.cos(u * 9.0 + v * 4.0)
            body = 1.0 - math.hypot(u * 1.08 + curl, v * 1.46) / 0.93
            streak = 0.05 * math.sin((u + v * 0.7) * 24.0)
            body += streak
            alpha = smooth(0.05, 0.58, body) * (0.58 + 0.42 * hash01(x, y, 173))
            alpha *= smooth(1.0, 0.15, math.hypot(u, v))
            if alpha <= 0.025:
                continue
            rgb = int(228 + 27 * clamp01(body))
            image.putpixel((x, y), (rgb, rgb, rgb, int(184 * alpha)))
    return image


def particle(name, texture, rgb, lifetime, alpha_expr, size_from, size_to, speed, accel, direction):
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
            "components": {
                "minecraft:emitter_rate_instant": {"num_particles": 1},
                "minecraft:emitter_lifetime_once": {"active_time": 0.05},
                "minecraft:particle_lifetime_expression": {"max_lifetime": lifetime},
                "minecraft:emitter_shape_point": {
                    "offset": [0, 0, 0],
                    "direction": direction,
                },
                "minecraft:particle_initial_speed": speed,
                "minecraft:particle_motion_dynamic": {"linear_acceleration": accel},
                "minecraft:particle_appearance_billboard": {
                    "size": [
                        f"{size_from} + {round(size_to - size_from, 3)} * (variable.particle_age / variable.particle_lifetime)",
                        f"{size_from} + {round(size_to - size_from, 3)} * (variable.particle_age / variable.particle_lifetime)",
                    ],
                    "facing_camera_mode": "lookat_xyz",
                    "uv": {
                        "texture_width": 32,
                        "texture_height": 32,
                        "uv": [0, 0],
                        "uv_size": [32, 32],
                    },
                },
                "minecraft:particle_appearance_tinting": {
                    "color": [rgb[0], rgb[1], rgb[2], alpha_expr],
                },
            },
        },
    }


def definitions():
    fade = "(math.min(1, variable.particle_age * 9) * math.min(1, (1 - variable.particle_age / variable.particle_lifetime) * 1.9))"
    out = {}
    for color, rgb in TINTS.items():
        # Surface and edge particles hug the true occupied faces. Interior
        # particles are intentionally sparse and translucent so a player who
        # enters the cloud sees depth, never an opaque screen-wide layer.
        out[f"smoke_cloud_{color}"] = particle(
            f"smoke_cloud_{color}", "bt_smoke_volume", rgb, 1.05,
            f"0.54 * {fade}", 0.84, 1.42, 0.055, [0, 0.075, 0], [0, 0.18, 0],
        )
        out[f"smoke_inner_{color}"] = particle(
            f"smoke_inner_{color}", "bt_smoke_volume", rgb, 0.78,
            f"0.24 * {fade}", 0.72, 1.12, 0.035, [0, 0.045, 0], [0, 0.10, 0],
        )
        out[f"smoke_edge_{color}"] = particle(
            f"smoke_edge_{color}", "bt_smoke_wisp", rgb, 0.96,
            f"0.42 * {fade}", 0.44, 0.78, 0.17, [0, 0.08, 0], [0, 0.62, 0],
        )
    return out


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8", newline="\n")


def build(root=ROOT):
    root = Path(root)
    (root / "textures/particle").mkdir(parents=True, exist_ok=True)
    (root / "particles").mkdir(parents=True, exist_ok=True)
    volume_texture().save(root / "textures/particle/bt_smoke_volume.png")
    wisp_texture().save(root / "textures/particle/bt_smoke_wisp.png")
    for name, definition in definitions().items():
        write(root / f"particles/{name}.particle.json", json.dumps(definition, indent=2) + "\n")


if __name__ == "__main__":
    build()


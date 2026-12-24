# SPDX-License-Identifier: GPL-3.0-only
"""Original pixel art and particles for flames burning on a block underside."""
from __future__ import annotations

from math import cos, hypot, sin, tau
from pathlib import Path
import json

from PIL import Image

from fire_art import film_frame, flame_frame

ROOT = Path(__file__).resolve().parents[1] / "resource_pack"
W, H, FRAMES = 32, 32, 16
FIRE = (
    (78, 17, 9),
    (126, 28, 10),
    (183, 47, 10),
    (229, 76, 12),
    (251, 116, 17),
    (255, 160, 31),
    (255, 202, 68),
    (255, 232, 126),
    (255, 249, 203),
    (255, 255, 235),
)


def clamp(x: float, lo: float = 0.0, hi: float = 1.0) -> float:
    return max(lo, min(hi, x))


def shade(heat: float, alpha: float) -> tuple[int, int, int, int]:
    index = min(len(FIRE) - 1, max(0, int(clamp(heat) * (len(FIRE) - 1) + 0.15)))
    return (*FIRE[index], int(clamp(alpha) * 255))


def drip_frame(frame: int) -> Image.Image:
    image = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    phase = tau * frame / FRAMES
    bulb_y = 22.6 + 0.85 * sin(phase)
    bulb_x = 15.5 + 0.65 * sin(phase + 0.7)
    bulb_rx = 2.55 + 0.22 * cos(phase * 2.0)
    bulb_ry = 3.15 + 0.35 * sin(phase + 0.8)
    for y in range(1, H - 2):
        tail_v = clamp((y - 2.0) / max(1.0, bulb_y - 2.0))
        center = 15.5 + (0.9 * sin(y * 0.42 - phase) + 0.35 * sin(y * 0.86 + phase)) * tail_v
        half = 0.72 + 1.15 * tail_v ** 1.6
        if 3 <= y <= bulb_y + 1.2:
            for x in range(2, W - 2):
                distance = abs(x - center)
                if distance < half:
                    lip = clamp((half - distance) / max(0.35, half), 0.0, 1.0)
                    heat = 0.38 + 0.42 * lip + 0.18 * tail_v
                    alpha = 0.70 + 0.30 * tail_v
                    image.putpixel((x, y), shade(heat, alpha))

    for y in range(15, 30):
        for x in range(7, 25):
            dx = (x - bulb_x) / bulb_rx
            dy = (y - bulb_y) / bulb_ry
            radius = hypot(dx, dy)
            if radius >= 1.0:
                continue
            lip = clamp(1.0 - radius)
            heat = 0.30 + 0.63 * lip ** 0.72 + 0.08 * sin((x + y) * 0.8 + phase)
            image.putpixel((x, y), shade(heat, 0.88 + 0.12 * lip))

    # Small separated embers reinforce the downward travel in each animation frame.
    for i in range(2):
        ex = int(round(15.5 + (4.0 + i) * sin(phase + i * 2.4)))
        ey = 9 + i * 9 + int(round(1.5 * cos(phase + i)))
        if 2 <= ex < W - 2 and 2 <= ey < H - 2:
            image.putpixel((ex, ey), shade(0.70 + 0.15 * i, 0.82))
    return image


def write_atlas(name: str, renderer) -> None:
    sheet = Image.new("RGBA", (W * FRAMES, H), (0, 0, 0, 0))
    for frame in range(FRAMES):
        sheet.paste(renderer(frame), (frame * W, 0))
    path = ROOT / f"textures/particle/{name}.png"
    path.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(path)


def flipbook(fps: int) -> dict:
    return {
        "texture_width": W * FRAMES,
        "texture_height": H,
        "flipbook": {
            "base_UV": [0, 0],
            "size_UV": [W, H],
            "step_UV": [W, 0],
            "frames_per_second": fps,
            "max_frame": FRAMES,
            "loop": True,
        },
    }


def write_effect(name: str, texture: str, components: dict) -> None:
    data = {
        "format_version": "1.10.0",
        "particle_effect": {
            "description": {
                "identifier": "bedrock_throw:" + name,
                "basic_render_parameters": {
                    "material": "particles_blend",
                    "texture": "textures/particle/" + texture,
                },
            },
            "components": components,
        },
    }
    path = ROOT / f"particles/{name}.particle.json"
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8", newline="\n")


def build() -> None:
    write_atlas("bt_ceiling_film", lambda frame: film_frame(frame, "ceiling"))
    write_atlas("bt_ceiling_tongue", lambda frame: flame_frame(frame, 2, hanging=True))
    write_atlas("bt_ceiling_drip", drip_frame)

    fraction = "variable.particle_age / variable.particle_lifetime"
    write_effect(
        "ceiling_film",
        "bt_ceiling_film",
        {
            "minecraft:emitter_rate_instant": {"num_particles": 1},
            "minecraft:emitter_lifetime_once": {"active_time": 0.05},
            "minecraft:particle_lifetime_expression": {"max_lifetime": 0.65},
            "minecraft:particle_appearance_billboard": {
                "size": [0.5, 0.5],
                "facing_camera_mode": "emitter_transform_xz",
                "uv": flipbook(18),
            },
            "minecraft:particle_appearance_tinting": {
                "color": [1, 1, 1, f"math.min(1, variable.particle_age * 18) * math.min(1, (1 - {fraction}) * 5)"]
            },
            "minecraft:emitter_shape_point": {"offset": [0, -0.018, 0], "direction": [0, 1, 0]},
        },
    )
    write_effect(
        "ceiling_tongue",
        "bt_ceiling_tongue",
        {
            "minecraft:emitter_rate_instant": {"num_particles": 1},
            "minecraft:emitter_lifetime_once": {"active_time": 0.05},
            "minecraft:particle_lifetime_expression": {"max_lifetime": 0.64},
            "minecraft:particle_appearance_billboard": {
                "size": [
                    "0.38 * (0.84 + variable.particle_random_2 * 0.32)",
                    0.22,
                ],
                "facing_camera_mode": "lookat_y",
                "uv": flipbook(24),
            },
            "minecraft:particle_appearance_tinting": {
                "color": [1, 1, 1, f"math.min(1, variable.particle_age * 20) * math.min(1, (1 - {fraction}) * 5)"]
            },
            "minecraft:emitter_shape_point": {"offset": [0, -0.215, 0], "direction": [0, -1, 0]},
        },
    )
    write_effect(
        "ceiling_drip",
        "bt_ceiling_drip",
        {
            "minecraft:emitter_rate_instant": {"num_particles": 1},
            "minecraft:emitter_lifetime_once": {"active_time": 0.05},
            "minecraft:particle_lifetime_expression": {"max_lifetime": 0.38},
            "minecraft:particle_appearance_billboard": {
                "size": [0.10, 0.19],
                "facing_camera_mode": "lookat_y",
                "uv": flipbook(26),
            },
            "minecraft:particle_appearance_tinting": {
                "color": [1, 1, 1, f"math.min(1, (1 - {fraction}) * 5)"]
            },
            "minecraft:emitter_shape_point": {"offset": [0, -0.095, 0], "direction": [0, -1, 0]},
            "minecraft:particle_initial_speed": 1.05,
            "minecraft:particle_motion_dynamic": {"linear_acceleration": [0, -10, 0]},
        },
    )


if __name__ == "__main__":
    build()

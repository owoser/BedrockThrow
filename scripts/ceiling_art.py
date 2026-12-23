# SPDX-License-Identifier: GPL-3.0-only
"""Original pixel art and particles for flames burning on a block underside."""
from __future__ import annotations

from math import atan2, cos, hypot, sin, tau
from pathlib import Path
import json

from PIL import Image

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


def grain(x: int, y: int, salt: int = 0) -> float:
    """Stable integer hash so every regeneration produces identical pixels."""
    value = (x * 374761393 + y * 668265263 + salt * 1274126177) & 0xFFFFFFFF
    value = ((value ^ (value >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((value ^ (value >> 16)) & 0xFF) / 255.0


def shade(heat: float, alpha: float) -> tuple[int, int, int, int]:
    index = min(len(FIRE) - 1, max(0, int(clamp(heat) * (len(FIRE) - 1) + 0.15)))
    return (*FIRE[index], int(clamp(alpha) * 255))


def film_frame(frame: int) -> Image.Image:
    image = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    phase = tau * frame / FRAMES
    void_angles = (phase + 0.4, -phase + 2.6, 2.0 * phase + 4.7)
    for y in range(1, H - 1):
        for x in range(1, W - 1):
            u = (x - 15.5) / 13.2
            v = (y - 15.5) / 13.2
            wx = u + 0.055 * sin(v * 7.1 + phase) + 0.018 * sin(v * 14.0 - phase * 2.0)
            wy = v + 0.055 * sin(u * 6.7 - phase + 0.8) + 0.018 * sin(u * 13.0 + phase * 2.0)
            radius = hypot(wx, wy)
            angle = atan2(wy, wx)
            lobes = (0.084 * sin(3.0 * angle + phase) + 0.048 * sin(5.0 * angle - phase * 2.0 + 1.35)
                     + 0.025 * sin(8.0 * angle + phase * 1.5))
            outer = 0.86 + lobes - 0.055 * (abs(u) ** 3 + abs(v) ** 3)
            if radius >= outer:
                continue

            # A moving network of torn openings keeps the membrane from reading as a disc.
            hole = False
            for i, hole_angle in enumerate(void_angles):
                distance = 0.39 + 0.045 * sin(phase + i * 1.7)
                hx, hy = cos(hole_angle) * distance, sin(hole_angle) * distance
                hr = 0.115 + 0.025 * sin(phase * 2.0 + i * 2.1)
                if hypot(wx - hx, wy - hy) < hr:
                    hole = True
                    break
            if hole:
                continue

            edge = clamp((outer - radius) / max(0.12, outer), 0.0, 1.0)
            veins = 0.0
            for i in range(4):
                target = (0.29 + 0.05 * sin(phase + i * 1.3)) * sin(
                    wx * (2.6 + i * 0.63) + phase * (1.0 if i % 2 == 0 else -1.0) + i * 1.9
                )
                veins = max(veins, max(0.0, 1.0 - abs(wy - target) / 0.060))
            for i in range(2):
                target = 0.24 * sin(wy * (3.4 + i * 0.8) - phase + i * 2.2 + 0.5)
                veins = max(veins, 0.72 * max(0.0, 1.0 - abs(wx - target) / 0.050))

            cells = 0.07 * sin(wx * 15.0 + phase * 2.0) * sin(wy * 13.0 - phase)
            noise = (grain(x, y, 7) - 0.5) * 0.07
            heat = 0.14 + 0.43 * edge ** 0.62 + 0.29 * veins + cells + noise
            if edge < 0.12 and ((x * 5 + y * 3 + frame * 3) % 19 == 0):
                heat = max(heat, 0.79)
            heat = clamp(heat)
            alpha = 0.42 + 0.48 * clamp(edge * 3.2)
            image.putpixel((x, y), shade(heat, alpha))
    return image


def tongue_frame(frame: int) -> Image.Image:
    image = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    phase = tau * frame / FRAMES
    roots = (7.3, 13.7, 20.1, 25.6)
    offsets = (0.3, 1.8, 3.2, 4.6)
    heights = (0.96, 0.82, 0.98, 0.76)
    widths = (3.25, 2.85, 3.55, 2.70)
    for y in range(0, H - 2):
        v = y / 28.0
        for x in range(1, W - 1):
            heat = 0.0
            alpha = 0.0

            # The top strip anchors every tongue to the burning film on the underside.
            cap = 2.35 + 1.05 * sin(x * 0.78 + phase * 1.15) + 0.55 * sin(x * 1.63 - phase + 0.7)
            if 3 <= x <= 28 and y <= cap:
                cap_edge = min(x - 2, 29 - x, max(0.15, cap - y + 0.7))
                h = 0.43 + 0.22 * clamp(cap_edge / 2.3) + 0.08 * sin(x * 1.7 + phase)
                if h > heat:
                    heat = h
                    alpha = 0.92

            for i, root in enumerate(roots):
                local_v = v / heights[i]
                if local_v > 1.0:
                    continue
                bend = (0.22 + 3.30 * local_v ** 1.28) * sin(
                    phase + local_v * 4.7 + offsets[i]
                ) + 0.42 * sin(phase * 2.0 + local_v * 7.3 + offsets[i] * 0.7)
                center = root + bend
                half = widths[i] * (1.0 - local_v) ** 0.64
                half *= 0.92 + 0.14 * sin(phase * 1.4 + offsets[i] + local_v * 3.2)
                half += 0.16
                distance = abs(x - center)
                if distance >= half:
                    continue
                lip = clamp((half - distance) / max(0.38, half), 0.0, 1.0)
                h = 0.28 + 0.57 * lip + 0.18 * (1.0 - local_v)
                if distance < half * 0.43:
                    h += 0.12 * (1.0 - local_v) + 0.05 * sin(local_v * 9.0 - phase + i)
                h += (grain(x, y, 19 + i) - 0.5) * 0.07
                if h > heat:
                    heat = h
                    alpha = 0.74 + 0.26 * lip

            # A few two-pixel sparks bridge the gaps without filling the negative space.
            if 8 <= y <= 25 and (x * 7 + y * 5 + frame * 3) % 47 == 0:
                heat = max(heat, 0.72)
                alpha = max(alpha, 0.86)

            if heat > 0.0:
                image.putpixel((x, y), shade(heat, alpha))
    return image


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
    write_atlas("bt_ceiling_film", film_frame)
    write_atlas("bt_ceiling_tongue", tongue_frame)
    write_atlas("bt_ceiling_drip", drip_frame)

    fraction = "variable.particle_age / variable.particle_lifetime"
    write_effect(
        "ceiling_film",
        "bt_ceiling_film",
        {
            "minecraft:emitter_rate_instant": {"num_particles": 1},
            "minecraft:emitter_lifetime_once": {"active_time": 0.05},
            "minecraft:particle_lifetime_expression": {"max_lifetime": 0.72},
            "minecraft:particle_appearance_billboard": {
                "size": [
                    "0.50 * (0.97 + variable.particle_random_2 * 0.06)",
                    "0.50 * (0.97 + variable.particle_random_2 * 0.06)",
                ],
                "facing_camera_mode": "emitter_transform_xz",
                "uv": flipbook(18),
            },
            "minecraft:particle_appearance_tinting": {
                "color": [1, 1, 1, f"math.min(1, variable.particle_age * 18) * math.min(1, (1 - {fraction}) * 5)"]
            },
            "minecraft:emitter_shape_point": {"offset": [0, -0.006, 0], "direction": [0, 1, 0]},
        },
    )
    write_effect(
        "ceiling_tongue",
        "bt_ceiling_tongue",
        {
            "minecraft:emitter_rate_instant": {"num_particles": 1},
            "minecraft:emitter_lifetime_once": {"active_time": 0.05},
            "minecraft:particle_lifetime_expression": {"max_lifetime": 0.58},
            "minecraft:particle_appearance_billboard": {
                "size": [
                    "0.34 * (0.88 + variable.particle_random_2 * 0.24)",
                    "0.29 * (0.92 + variable.particle_random_2 * 0.16)",
                ],
                "facing_camera_mode": "lookat_y",
                "uv": flipbook(24),
            },
            "minecraft:particle_appearance_tinting": {
                "color": [1, 1, 1, f"math.min(1, variable.particle_age * 20) * math.min(1, (1 - {fraction}) * 5)"]
            },
            "minecraft:emitter_shape_point": {"offset": [0, -0.275, 0], "direction": [0, -1, 0]},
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

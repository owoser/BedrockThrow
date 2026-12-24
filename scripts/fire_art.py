# SPDX-License-Identifier: GPL-3.0-only
"""Pixel fire shared by the ground, wall and underside renderers."""
from pathlib import Path
from math import sin, cos, tau
import json
from PIL import Image

ROOT = Path(__file__).resolve().parents[1] / "resource_pack"
PALETTE = ((157, 32, 9), (196, 45, 7), (227, 60, 6), (247, 83, 5),
           (255, 115, 6), (255, 148, 9), (255, 186, 16), (255, 218, 39),
           (255, 239, 96), (255, 249, 163))


def pixel(heat, opacity):
    band = max(0, min(9, int(10 * heat)))
    return (*PALETTE[band], int(255 * min(1, opacity)))


def film_frame(frame, surface):
    """One soft-edged patch. Neighbouring patches overlap on a staggered lattice."""
    image = Image.new("RGBA", (32, 32))
    phase = tau * frame / 16
    wall = surface == "wall"
    for row in range(32):
        z = (row - 15.5) / 16
        for col in range(32):
            x = (col - 15.5) / 16
            # Flow down vertical faces. On horizontal faces the crests curl across
            # the surface and sweep in the same direction as the upright flames.
            u, v = (z, x) if wall else (x, z)
            t = phase + (1.8 if surface == "ceiling" else 0)
            curl = .20 * sin(4*u - t + 1.5*v) + .09 * sin(8*u - 2*t - 3*v)
            if not wall:
                curl += .29*u
            ridge = 6.4 * (v + curl) + .75*sin(3*v + t) + (t if not wall else 0)
            roll = .5 + .5*cos(ridge + .42*sin(12*v + 5*u - 2*t))
            fleck = sin(15*u + 6*v - 3*t) * cos(9*v - 2*t)
            crest = .5 + .5*sin(3*u - 2*t + 1.9*v + .4*fleck)
            heat = .22 + .39*roll + .19*roll**3 + .18*(crest - .5) + .065*fleck
            # A soft torn perimeter stays inside the supported square. The wall
            # stream narrows and forks near the sides instead of making a stripe.
            wave = .075*sin(8*u + 7*v - t) + .056*fleck + .052*sin(5*v - 2*t)
            if wall:
                bend = .13*sin(4*z - t) + .065*sin(9*z - 2*t)
                edge = .85 - ((x - bend)**2 + .64*z*z)**.5 + wave + .14*(roll - .5)
            else:
                edge = .97 - (x*x + z*z)**.5 + wave
            edge = min(edge, 1 - max(abs(x), abs(z)))
            if edge < .005:
                continue
            opacity = min(1, edge * 5.0) * (.67 + .26*roll)
            if wall:
                opacity *= .45 + .55*roll
            image.putpixel((col, row), pixel(heat - .18*(1 - opacity), opacity))
    return image


def flame_frame(frame, variant=0, hanging=False):
    """A common, rippling foot separates into asymmetrical wind-swept tongues."""
    image = Image.new("RGBA", (32, 32))
    phase = tau * frame / 16 + variant * 2.17
    peaks = ((-.76, .42, .32), (-.41, .79, .36), (.01, .57, .38),
             (.29, .88, .34), (.67, .43, .31))
    for row in range(32):
        y = row / 32 if hanging else (31 - row) / 32
        for col in range(32):
            x = (col - 15.5) / 16
            ripple = .042*sin(13*x + phase - y*11) + .023*cos(23*x + y*22 - phase*2)
            foot = .195 + .065*sin(6*x - phase) + ripple - .105*abs(x)**4
            heat = .20 + .57*(1 - y / max(.01, foot)) if y < foot else 0
            for j, (root, height, width) in enumerate(peaks):
                wave = phase + 3.8*j
                top = height * (.87 + .19*sin(wave) + .06*cos(2*wave))
                if hanging:
                    top *= .68 if j != 1 else 1.04
                v = y / top
                if v >= 1:
                    continue
                lean = (.035 if hanging else .38) + .16*sin(wave - v*5) + .12*sin(phase - y*7)
                mid = root*(1 - .21*v) + v*lean
                edge = width*(1 - v)**.77 - abs(x - mid) + ripple*(.5 + v)
                if edge > 0:
                    heat = max(heat, .105 + .85*min(1, edge/width + .15)*(1 - v*.71))
            if heat > 0:
                opacity = min(1, (1 - abs(x))*4) * min(1, .61 + heat)
                if hanging:
                    opacity *= min(1, .18 + 7*y + .13*sin(7*x - phase))
                image.putpixel((col, row), pixel(heat, opacity))
    return image


def atlas(name, render):
    sheet = Image.new("RGBA", (512, 32))
    for frame in range(16):
        sheet.paste(render(frame), (frame*32, 0))
    sheet.save(ROOT / f"textures/particle/{name}.png")


def effect(name, tex, size, life, mode="lookat_y", offset=0, speed=0, gravity=0, count=1,
           color=None, animated=True, radius=0):
    uv = {"texture_width":512 if animated else 32,"texture_height":32}
    if animated:
        uv["flipbook"]={"base_UV":[0,0],"size_UV":[32,32],"step_UV":[32,0],
                        "frames_per_second": 23 if tex=="bt_fire" else 19,"max_frame":16,"loop":True}
    else:
        uv.update(uv=[0,0],uv_size=[32,32])
    life_fraction="variable.particle_age / variable.particle_lifetime"
    alpha=f"math.min(1, (1 - {life_fraction}) * 8)"
    parts={
        "minecraft:emitter_rate_instant":{"num_particles":count},
        "minecraft:emitter_lifetime_once":{"active_time":.05},
        "minecraft:particle_lifetime_expression":{"max_lifetime":life},
        "minecraft:particle_appearance_billboard":{"size":size,"facing_camera_mode":mode,"uv":uv},
        "minecraft:particle_appearance_tinting":{"color":[*(color or [1,1,1]),alpha]},
    }
    if radius:
        parts["minecraft:emitter_shape_sphere"]={"offset":[0,offset,0],"radius":radius,"direction":"outwards"}
    else:
        parts["minecraft:emitter_shape_point"]={"offset":[0,offset,0],"direction":[0,1,0]}
    if speed or gravity:
        parts["minecraft:particle_initial_speed"]=speed
        parts["minecraft:particle_motion_dynamic"]={"linear_acceleration":[0,gravity,0]}
    desc={"identifier":"bedrock_throw:"+name,"basic_render_parameters":
          {"material":"particles_blend","texture":"textures/particle/"+tex}}
    data={"format_version":"1.10.0","particle_effect":{"description":desc,"components":parts}}
    (ROOT/f"particles/{name}.particle.json").write_text(json.dumps(data,indent=2)+"\n",encoding="utf8",newline="\n")


def build():
    atlas("bt_fire", flame_frame)
    atlas("bt_fire_alt", lambda frame: flame_frame(frame, 1))
    atlas("bt_pool", lambda frame: film_frame(frame, "ground"))
    atlas("bt_runoff", lambda frame: film_frame(frame, "wall"))
    for name, tex, w, h in [("flame", "bt_fire", .64, .52), ("flame_alt", "bt_fire_alt", .61, .405),
                            ("flame_low", "bt_fire_alt", .57, .245)]:
        effect(name, tex, [f"{w} * (0.96 + variable.particle_random_2 * 0.08)", h], .61, offset=h)
    effect("pool", "bt_pool", [.5, .5], .65, "emitter_transform_xz", .012)
    effect("wall_x", "bt_runoff", [.5, .5], .65, "emitter_transform_yz", .48)
    effect("wall_z", "bt_runoff", [.5, .5], .65, "emitter_transform_xy", .48)
    effect("lick","bt_fire_alt",[.185,.34],.55,offset=.32)
    effect("tip","bt_fire",[.27,.55],.56,offset=.54)
    effect("soot","bt_soft",[.11,.14],1.08,"lookat_xyz",.05,.55,.33,1,[.15,.13,.12],False)
    effect("drip","bt_ceiling_drip",[.11,.16],.37,"lookat_y",.94,-1,-10)
    effect("splash","bt_fire_alt",[.12,.23],.34,"lookat_y",.2,2.9,-9,12,radius=.14)
    shard = Image.new("RGBA",(32,32))
    from PIL import ImageDraw
    draw = ImageDraw.Draw(shard)
    draw.polygon([(4,4),(22,9),(27,27),(11,18)],fill=(176,117,65,212))
    draw.line([(4,4),(22,9),(27,27)],fill=(255,228,163,240),width=3)
    shard.save(ROOT/"textures/particle/bt_shard.png")
    effect("shards","bt_shard",[.064,.08],.39,"lookat_xyz",.21,3.6,-13,10,animated=False,radius=.18)


if __name__=="__main__":
    build()

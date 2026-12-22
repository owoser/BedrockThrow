# SPDX-License-Identifier: GPL-3.0-only
"""Original pixel fire. Generate ground effects without touching shared smoke or hand assets."""
from pathlib import Path
from math import sin, cos, tau
import json
from PIL import Image

ROOT = Path(__file__).resolve().parents[1] / "resource_pack"
PALETTE = [(0,0,0,0), (181,48,13,185), (234,65,9,230), (255,107,10,249),
           (255,163,18,252), (255,211,44,255), (255,239,113,255), (255,250,200,255)]


def atlas(name, variant):
    sheet = Image.new("RGBA", (512,32))
    for frame in range(16):
        phase = tau * frame/16 + variant*2.17
        for row in range(32):
            y = (31-row)/32
            for col in range(32):
                x = (col-15.5)/16
                turbulence = .048*sin(x*18+phase*2-y*8) + .03*cos(x*31+y*22-phase*3)
                heat = 0
                if variant == 3:
                    # Vertical rivulets taper at the sides and overlap across voxel seams.
                    t = y*tau
                    for j, root in enumerate((-.55, -.12, .22, .57)):
                        u = x-root-.09*sin(t+phase+j*2)-.06*sin(t*3+phase*2+j)
                        w = .115+.09*cos(t+phase-j)+.06*cos(t*4-phase+j)
                        if j in (1,2): w+=.064
                        if abs(u) < w:
                            heat=max(heat,.19+.51*(w-abs(u))/.37+.14*cos(2*t-3*phase+j))
                elif variant == 2:
                    # Broken, scalloped surface with areas of transparent negative space.
                    z = 2*y-1
                    r = (x*x+z*z)**.5
                    e = .74-r+.13*sin(x*8+z*9+phase)+.09*cos(z*20-phase)+.08*cos(x*12-phase)
                    if e>0:
                        heat = .08+.20*sin(x*6+z*7+phase)**4 + e*.28
                else:
                    for j,(root,h,w) in enumerate([(-.66,.42,.26),(-.35,.72,.32),(.06,.86,.39),(.43,.58,.31),(.68,.33,.2)]):
                        wave = phase+j*3.8
                        top = h*(.83+.17*sin(wave)+.07*cos(wave*2))
                        v = y/top
                        if v>=1: continue
                        mid = root*(1-.22*v)+v*(.13*sin(wave-v*5)+.12*sin(phase-y*7))
                        width = w*(1-v)**.70*(1+.26*sin(phase*2-y*16+j))
                        edge = width-abs(x-mid)+turbulence*(.6+v)
                        if edge>0:
                            heat = max(heat, .13+.85*min(1,edge/w+.13)*(1-v*.79))
                    # Detached rising tongues.
                    for i in range(3):
                        v=(frame/16+.34*i+variant*.15)%1
                        if abs(x-(i-1)*.45-.09*sin(6*v+i))<.066*(1-v) and abs(y-(.36+.6*v))<.08*(1-v):
                            heat=max(heat,.42-v*.22)
                if heat:
                    color = PALETTE[min(7,1+int(heat*6.85))]
                    if variant==2: color=(*color[:3],128)
                    sheet.putpixel((frame*32+col,row),color)
    sheet.save(ROOT/f"textures/particle/{name}.png")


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
    for i,tex in enumerate(("bt_fire","bt_fire_alt","bt_pool","bt_runoff")):
        atlas(tex,i)
    for name,tex,w,h in [("flame","bt_fire",.49,.48),("flame_alt","bt_fire_alt",.47,.41),
                          ("flame_low","bt_fire_alt",.42,.265)]:
        effect(name,tex,[f"{w} * (0.91 + variable.particle_random_2 * 0.18)",h],.59,offset=h)
    effect("pool","bt_pool",[.66,.66],.59,"emitter_transform_xz",.012)
    effect("wall_x","bt_runoff",[.49,.52],.59,"emitter_transform_yz",.5)
    effect("wall_z","bt_runoff",[.49,.52],.59,"emitter_transform_xy",.5)
    effect("lick","bt_fire_alt",[.185,.34],.55,offset=.32)
    effect("tip","bt_fire",[.27,.55],.56,offset=.54)
    effect("soot","bt_soft",[.11,.14],1.08,"lookat_xyz",.05,.55,.33,1,[.15,.13,.12],False)
    effect("drip","bt_fire",[.065,.15],.37,"lookat_y",.94,-1,-10)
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

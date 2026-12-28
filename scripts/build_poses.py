# SPDX-License-Identifier: GPL-3.0-only
"""Build player pose overrides from the paired Blockbench export."""
import json
import build_items
import bottle
from pathlib import Path

root = Path(__file__).resolve().parents[1]
rp = root / 'resource_pack'
def read(path):
    return json.loads(path.read_text(encoding="utf8"))

def write(path, data):
    path.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf8", newline="\n")

clips = read(root / "assets/blockbench/m67_frag/player.animation.json")["animations"]
prefix = "animation.bedrock_throw."
match = "((v.bt_hand ?? 0.0) > 0.0 || q.is_item_name_any('slot.weapon.mainhand', 0, 'bedrock_throw:m67_frag', 'bedrock_throw:m18_smoke', 'bedrock_throw:m84_flash', 'bedrock_throw:molotov'))"
clock = "(v.bt_clock ?? 0.0)"
is_bottle = "((v.bt_hand ?? 0.0) == 2.0 || q.is_item_name_any('slot.weapon.mainhand', 0, 'bedrock_throw:molotov'))"
def blend(original, alternate):
    # Include the union of breakpoints so the other three props keep their exact trajectories.
    def sample(track,t):
        pairs=sorted((float(k),v) for k,v in track.items())
        if t<=pairs[0][0]:return pairs[0][1]
        for (a,x),(b,y) in zip(pairs,pairs[1:]):
            if t<=b:return [round(i+(j-i)*(t-a)/(b-a),4) for i,j in zip(x,y)]
        return pairs[-1][1]
    return {str(t):[f"{is_bottle} ? {a} : {b}" for a,b in zip(sample(alternate,t),sample(original,t))]
            for t in sorted(set(map(float,original))|set(map(float,alternate)))}

right = f"{match} || q.get_equipped_item_name(0,1) == '' || v.mainhand_map_or_photo"
left = (f"({match} && {clock} > 0 && {clock} < 1.42) || v.two_handed_map || "
        "(!q.item_is_charged && (v.offhand_map_or_photo || (v.item_use_normalized > 0 && v.item_use_normalized < 1)))")
visibility = [{"*":False}]
for side, condition in [("right",right),("left",left)]:
    for part in ("Arm","Sleeve"):
        visibility.append({side+part:condition})
write(rp/"render_controllers/player_arms.json",dict(format_version="1.8.0",render_controllers={
    "controller.render.player.first_person":dict(geometry="Geometry.default",materials=[{"*":"Material.default"}],
                                                textures=["Texture.default"],part_visibility=visibility)}))

def timeline(bones, time=clock):
    return dict(loop=True,animation_length=1.6,anim_time_update=time,bones=bones)

def offset(channel, base):
    return {time:[round(x+y,4) for x,y in zip(value,base)] for time,value in channel.items()}

arms=clips[prefix+"first_person_player"]["bones"]
arms["rightArm"]["position"]=offset(arms["rightArm"]["position"],[13.5,-10,12])
arms["rightArm"]["rotation"]=offset(arms["rightArm"]["rotation"],[95,-45,115])
for values in arms["rightArm"]["rotation"].values():
    for axis,delta in enumerate([7.5,7.5,-2.5]):
        values[axis]=f"{values[axis]} + v.is_using_vr * {delta}"
arms["leftArm"]["position"]=blend(arms["leftArm"]["position"],dict(bottle.first_hand()))
for frames in arms["leftArm"].values():
    for time,vec in frames.items():
        frames[time]=[f"{match} ? ({v}) : 0" for v in vec]
arms["rightItem"]=dict(position=[0,f"{match} ? -7 : q.get_default_bone_pivot('rightarm',1) - q.get_default_bone_pivot('rightitem',1) - 7",f"{match} ? 0 : -q.get_default_bone_pivot('rightitem',2)"])
first=clips[prefix+"first_person_item"]["bones"]
third=clips[prefix+"third_person_item"]["bones"]
animations={"animation.player.first_person.empty_hand":timeline(arms,f"{match} ? {clock} : 0.0")}
# The vanilla idle bob translates rightItem independently of the arm.
# Route it to the parent for all four items. Never add the displacement twice.
bob = "v.bob_animation * math.sin(q.life_time * 45.0) * 0.5"
animations["animation.player.first_person.breathing_bob"] = dict(loop=True,bones={
    "rightArm": {"position": [0, f"{match} ? {bob} : 0", 0]},
    "rightItem": {"position": [0, f"{match} ? 0 : {bob}", 0]},
})
owner_clock = "(v.bt_pose ?? 0.0)"
lever = first.pop("spoon")
assert third.pop("spoon") == lever
for pose in (first, third):
    pose["pull_ring"] = {"rotation": [0, 0, "(v.bt_ring_angle ?? 0.0)"]}
write(rp/"animations/item.animation.json",dict(format_version="1.8.0",animations={
    prefix+"lever":timeline({"spoon":lever}, "(v.bt_lever ?? 0.0)"),
    prefix+"hold_first":timeline(first,owner_clock),prefix+"hold_third":timeline(third,owner_clock)}))
# The parent attachment also vanishes when the player's hand opens.
hide=f"({match} && {clock} >= 1.12 && {clock} < 1.41) ? 0 : 1"
arms["rightItem"]["scale"]=[hide]*3
tp=clips[prefix+"third_person_player"]["bones"]
# Preserve offhand inventory while the left hand joins the action.
off=f"({match} && {clock} > 0.0 && {clock} < 1.42) ? 0 : 1"
arms["leftItem"]={"scale":[off]*3}
tp["leftItem"]={"scale":[off]*3}
tp["rightItem"]={"scale":[hide]*3}
original=read(root / "assets/blockbench/m67_frag/player.animation.json")["animations"][prefix+"third_person_player"]["bones"]
for side in ('leftArm','rightArm'):
    track=original[side]['rotation']
    alternate=dict(bottle.third_hand()) if side=='leftArm' else track
    channel=blend(track,alternate)
    held="(v.is_holding_right || (v.bt_hand ?? 0.0) > 0.0)" if side=="rightArm" else "v.is_holding_left"
    for vec in channel.values():
        vec[0]=f"({held} && !{is_bottle} ? -0.5 * this - 18 : 0) + ({match} ? ({vec[0]}) : 0)"
        for i in (1,2): vec[i]=f"{match} ? ({vec[i]}) : 0"
    tp[side]['rotation']=channel
# The public draw/stride channels are client-only. The authority relays power to observers.
# Add the same displacement to both hands during contact, never move rightItem alone.
draw="(v.bt_draw ?? 0.0)"
sway="(v.bt_sway ?? 0.0)"
lift="(v.bt_lift ?? 0.0)"
pull=f"((v.bt_power ?? 0.0) * math.clamp(({clock}-0.52)*7.69,0,1) * math.clamp((1.16-{clock})*10,0,1))"
puff="math.sin(math.clamp((v.bt_cancel ?? 0.0)*180,0,180))"
puff=f"({is_bottle} ? {puff} : 0)"
for side in ('rightArm','leftArm'):
    right_arm=side=='rightArm'
    moves=[f"{sway} - 1.6 * {pull} - 2.5 * {puff}" if right_arm else sway,
           f"{lift} - 8 * {draw} + 0.75 * {pull} + 1.9 * {puff}" if right_arm else f"{lift} - 3 * {draw} + 1.3 * {pull}",
           f"-0.85 * {pull} + 0.6 * {puff}" if right_arm else f"1.3 * {pull}"]
    for v in arms[side]['position'].values():
        for i,move in enumerate(moves):
            v[i]=f"({v[i]}) + ({match} ? ({move}) : 0)"
    for v in arms[side]['rotation'].values():
        turn=f"4.25 * {pull} - 9 * {draw}" if right_arm else f"-6 * {pull}"
        v[2]=f"({v[2]}) + ({match} ? ({turn}) : 0)"
    for v in tp[side]['rotation'].values():
        turn=f"-27 * {pull} + 22 * {draw} - 14 * {puff}" if right_arm else f"-16 * {pull}"
        v[0]=f"({v[0]}) + ({match} ? ({turn}) : 0)"
animations["animation.player.holding"]=timeline(tp,f"{match} ? {clock} : 0")
write(rp/"animations/hold.animation.json",dict(format_version="1.8.0",animations=animations))
attach=rp/"attachables/bedrock_throw_m67_frag.json"
data=read(attach)
desc=data["minecraft:attachable"]["description"]
desc["animations"]=dict(first=prefix+"hold_first",third=prefix+"hold_third",lever=prefix+"lever")
desc["scripts"]={"animate":[{"first":"c.is_first_person"},{"third":"!c.is_first_person"},"lever"]}
# A quick release skips the cooking phase. Replay the lever arc once before the hand opens.
desc["scripts"]["pre_animation"] = [
    "v.bt_pose = c.owning_entity->v.bt_clock ?? 0.0;",
    "v.bt_ring_angle = c.owning_entity->v.bt_ring ?? 0.0;",
    "v.bt_armed = v.bt_pose < 0.7 ? 0 : (v.bt_pose < 1.0 ? 1 : (v.bt_armed ?? 0));",
    "v.bt_lever = !v.bt_armed && v.bt_pose >= 1.0 && v.bt_pose < 1.12 ? 0.7 + (v.bt_pose - 1.0) * 1.65 : v.bt_pose;",
]
write(attach,data)

# The moving actor has no item binding and no detached parts.
geo = read(rp/"models/entity/bedrock_throw_m67_frag.geo.json")
model = geo["minecraft:geometry"][0]
model["description"]["identifier"] = "geometry.bedrock_throw.m67_flight"
model["bones"] = [b for b in model["bones"] if b["name"] not in {"safety_pin","pull_ring","spoon"}]
model["bones"][0].pop("binding",None)
model["bones"][1]["rotation"] = [0,0,55]
target = rp/"models/entity/bedrock_throw_m67_flight.geo.json"
target.write_text(json.dumps(geo,separators=(",",":"))+"\n",encoding="utf8",newline="\n")

# The item timeline is shared. Restore the additional tracks from the new base poses.
build_items.main()

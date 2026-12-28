# SPDX-License-Identifier: GPL-3.0-only
"""Check M67 source and exported packs without a running game."""
import json
from pathlib import Path

root = Path(__file__).resolve().parents[1]
rp, bp = root / "resource_pack", root / "behavior_pack"


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def geometry(name):
    data = read(rp / f"models/entity/bedrock_throw_{name}.geo.json")["minecraft:geometry"][0]
    assert data["description"]["identifier"] == "geometry.bedrock_throw." + name
    bones = {b["name"]: b for b in data["bones"]}
    assert len(bones) == len(data["bones"])
    assert all(b.get("parent", "bt_grip") in bones for b in bones.values())
    return bones


for pack in (rp, bp):
    for file in pack.rglob("*.json"):
        read(file)
behavior, resources = (read(p / "manifest.json") for p in (bp, rp))
version = resources["header"]["version"]
assert behavior["header"]["version"] == version
assert all(m["version"] == version for p in (behavior, resources) for m in p["modules"])
assert {"uuid": resources["header"]["uuid"], "version": version} in behavior["dependencies"]

held, flight = geometry("m67_frag"), geometry("m67_flight")
assert "item_slot_to_bone_name" in held["bt_grip"]["binding"]
assert "binding" not in flight["bt_grip"]
assert held.keys() - flight.keys() == {"safety_pin", "pull_ring", "spoon"}
assert flight["bt_shell"]["cubes"] == held["bt_shell"]["cubes"]
assert held["pull_ring"]["parent"] == "safety_pin"
assert held["spoon"]["pivot"][0] < 0 < held["safety_pin"]["pivot"][0]

entity = read(bp / "entities/m67_flight.json")["minecraft:entity"]
visual = read(rp / "entity/m67_flight.entity.json")["minecraft:client_entity"]["description"]
assert entity["description"]["identifier"] == visual["identifier"] == "bedrock_throw:m67_flight"
assert visual["geometry"]["default"] == "geometry.bedrock_throw.m67_flight"
assert not any(entity["components"]["minecraft:physics"].values())
assert "minecraft:timer" in entity["components"]
attach = read(rp / "attachables/bedrock_throw_m67_frag.json")["minecraft:attachable"]["description"]
assert attach["textures"] == visual["textures"]
assert (rp / (visual["textures"]["default"] + ".png")).is_file()
assert any("owning_entity->v.bt_clock" in s for s in attach["scripts"]["pre_animation"])

clips = read(rp / "animations/item.animation.json")["animations"]
source = root / "assets/blockbench/m67_frag"
model = read(source / "m67_frag.bbmodel")
assert model["model_identifier"] == "bedrock_throw.m67_frag"
assert {g["name"] for g in model["groups"]} == held.keys()
assert sum(len(b.get("cubes", [])) for b in held.values()) == len(model["elements"])
poses = read(source / "player.animation.json")["animations"]
for view in ("first", "third"):
    bones = clips[attach["animations"][view]]["bones"]
    original = poses["animation.bedrock_throw." + view + "_person_item"]["bones"]
    assert bones["bt_grip"] == original["bt_grip"]
    assert bones["safety_pin"] == original["safety_pin"]
    assert "bt_ring_angle" in bones["pull_ring"]["rotation"][2]
    assert [0, 0, 0] in bones["safety_pin"]["scale"].values()
    lever = clips[attach["animations"]["lever"]]["bones"]["spoon"]
    assert lever == original["spoon"]
    assert lever["rotation"]["0.84"][2] < 0 and lever["position"]["0.84"][1] > 0

player = read(rp / "animations/hold.animation.json")["animations"]
for clip in ("animation.player.first_person.empty_hand", "animation.player.holding"):
    assert "v.bt_hand" in player[clip]["anim_time_update"]
    assert "v.bt_hand" in player[clip]["bones"]["rightItem"]["scale"][0]
visibility = read(rp / "render_controllers/player_arms.json")["render_controllers"]["controller.render.player.first_person"]
assert any("v.bt_hand" in part.get("leftArm", "") for part in visibility["part_visibility"])
idle = player["animation.player.first_person.breathing_bob"]["bones"]
assert " ? 0 : " in idle["rightItem"]["position"][1]
assert " : 0" in idle["rightArm"]["position"][1]
print("PASS: pack versions, geometry, actor, attachments, grip, pin, lever and breathing")

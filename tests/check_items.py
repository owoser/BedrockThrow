# SPDX-License-Identifier: GPL-3.0-only
"""Verify exported icons, recipes and flight actors. Requires Pillow."""
import json
from pathlib import Path

from PIL import Image

root = Path(__file__).resolve().parents[1]
rp, bp = root / "resource_pack", root / "behavior_pack"


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def check_edges(icon):
    assert icon.getchannel("A").getextrema() == (0, 255)
    assert set(icon.getchannel("A").tobytes()) == {0, 255}
    pixels = icon.load()
    body = {(x, y) for x in range(64) for y in range(64) if pixels[x, y][3]}
    assert 900 < len(body) < 2500
    assert all(4 <= x < 60 and 4 <= y < 60 for x, y in body)
    # A diagonal single pixel can survive an eight-neighbour flood fill.
    pending = body.copy()
    connected = [pending.pop()]
    for x, y in connected:
        for pt in ((x-1, y), (x+1, y), (x, y-1), (x, y+1)):
            if pt in pending:
                connected.append(pt)
                pending.remove(pt)
    assert not pending, f"detached pixels: {pending}"
    edge = {(x+u, y+v) for x, y in body for u in (-1, 0, 1) for v in (-1, 0, 1)} - body
    for x, y in edge:
        near = [pixels[i, j] for i in range(x-1, x+2) for j in range(y-1, y+2) if (i, j) in body]
        assert pixels[x, y][:3] == tuple(sum(p[c] for p in near)//len(near) for c in range(3))


atlas = read(rp / "textures/item_texture.json")["texture_data"]
for name in ("m67_frag", "m18_smoke", "m84_flash", "molotov"):
    item = read(bp / f"items/{name}.json")["minecraft:item"]
    ident = "bedrock_throw:" + name
    recipe = read(bp / f"recipes/{name}.json")["minecraft:recipe_shapeless"]
    assert recipe["unlock"] == recipe["ingredients"][:1]
    assert item["description"]["identifier"] == recipe["result"]["item"] == ident
    tex = item["components"]["minecraft:icon"]["textures"]["default"]
    assert atlas[tex]["textures"] == "textures/items/bedrock_throw/" + name
    with Image.open(rp / (atlas[tex]["textures"] + ".png")) as icon:
        assert icon.size == (64, 64)
        if name != "m67_frag":
            check_edges(icon.convert("RGBA"))
    flight = name.split("_")[0] + "_flight"
    if name in ("m18_smoke", "m84_flash"):
        bb = read(root / "assets/blockbench" / name / f"{name}.bbmodel")
        source = {e["name"]: e["faces"] for e in bb["elements"]}
        layers = 7 if name == "m84_flash" else 5
        for model in (name, flight):
            geo = read(rp / f"models/entity/bedrock_throw_{model}.geo.json")["minecraft:geometry"][0]
            shell = next(b["cubes"] for b in geo["bones"] if b["name"] == "bt_shell")
            for i in range(0, layers * 5, 5):
                row = shell[i:i + 5]
                assert len(row) == 5, (model, i)
                for k, cube in enumerate(row):
                    # Narrower neighbours only occlude part of the ledge.
                    faces = source[f"bt_shell_{i + k}"]
                    for face, j in (("north", k - 1), ("south", k + 1)):
                        if j < 0 or j >= len(row) or row[j]["size"][0] < cube["size"][0]:
                            assert face in cube["uv"], (model, i, k, face)
                            assert faces[face]["texture"] is not None, (name, i, k, face)
    actor = read(bp / f"entities/{flight}.json")["minecraft:entity"]
    client = read(rp / f"entity/{flight}.entity.json")["minecraft:client_entity"]["description"]
    assert actor["description"]["identifier"] == client["identifier"] == "bedrock_throw:" + flight
    assert not any(actor["components"]["minecraft:physics"].values())
    assert actor["components"]["minecraft:timer"]["time"] > 10
    assert (rp / (client["textures"]["default"] + ".png")).is_file()
    model = read(rp / f"models/entity/bedrock_throw_{flight}.geo.json")["minecraft:geometry"][0]
    assert client["geometry"]["default"] == model["description"]["identifier"]
    assert all("binding" not in b and b["name"] not in ("safety_pin", "pull_ring", "spoon")
               for b in model["bones"])
    assert any(b.get("cubes") for b in model["bones"])
    print("PASS", name, "icon, recipe and flight model")

# The prop is part of the held asset only. The flying bottle retains the burning rag.
def bottle_bones(suffix):
    geo = read(rp / f"models/entity/bedrock_throw_molotov{suffix}.geo.json")
    return {b["name"]: b for b in geo["minecraft:geometry"][0]["bones"]}


hand, air = bottle_bones(""), bottle_bones("_flight")
materials = read(rp/"render_controllers/molotov.json")["render_controllers"]["controller.render.bedrock_throw.molotov"]["materials"]
slots = {k:v for entry in materials for k,v in entry.items()}
assert {k for k,v in slots.items() if v == "Material.light"} == {"fire_*","cinder_*","lighter_flame","lighter_spark"}
assert {k for k,v in slots.items() if v == "Material.glass"} == {"glass_body","wisp","after_smoke"}
tex = Image.open(rp/"textures/entity/bedrock_throw/molotov_default.png").convert("RGBA")
for path, kind in (("attachables/bedrock_throw_molotov.json","attachable"),("entity/molotov_flight.entity.json","client_entity")):
    assert read(rp/path)["minecraft:"+kind]["description"]["materials"]["light"] == "entity_emissive_alpha"
for name in ("fire_core","fire_gold","fire_outer","fire_tip","lighter_flame","lighter_spark","cinder_0"):
    for part in hand[name]["cubes"]:
        for face in part["uv"].values():
            x,y = face["uv"]
            w,h = face["uv_size"]
            alphas = set(tex.crop((x,y,x+w,y+h)).getchannel("A").tobytes())
            assert 0 < max(alphas) <= 80, (name,alphas)
            if name == "lighter_spark": assert 0 not in alphas
for strip, alpha in enumerate((16,32,60)):
    tile = tex.crop((strip*16,48,(strip+1)*16,64))
    assert set(tile.getchannel("A").tobytes()) == {0,alpha}
    # Nonzero RGB on a transparent emissive pixel leaves a bright rectangle in game.
    assert all(tile.getpixel((x,y)) == (0,0,0,0) for x in range(16) for y in range(16)
               if not tile.getpixel((x,y))[3])
assert tex.getpixel((56,24))[3] == 255  # liquid surface

lighter = read(root / "assets/blockbench/lighter/lighter.bbmodel")
lighter_names = {g["name"] for g in lighter["groups"]}
assert all(name.startswith("lighter_") for name in lighter_names)
assert set(hand)-set(air) == lighter_names | {"after_smoke"}
assert hand["after_smoke"]["parent"] == "rag_base"
assert "after_smoke" not in air
assert {"surface", "liquid", "wave_front", "wave_back", "ember", "fire_core", "fire_tip"} <= set(air)
assert air["surface"]["parent"] == "liquid"
assert hand["rag_inside"] == air["rag_inside"]
source = read(root / "assets/blockbench/molotov/molotov.bbmodel")
glass = [e for e in source["elements"] if e["name"].startswith("glass_body_")]
assert glass and all(e.get("render_order") == "in_front" for e in glass)
folds=hand["rag_inside"]["cubes"]
assert folds[0]["origin"][1]+folds[0]["size"][1] >= 13.6
assert folds[-1]["origin"][1] < 4.88
assert all(a["origin"][1] <= b["origin"][1]+b["size"][1] for a,b in zip(folds,folds[1:]))
assert hand["lighter_flame"]["parent"] == "lighter_wick"
tracks = read(rp/"animations/item.animation.json")["animations"]
views = read(root/"assets/blockbench/molotov/player.animation.json")["animations"]
for name in ("first", "third"):
    bones = tracks["animation.bedrock_throw.hold_"+name+".molotov"]["bones"]
    assert bones["lighter_root"]["scale"]["0.65"] == [0]*3
    assert bones["ember"]["scale"]["0.51"] == [1]*3
    assert bones["lighter_lid"]["rotation"]["0.145"][2] < -120
    assert bones["lighter_flame"]["scale"]["0.51"] == [0]*3
    loop = views["animation.bedrock_throw."+name+"_person_item_burn"]
    assert loop["loop"] and loop["animation_length"] == 2
    for flame in ("fire_core", "fire_gold", "fire_outer", "fire_tip"):
        animation = loop["bones"][flame]["rotation"]
        assert animation["0.0"] == animation["2.0"] and len(set(v[2] for v in animation.values())) > 20
for name, model in [("movement", hand), ("air", air)]:
    loop = tracks["animation.bedrock_throw.molotov."+name]
    assert loop["loop"] and "anim_time_update" not in loop and loop["bones"].keys() <= model.keys()
    assert "q.life_time" in loop["bones"]["fire_tip"]["rotation"][2]
sounds = read(rp/"sounds/sound_definitions.json")["sound_definitions"]
for name in ("open", "strike", "spark", "ignite", "close", "crackle"):
    path = sounds["bedrock_throw."+name]["sounds"][0]
    assert (rp/(path+".ogg")).read_bytes().startswith(b"OggS")
for lang in ("zh_CN", "en_US"):
    lines = (rp/f"texts/{lang}.lang").read_text(encoding="utf8").splitlines()
    death = dict(line.split("=",1) for line in lines if line.startswith("death.attack.bedrock_throw."))
    assert len(death) == 10
    for k,v in death.items():
        assert "%1" in v and ("%2" in v) == k.endswith(".player")
        if "frag" in k or k.endswith(".cook"):
            assert "M67" in v
print("PASS: independent lighter, flame loop, held and flight layers, cues and death messages")

for name in ("flame", "flame_low", "flame_alt", "pool", "tip", "wall_x", "wall_z",
             "lick", "splash", "shards", "drip", "soot"):
    effect = read(rp/f"particles/{name}.particle.json")["particle_effect"]
    desc = effect["description"]
    assert desc["identifier"] == "bedrock_throw:"+name
    render = desc["basic_render_parameters"]
    assert render["material"] == "particles_blend"
    uv = effect["components"]["minecraft:particle_appearance_billboard"]["uv"]
    with Image.open(rp/(render["texture"]+".png")) as tex:
        assert tex.size == (uv["texture_width"], uv["texture_height"])
        if name not in {"shards", "soot"}:
            assert uv["flipbook"]["max_frame"] == 16 and tex.size == (512, 32)
            frames = [tex.crop((x, 0, x+32, 32)) for x in range(0, 512, 32)]
            assert len({f.tobytes() for f in frames}) == 16
            assert all(f.getbbox() and f.getchannel("A").getextrema()[0] == 0 for f in frames)
for pack in (rp,bp):
    manifest=read(pack/"manifest.json")
    assert all(entry["version"] == manifest["header"]["version"] for entry in manifest["modules"])
print("PASS: 12 ground effects, 16 distinct frames per strip, resources and pack versions")

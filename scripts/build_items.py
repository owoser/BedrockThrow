# SPDX-License-Identifier: GPL-3.0-only
"""Create the three additional Bedrock item projects and matching pack assets.
Run after build_poses.py. The M67 engineering source is never overwritten.
"""
import base64
import bottle
from copy import deepcopy
import json
from pathlib import Path
import random
import uuid

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
RP, BP = ROOT/'resource_pack', ROOT/'behavior_pack'
BB = ROOT/'assets/blockbench'
MODEL = RP/'models/entity'
NAMES = {
    'm18_smoke': ('M18 烟雾弹', 'M18 Smoke Grenade'),
    'm84_flash': ('M84 闪光震撼弹', 'M84 Flashbang'),
    'molotov': ('燃烧瓶', 'Molotov Cocktail'),
}
SIDES = ['north', 'east', 'south', 'west', 'up', 'down']


def read(path):
    return json.loads(path.read_text(encoding='utf8'))


def save(path, obj, compact=False):
    path.parent.mkdir(exist_ok=True, parents=True)
    text = json.dumps(obj, ensure_ascii=False, indent=None if compact else 2,
                      separators=(',', ':') if compact else None)
    path.write_text(text+'\n', encoding='utf8', newline='\n')


def template(path, item, flight):
    return json.loads(path.read_text(encoding='utf8').replace('m67_frag', item).replace('m67_flight', flight))


def hotbar_icon(item):
    """Fit the opaque artwork. Remove detached specks and bleed RGB into the transparent gutter."""
    icon = Image.open(ROOT/f'assets/icons/{item}.png').convert('RGBA')
    icon.putalpha(icon.getchannel('A').point(lambda a: 255 if a >= 128 else 0))
    icon = icon.crop(icon.getbbox())
    icon.thumbnail((56,56), Image.Resampling.BOX, reducing_gap=None)
    size = 64
    atlas = Image.new('RGBA',(size,size))
    atlas.paste(icon, ((size-icon.width)//2, (size-icon.height)//2))
    pixels = atlas.load()
    def neighbours(x,y):
        for u in range(max(0,x-1),min(size,x+2)):
            for v in range(max(0,y-1),min(size,y+2)):
                if (u,v)!=(x,y):
                    yield u,v
    pending = {(x,y) for x in range(size) for y in range(size) if pixels[x,y][3]>=118}
    groups = []
    while pending:
        group = [pending.pop()]
        for x,y in group:
            for pos in neighbours(x,y):
                if pos in pending and (pos[0] == x or pos[1] == y):
                    pending.remove(pos)
                    group.append(pos)
        groups.append(group)
    if not groups:
        raise ValueError(f"{item} has no visible icon pixels")
    body = set(max(groups, key=len))
    # The silhouette uses edge-connected pixels. Diagonals only contribute to RGB bleed.
    # Sample neighbouring opaque pixels only, never the white source matte.
    for x in range(size):
        for y in range(size):
            if (x,y) in body:
                pixels[x,y] = (*pixels[x,y][:3],255)
            else:
                near = [pixels[p] for p in neighbours(x,y) if p in body]
                rgb = [sum(p[i] for p in near)//len(near) for i in range(3)] if near else [0,0,0]
                pixels[x,y] = (*rgb,0)
    return atlas


def texture(item):
    # Four shaded 16px patches on each row. Keep the shared pin hardware palette.
    im = Image.open(RP/'textures/entity/bedrock_throw/m67_frag_default.png').convert('RGBA')
    rng = random.Random(item)
    palette = {
        'm18_smoke': ['#696b43', '#595e36', '#81855a', '#464a32',
                      '#d5d47e', '#b9b35f', '#939463', '#41442b'],
        'm84_flash': ['#656970', '#484b54', '#909399', '#363940',
                      '#646870', '#555961', '#797c82', '#292a30'],
        'molotov': ['#965022', '#c36b1b', '#693913', '#5a3413',
                    '#bc945e', '#dbbd8c', '#6a4826', '#ffab38'],
    }[item]
    draw = ImageDraw.Draw(im)
    for slot, color in enumerate(palette):
        ox, oy = slot % 4 * 16, slot // 4 * 16
        rgb = bytes.fromhex(color[1:])
        for y in range(16):
            for x in range(16):
                shift = rng.randrange(-7, 8) + (9 if y == 0 else -10 if y == 15 else 0)
                if item == 'molotov' and slot in (4,5):
                    shift += (10 if (y+x//6)%4 == 0 else -12 if (y+x//6)%4 == 1 else 0)
                if item == 'molotov' and slot in (0, 3) and x in (2,3,13):
                    shift += 44
                alpha = 125 if item == 'molotov' and slot in (0,3) else 255
                im.putpixel((ox+x,oy+y),tuple(max(0,min(255,v+shift)) for v in rgb)+(alpha,))
        if item == 'm84_flash' and slot in (4,5):
            for x in (4,11):
                draw.ellipse((ox+x-3,oy+4,ox+x+3,oy+11), fill='#95989a')
                draw.ellipse((ox+x-3,oy+3,ox+x+3,oy+10), fill='#30313a')
                draw.ellipse((ox+x-2,oy+4,ox+x+2,oy+9), fill='#14161b')
    path = RP/f'textures/entity/bedrock_throw/{item}_default.png'
    if item=='molotov': bottle.paint(im,rng)
    im.save(path)
    hotbar_icon(item).save(RP/f'textures/items/bedrock_throw/{item}.png')
    return path


def cube(pos, size, slot, faces=SIDES, turn=0):
    data = dict(origin=pos, size=size, uv={})
    if turn:
        data.update(pivot=[round(a+b/2,4) for a,b in zip(pos,size)], rotation=[0,0,turn])
    for face in faces:
        data['uv'][face] = dict(uv=[slot%4*16,slot//4*16],uv_size=[16,16])
    return data


def course(cubes, y, height, width, slot, top=True, bottom=True):
    # Five strips make a closed stepped cylinder. No core or fully buried side faces.
    for i, factor in enumerate((.56,.86,1,.86,.56)):
        faces = ['east','west']
        # The widest middle strip overhangs both neighbours. Its two end
        # faces each have a visible ledge at both sides of the shell.
        if i<=2: faces.append('north')
        if i>=2: faces.append('south')
        if top: faces.append('up')
        if bottom: faces.append('down')
        w = round(width*factor,4)
        geom = cube([-w/2,y,round(width*(i-2.5)/5,4)], [w,height,width/5],slot,faces)
        if i != 2 and slot in (4,5):
            for f in geom['uv'].values():
                f['uv_size'][0]=8
        cubes.append(geom)


def geometry(item):
    geo = read(MODEL/'bedrock_throw_m67_frag.geo.json')
    model = geo['minecraft:geometry'][0]
    model['description']['identifier']='geometry.bedrock_throw.'+item
    bones = model['bones']
    shell = bones[1]['cubes'] = []
    if item=='m18_smoke':
        rings=[(-2,.55,7.65,2),(-1.45,8.1,7.3,0),(6.65,1.6,7.3,4),
               (8.25,1.25,7.3,0),(9.5,.6,7.65,2)]
        for j,(y,h,w,slot) in enumerate(rings):
            course(shell,y,h,w,slot,j==4 or w>rings[j+1][2],j==0 or w>rings[j-1][2])
        for x in (-1.86,1.56):
            for z in (-3.8,3.55):
                for y,h,s in [(-1.45,8.1,1),(6.65,1.6,5),(8.25,1.25,1)]:
                    shell.append(cube([x,y,z],[.3,h,.25],s,['north','south','east','west']))
    elif item=='m84_flash':
        y=-2.9
        for j,(h,w,slot) in enumerate(((.9,6.7,2),(2.6,6.15,4),(.65,6.6,2),
                                         (4.6,5.95,1),(.65,6.6,2),(2.6,6.15,4),(1,6.7,2))):
            course(shell,round(y,3),h,w,slot,j%2==0,j%2==0)
            y+=h
        for z in (-3.07,2.9):
            for x in (-1.5,-.55,.4,1.35):
                shell.append(cube([x,1.25,z],[.17,4.6,.17],0,['north','south','east','west']))
    else:
        bottle.model(bones,cube)
        return geo
    # Keep the validated hinge, pin and ring pivots; bend the lever to each canister.
    w=4.08 if item=='m18_smoke' else 3.66
    spoon=bones[4]['cubes']
    spoon[1:]=[cube([w-.97,10.95,-1.16],[.42,2.8,2.32],8,turn=-32),
               cube([w-.21,1.25,-1.16],[.42,10.1,2.32],8),
               cube([w+.2,1.6,-.84],[.06,9.48,1.68],9)]
    return geo


def project(item,geo,png):
    source = read(BB/'m67_frag/m67_frag.bbmodel')
    def uid(label):
        return str(uuid.uuid5(uuid.NAMESPACE_URL,'bedrock_throw/'+item+'/'+label))
    source.update(name='BedrockThrow '+item, model_identifier='bedrock_throw.'+item)
    source['textures'][0].update(name=png.name,uuid=uid('texture'),
        source='data:image/png;base64,'+base64.b64encode(png.read_bytes()).decode())
    source['outliner']=[]
    groups, elements, tree = [], [], {}
    for bone in geo['minecraft:geometry'][0]['bones']:
        name = bone['name']
        group=deepcopy(source['groups'][0])
        x,y,z=bone['pivot']
        rx,ry,rz=bone.get('rotation',[0,0,0])
        group.update(uuid=uid(name),name=name,origin=[-x,y,z],rotation=[-rx,-ry,rz],
                     bedrock_binding=bone.get('binding',''),color=len(groups)%8)
        groups.append(group)
        tree[name]=dict(uuid=uid(name),isOpen=False,children=[])
        parent=tree[bone['parent']]['children'] if 'parent' in bone else source['outliner']
        parent.append(tree[name])
        for i,c in enumerate(bone.get('cubes',[])):
            e=deepcopy(source['elements'][0])
            x,y,z=c['origin']
            w,h,d=c['size']
            px,py,pz=c.get('pivot',[0,0,0])
            e.update(name=name+'_'+str(i),uuid=uid(name+'/'+str(i)),origin=[-px,py,pz],
                     color=group['color'],to=[-x,y+h,z+d])
            e['from']=[-x-w,y,z]
            # In Blockbench, draw the transparent bottle after its opaque contents.
            if name == 'glass_body':
                e['render_order']='in_front'
            if 'rotation' in c:
                a,b,t=c['rotation']
                e['rotation']=[-a,-b,t]
            for face in SIDES:
                uv=c['uv'].get(face)
                if not uv:
                    e['faces'][face]=dict(uv=[0,0,0,0],texture=None)
                    continue
                u,v=uv['uv']
                du,dv=uv['uv_size']
                rect=[u,v,u+du,v+dv]
                if face in ('up','down'):rect=rect[2:]+rect[:2]
                e['faces'][face]=dict(uv=rect,texture=0)
            tree[name]['children'].append(e['uuid'])
            elements.append(e)
    source.update(elements=elements,groups=groups)
    clips=[]
    for clip in source['animations']:
        action=clip['name'].split('.')[-1]
        if item=='molotov' and action in ('cook_hold','pull_pin'):continue
        clip.update(uuid=uid(action),name=clip['name'].replace('m67_frag',item))
        tracks={}
        for track in clip['animators'].values():
            if track['name'] not in tree:continue
            for i,k in enumerate(track.get('keyframes', [])):
                k['uuid']=uid(action+track['name']+str(i))
            tracks[uid(track['name'])]=track
        clip['animators']=tracks
        clips.append(clip)
    if item=='molotov':
        ignite=deepcopy(clips[0])
        bottle.edit_clip(ignite,uid)
        clips.append(ignite)
        burn=deepcopy(clips[0])
        bottle.edit_clip(burn,uid,burn=True)
        clips.append(burn)
    if item=='lighter':
        ignite=deepcopy(clips[0])
        bottle.edit_clip(ignite,uid,True)
        clips=[ignite]
    source['animations']=clips
    save(BB/item/(item+'.bbmodel'),source,True)


def poses(item):
    data=read(BB/'m67_frag/player.animation.json')
    for view in ('first','third'):
        bones=data['animations']['animation.bedrock_throw.'+view+'_person_item']['bones']
        if item=='molotov':
            del bones['safety_pin'],bones['spoon']
            bones.update(bottle.action(view=='first'))
            bottle.pair(view,data['animations']['animation.bedrock_throw.'+view+'_person_player']['bones'],bones)
    if item=='molotov': bottle.holds(data)
    save(BB/item/'player.animation.json',data)
    return data


def export(item,atlas,animations):
    flight=item.split('_')[0]+'_flight'
    png=texture(item)
    geo=geometry(item)
    project(item,geo,png)
    save(MODEL/f'bedrock_throw_{item}.geo.json',geo,True)
    model=geo['minecraft:geometry'][0]
    model['description']['identifier']='geometry.bedrock_throw.'+flight
    model['bones']=[b for b in model['bones'] if b['name'] not in ('spoon','pull_ring','safety_pin')]
    if item=='molotov':
        independent=deepcopy(geo)
        lighter=independent['minecraft:geometry'][0]
        lighter['bones']=[b for b in lighter['bones'] if b['name'].startswith('lighter_')]
        del lighter['bones'][0]['parent']
        project('lighter',independent,png)
        bottle.emissive_texture(png)
        model['bones']=[b for b in model['bones'] if not b['name'].startswith('lighter_') and b['name']!='after_smoke']
    del model['bones'][0]['binding']
    model['bones'][1]['rotation']=[0,0,55]
    save(MODEL/f'bedrock_throw_{flight}.geo.json',geo,True)
    attach=template(RP/'attachables/bedrock_throw_m67_frag.json',item,flight)
    desc=attach['minecraft:attachable']['description']
    actor=template(RP/'entity/m67_flight.entity.json',item,flight)
    visual=actor['minecraft:client_entity']['description']
    if item=='molotov':
        save(RP/'render_controllers/molotov.json',dict(format_version='1.8.0',render_controllers={
            'controller.render.bedrock_throw.molotov':dict(geometry='Geometry.default',textures=['Texture.default'],
            materials=[{'*':'Material.default'},{'glass_body':'Material.glass'},{'wisp':'Material.glass'},{'after_smoke':'Material.glass'},
                       {'fire_*':'Material.light'},{'cinder_*':'Material.light'},
                       {'lighter_flame':'Material.light'},{'lighter_spark':'Material.light'}])}))
        del desc['animations']['lever']
        desc['scripts']['animate'].remove('lever')
        desc['scripts']['pre_animation']=desc['scripts']['pre_animation'][:1]
        bottle.configure(desc,visual,animations)
    source=poses(item)
    for key in ('first','third'):
        original=desc['animations'][key]
        name=original+'.'+item
        desc['animations'][key]=name
        track=deepcopy(animations[original])
        bones=deepcopy(source['animations']['animation.bedrock_throw.'+key+'_person_item']['bones'])
        if item!='molotov':
            del bones['spoon']
            bones['pull_ring']=track['bones']['pull_ring']
        track['bones']=bones
        animations[name]=track
    save(RP/f'attachables/bedrock_throw_{item}.json',attach)
    save(RP/f'entity/{flight}.entity.json',actor)
    save(BP/f'items/{item}.json',template(BP/'items/m67_frag.json',item,flight))
    entity=template(BP/'entities/m67_flight.json',item,flight)
    if item=='m18_smoke':
        entity['minecraft:entity']['components']['minecraft:timer']['time']=100
    save(BP/f'entities/{flight}.json',entity)
    atlas['texture_data']['bedrock_throw_'+item]=dict(textures='textures/items/bedrock_throw/'+item)


def main():
    atlas=read(RP/'textures/item_texture.json')
    clips=read(RP/'animations/item.animation.json')
    base=BP/'entities/m67_flight.json'
    physical=read(base)
    physical['minecraft:entity']['components']['minecraft:timer']['time']=12
    save(base,physical)
    for item in NAMES:export(item,atlas,clips['animations'])
    save(RP/'textures/item_texture.json',atlas)
    save(RP/'animations/item.animation.json',clips)
    for i,lang in enumerate(('zh_CN','en_US')):
        file=RP/f'texts/{lang}.lang'
        lines=[v for v in file.read_text(encoding='utf8').splitlines() if ':m67_' in v]
        for item,names in NAMES.items():
            lines.extend([f'item.bedrock_throw:{item}.name={names[i]}',
                          f'entity.bedrock_throw:{item.split("_")[0]}_flight.name={names[i]}'])
        lines.extend('death.attack.bedrock_throw.'+key+'='+text[i] for key,text in bottle.MESSAGES.items())
        file.write_text('\n'.join(lines)+'\n',encoding='utf8',newline='\n')
    for item,ingredients in dict(m67_frag=['iron_ingot','gunpowder','flint'],
        m18_smoke=['iron_ingot','campfire','white_dye'],m84_flash=['iron_ingot','glowstone_dust','redstone'],
        molotov=['glass_bottle','coal','string']).items():
        recipe=dict(description=dict(identifier='bedrock_throw:'+item),tags=['crafting_table'],
                    unlock=[dict(item='minecraft:'+ingredients[0])],
                    ingredients=[dict(item='minecraft:'+k) for k in ingredients],
                    result=dict(item='bedrock_throw:'+item,count=1))
        save(BP/f'recipes/{item}.json',{'format_version':'1.20.10','minecraft:recipe_shapeless':recipe})


if __name__=='__main__':
    main()

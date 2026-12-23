# SPDX-License-Identifier: GPL-3.0-only
"""Bottle, fuel and lighter share the native item transform."""
MESSAGES = {
    "frag": ("%1 被 M67 破片手榴弹炸死了", "%1 was blown up by an M67 Frag Grenade"),
    "frag.self": ("%1 被自己的 M67 破片手榴弹炸死了", "%1 blew themselves up with an M67 Frag Grenade"),
    "frag.player": ("%1 被 %2 投出的 M67 破片手榴弹炸死了", "%1 was blown up by %2's M67 Frag Grenade"),
    "cook": ("%1 没能及时扔出 M67 破片手榴弹", "%1 held on to an M67 Frag Grenade too long"),
    "burn": ("%1 被燃烧瓶烧死了", "%1 burned to death in a Molotov fire"),
    "burn.self": ("%1 被自己的燃烧瓶烧死了", "%1 burned to death in their own Molotov fire"),
    "burn.player": ("%1 被 %2 投出的燃烧瓶烧死了", "%1 burned to death in %2's Molotov fire"),
    "impact": ("%1 被燃烧瓶砸死了", "%1 was struck down by a Molotov Cocktail"),
    "impact.self": ("%1 被自己的燃烧瓶砸死了", "%1 was struck down by their own Molotov Cocktail"),
    "impact.player": ("%1 被 %2 投出的燃烧瓶砸死了", "%1 was struck down by %2's Molotov Cocktail"),
}


def paint(im, rng):
    import math
    for slot, color in enumerate([(115,80,48,65),(197,81,9,255),(61,40,25,245),(104,73,53,110),
                                  (121,72,41,255),(218,176,115,255),(63,40,28,255),(255,184,52,255),
                                  (49,54,62,255),(130,143,150,255),(219,209,178,255),(24,26,32,255),
                                  (255,244,157,255),(255,163,26,255),(252,79,8,225),(134,126,115,90)]):
        for y in range(16):
            for x in range(16):
                r,g,b,a = color
                shade = rng.randint(-6,6)
                if slot in (0,3):
                    if x in (0,15) or y == 15: a=160
                    if (x==2 and y not in (0,9,10,15)) or (x==3 and 2<=y<=5) or (x==13 and y<9):
                        r,g,b,a=255,231,184,158
                elif slot==1:
                    shade += 30-y*3+(18 if x in (2,13) else 0)
                elif slot in (8,9,10,11):
                    shade += 22 if x==1 or y==0 else -18 if x==15 or y==15 else 0
                elif slot in (4,5):
                    shade += 10 if (x//4+y)%4==0 else -6
                elif slot>=12:
                    center=7.5+round(math.sin((y+slot)*.51)*1.45)
                    if abs(x-center)>max(.55,6.6-(15-y)*.39) or (y<5 and x==7): a=0
                    if a and slot==14 and y>6 and abs(x-8)<3: r,g,b,a=255,188,44,242
                im.putpixel((slot%4*16+x,slot//4*16+y),tuple(max(0,min(255,v+shade)) for v in (r,g,b))+(a,))


def model(bones, cube):
    del bones[2:]
    shell = bones[1]['cubes']
    def bone(name,parent,pivot,*parts):
        bones.append(dict(name=name,parent=parent,pivot=pivot,cubes=list(parts)))
    sides=['north','south','east','west']
    for y,h,w,s in [(-3,.55,5.9,2),(-2.45,9.85,5.8,0),(7.4,.8,5,3),
                    (8.2,.65,3.9,3),(8.85,4.3,2.35,3),(13.15,.65,2.85,2)]:
        shell.append(cube([-w/2,y,-w/2],[w,h,w],s,sides if s==0 else sides+['up','down']))
    glass=shell[1:5]
    del shell[1:5]
    for y,h,w,s in [(-.55,.42,5.93,4),(-.13,1.52,6,5),(1.39,.38,5.93,4)]:
        shell.append(cube([-w/2,y,-w/2],[w,h,w],s,sides))
    shell.extend([cube([1.32,.1,-3.35],[1.33,1.15,.48],6,turn=14),
                  cube([2,.66,-3.19],[.62,1.4,.35],4,turn=20)])
    bone('liquid','bt_shell',[0,4.06,0],cube([-2.69,-2.44,-2.69],[5.38,6.50,5.38],1))
    # Tilt only the overlapping upper layer. Leave room for both axes.
    bone('surface','liquid',[0,4.84,0],cube([-2.57,3.36,-2.57],[5.14,1.54,5.14],1,sides),
         cube([-2.58,4.88,-2.58],[5.16,.14,5.16],7,sides+['up']))
    for z,n in [(-2.4,'front'),(2.4,'back')]:
        bone('wave_'+n,'surface',[0,4.98,z],cube([-2.39,4.94,z-.11],[4.78,.20,.22],7))
    bone('rag_base','bt_shell',[0,13.5,0],cube([-.91,13.6,-.8],[1.82,.96,1.6],5,turn=9),
         cube([-2.86,13.8,-.55],[2.68,.68,1.1],5,turn=-12),cube([-3.34,13.51,-.48],[1,.8,.96],4,turn=23))
    # Interior folds stay fixed to the neck. Only the exposed tail responds to wind.
    # The last fold extends just below the moving surface, with no hidden core.
    bone('rag_inside','bt_shell',[0,13.5,0],
         cube([-.60,9.03,-.44],[1.17,4.71,.88],5,sides,turn=3),
         cube([-.33,6.56,-.40],[.98,2.73,.80],5,sides,turn=9),
         cube([-.04,4.52,-.36],[.84,2.29,.72],4,sides,turn=-7))
    bone('rag_tail','rag_base',[.4,14,0],cube([.3,13.29,-.56],[2.35,.62,1.12],4,turn=-24),
         cube([2.16,10.52,-.53],[.8,3.22,1.06],5,turn=-16),cube([2.72,11.43,-.37],[.69,2.1,.74],4,turn=-31))
    def cards(name,parent,xyz,w,h,slot):
        x,y,z=xyz
        bone(name,parent,xyz,cube([x-w/2,y,z-.016],[w,h,.032],slot,['north','south']),
             cube([x-.016,y,z-w/2],[.032,h,w],slot,['east','west']))
    base=[-2.8,13.87,0]
    bone('ember','rag_base',base)
    cards('fire_outer','ember',base,4.45,5.35,14)
    cards('fire_gold','ember',[-2.75,13.83,-.32],3.25,4.18,13)
    cards('fire_core','ember',[-2.75,13.84,-.56],2.3,3.1,12)
    cards('fire_tip','ember',[-1.97,14.39,.36],1.65,3.4,13)
    cards('wisp','ember',[-2.6,18,.1],1.4,1.72,15)
    for i in range(2):
        bone('cinder_'+str(i),'ember',base,cube([-2.9,15.84,.2],[.21,.29,.2],12))
    cards('after_smoke','rag_base',[-2.6,14,.1],1.5,1.7,15)
    bone('glass_body','bt_shell',[0,5,0],*glass)
    bone('lighter_root','bt_grip',[0,0,0])
    bone('lighter_body','lighter_root',[0,0,0],cube([-1.54,-2,-.75],[3.08,3.78,1.5],8),
         cube([-1.49,-2.09,-.71],[2.98,.22,1.42],9),cube([-1.55,1.51,-.76],[3.1,.23,1.52],9),
         cube([-.56,.05,-.79],[1.12,.88,.09],10,turn=45),cube([-.23,.33,-.85],[.46,.43,.08],8,turn=45))
    bone('lighter_hinge','lighter_root',[-1.6,1.78,0],cube([-1.84,1.49,-.58],[.47,.61,1.16],10))
    bone('lighter_lid','lighter_root',[-1.6,1.78,0],cube([-1.55,1.78,-.77],[3.1,1.66,1.54],8),
         cube([-1.48,3.44,-.71],[2.96,.17,1.42],9),cube([-1.56,1.81,-.78],[3.12,.15,1.56],10))
    holes=[cube([x,y,-.59],[.24,.23,.1],11) for x in (-1,-.46,.08) for y in (2.08,2.57)]
    bone('lighter_guard','lighter_root',[0,1.78,0],cube([-1.32,1.78,-.54],[1.93,1.31,1.08],9),*holes)
    bone('lighter_wheel','lighter_root',[.98,2.41,0],cube([.51,1.94,-.48],[.94,.94,.96],11,turn=19),
         cube([.61,2.04,-.51],[.74,.74,1.02],9,turn=-21),cube([.84,2.27,-.56],[.28,.28,1.12],10))
    bone('lighter_wick','lighter_root',[-.3,3.16,0],cube([-.49,3.08,-.22],[.38,.25,.44],6))
    cards('lighter_flame','lighter_wick',[-.3,3.23,0],1.26,1.88,12)
    # The amber liquid surface shares the old spark tile. Sample a solid
    # patch of the emissive gold flame instead so the fuel stays opaque.
    sparks = [cube([x,y,-.33],[.16,.47,.14],13,turn=a)
              for x,y,a in [(.6,3.28,15),(.16,3.65,36),(1.22,3.37,-28)]]
    for spark in sparks:
        for face in spark['uv'].values():
            face.update(uv=[22,59],uv_size=[3,3])
    bone('lighter_spark','lighter_root',[.6,2.9,0],*sparks)


def emissive_texture(path):
    # Encode only after embedding the ordinary preview PNG in both editor projects.
    # With USE_EMISSIVE and ALPHA_TEST, zero is cut out and lower nonzero
    # alpha emits more light. Do not touch glass, smoke or the liquid highlight.
    from PIL import Image
    img = Image.open(path).convert('RGBA')
    for x in range(48):
        for y in range(48,64):
            r,g,b,a = img.getpixel((x,y))
            if a:
                img.putpixel((x,y),(r,g,b,(16,32,60)[x//16]))
            else:
                img.putpixel((x,y),(0,0,0,0))
    img.save(path)


def key(pairs):
    return {str(t):v for t,v in pairs}


def scale(*pairs):
    return key((t,[v]*3) for t,v in pairs)


def action(first):
    sign = -1 if first else 1
    points=[(0,17,-8,-3),(.08,13,2,-3),(.15,10,6,-2),(.22,8,8,-1),
            (.27,5.8,9,-.6),(.32,3.32,9.58,0),(.39,3.32,9.58,0),
            (.46,6.7,8,-1),(.54,11,4,-2),(.61,16,-4,-3),(.65,18,-9,-4)]
    return {
        'lighter_root':dict(position=key((t,[x*sign,y,z]) for t,x,y,z in points),
            rotation=key((t,[0,0 if first else 180,sign*v]) for t,v in [(0,-15),(.17,-8),(.32,0),(.39,0),(.55,-12),(.65,-20)]),
            scale=scale((0,0),(.025,0),(.06,1),(.58,1),(.635,0),(.65,0))),
        'lighter_lid':dict(rotation=key((t,[0,0,a]) for t,a in [(0,0),(.09,0),(.145,-153),(.175,-134),(.20,-139),(.505,-139),(.55,0)])),
        'lighter_wheel':dict(rotation=key((t,[0,0,a]) for t,a in [(0,0),(.18,0),(.224,-135)])),
        'lighter_flame':dict(scale=scale((0,0),(.241,0),(.27,1.16),(.31,.91),(.365,1.11),(.47,.91),(.51,0))),
        'lighter_spark':dict(scale=scale((0,0),(.2,0),(.218,1.2),(.26,0))),
        'rag_base':dict(rotation=[0,0 if first else 180,0]),
        'ember':dict(scale=scale((0,0),(.34,0),(.376,.34),(.444,1.18),(.51,1),(1.12,1),(1.13,0))),
    }

def motion(flight=False):
    # Life time advances even when the hand pose is paused at full charge.
    x = '0' if flight else '(v.bt_side ?? 0.0)'
    z = '0' if flight else '(v.bt_forward ?? 0.0)'
    wind = '17' if flight else f'({x} * 1.4 + 11.0 + 8 * math.sin(q.life_time * 152) + 4 * math.sin(q.life_time * 287))'
    tilt = '0' if flight else 'math.sin(math.clamp((v.bt_pose ?? 0.0) * 280,0,180))'
    bones = {
        'surface':dict(rotation=[f'1.2 * {z}',0,f'math.clamp(1.2 * ({x} - 6 * {tilt}),-8.4,8.4)']),
        'rag_tail':dict(rotation=[f'{z} * 1.6',0,f'{wind} + 3 * math.sin(q.life_time * 470)']),
        'wisp':dict(position=['0.32 * math.sin(q.life_time * 260)','1.6 + 1.2 * math.sin(q.life_time * 210)',0],
                    scale='0.57 + 0.4 * math.sin(q.life_time * 210 + 80)'),
    }
    for i,name in enumerate(('fire_outer','fire_gold','fire_core','fire_tip')):
        a=f'math.sin(q.life_time * {680+i*113} + {i*70})'
        b=f'math.sin(q.life_time * {1150+i*73} + {i*29})'
        bones[name]=dict(rotation=[f'5 * {b}',0,f'{wind} + {7+i*2} * {a} + 4 * {b}'],
                         scale=[f'1 + 0.12 * {b}',f'1 + 0.16 * {a} + 0.075 * {b}',1])
    for i in range(2):
        u=f'math.mod(q.life_time * {1.6+i*.35} + {i*.42},1)'
        bones['cinder_'+str(i)]=dict(position=[f'1.1 * math.sin({u} * 260)',f'5 * {u}',0],
                                    scale=f'math.sin(180 * {u})')
        if not flight:
            bones['wave_'+('back' if i else 'front')]=dict(
                position=[0,f'0.05 + 0.0168 * math.abs({x} + {z}) * math.sin(q.life_time * 650 + {i*180})',0],
                rotation=[0,0,f'{.36 if i else -.36} * {x}'])
    return dict(loop=True,bones=bones)


def configure(desc,visual,animations):
    for d,flight in ((desc,False),(visual,True)):
        d['materials']={'default':'entity_alphatest','glass':'entity_alphablend','light':'entity_emissive_alpha'}
        d['render_controllers']=['controller.render.bedrock_throw.molotov']
        name='animation.bedrock_throw.molotov.'+('air' if flight else 'movement')
        d.setdefault('animations',{})['flicker']=name
        d['scripts'].setdefault('animate',[]).append('flicker')
        animations[name]=motion(flight)
    desc['scripts']['pre_animation'] += [
        'v.bt_side = c.owning_entity->v.bt_wave_x ?? 0.0;',
        'v.bt_forward = c.owning_entity->v.bt_wave_z ?? 0.0;',
        'v.bt_extinguish = c.owning_entity->v.bt_cancel ?? 0.0;']
    # Negative phase closes an unlit lighter without playing the ignition track.
    bones=animations[desc['animations']['flicker']]['bones']
    for n in ('lighter_flame','lighter_spark'):
        bones[n]=dict(scale='(v.bt_extinguish ?? 0.0) ? 0 : 1')
    phase='(v.bt_extinguish ?? 0.0)'
    bones['ember']=dict(rotation=[0,0,f'46 * math.clamp({phase} * 3,0,1)'],
                       scale=f'{phase} < 0 ? 0 : math.clamp(1.24 - {phase} * 2.1,0,1)')
    bones['after_smoke']=dict(position=[f'2 * {phase}',f'4 * {phase}',0],
        scale=f'math.sin(math.clamp(({phase} - 0.23) * 240,0,180))')
    # Hide the ordinary wisp during the separate puff.
    bones['wisp']['scale']=f'({phase} <= 0 ? 0.57 + 0.4 * math.sin(q.life_time * 210 + 80) : 0)'
    bones['rag_tail']['rotation'][2]+=f' + 27 * math.sin(math.clamp({phase} * 180,0,180))'


def edit_clip(clip, uid, isolated=False, burn=False):
    tracks={}
    for name,channels in (burn_loop() if burn else action(True)).items():
        if isolated and (not name.startswith('lighter_') or name=='lighter_root'): continue
        frames=[]
        for channel,values in channels.items():
            if not isinstance(values,dict): values={'0':values}
            for time,xyz in values.items():
                v=xyz.copy()
                if channel in ('rotation','position'): v[0]*=-1
                if channel=='rotation': v[1]*=-1
                frames.append(dict(channel=channel,time=float(time),uuid=uid(('burn/' if burn else 'ignite/')+name+channel+time),
                                   color=-1,interpolation='linear',data_points=[dict(zip('xyz',map(str,v)))]))
        tracks[uid(name)]=dict(name=name,type='bone',keyframes=frames)
    if burn:
        clip.update(name='animation.bedrock_throw.molotov.burn_hold',uuid=uid('burn'),length=2,
                    loop='loop',selected=False,animators=tracks)
        return
    clip.update(name='animation.bedrock_throw.'+('lighter' if isolated else 'molotov')+'.ignite',
                uuid=uid('ignite'),length=.65,loop='hold',selected=False,animators=tracks)

# Blockbench paired preview samples. Each third-person prop position is the
# left palm transformed to right grip space, blending to the wick for contact.
FIRST_HAND = [
    [0,[-15,-22,10]],
    [0.025,[-6.919,-16.904,11.465]],
    [0.06,[-7.179,-14.736,11.656]],
    [0.08,[-7.324,-13.495,11.768]],
    [0.1,[-7.586,-12.746,11.938]],
    [0.12,[-7.95,-11.974,12.082]],
    [0.15,[-8.488,-10.801,12.301]],
    [0.17,[-8.872,-10.334,12.398]],
    [0.22,[-9.819,-9.132,12.645]],
    [0.23,[-10.025,-8.853,12.762]],
    [0.27,[-9.418,-8.194,13.226]],
    [0.3,[-8.863,-7.801,13.663]],
    [0.31,[-8.677,-7.669,13.808]],
    [0.32,[-8.401,-7.602,13.972]],
    [0.39,[-7.765,-8.048,14.099]],
    [0.42,[-7.961,-8.78,13.691]],
    [0.44,[-7.813,-9.076,13.124]],
    [0.45,[-7.738,-9.222,12.842]],
    [0.46,[-7.661,-9.367,12.559]],
    [0.5,[-7.259,-10.509,11.431]],
    [0.54,[-7.661,-10.553,10.38]],
    [0.56,[-7.497,-11.733,9.99]],
    [0.58,[-7.333,-12.913,9.601]],
    [0.61,[-7.087,-14.683,9.016]],
    [0.635,[-6.547,-16.183,8.494]],
    [0.65,[-18,-22,10]],
]
THIRD_HAND = [
    [0,[-2.96,0.24,0],[26.545,-2.162,7.217]],
    [0.025,[-4.08,2.91,0],[26.604,-0.521,5.51]],
    [0.06,[-8.19,10.28,0],[25.327,2.278,2.34]],
    [0.08,[-11.97,15.29,0],[23.601,4.034,0.422]],
    [0.1,[-15.93,21.66,0],[21.228,5.575,-1.003]],
    [0.12,[-20.26,28.11,0],[18.346,6.861,-1.858]],
    [0.15,[-27.4,35.27,0],[13.738,7.904,-2.069]],
    [0.17,[-31.03,39.27,0],[11.268,8.113,-1.572]],
    [0.22,[-35.9,42.03,0],[7.912,8.291,-0.834]],
    [0.23,[-36.87,41.9,0],[7.457,8.401,-0.811]],
    [0.27,[-40.82,41.43,0],[4.603,9.213,-0.375]],
    [0.3,[-44,41.87,0],[3.505,9.514,-0.067]],
    [0.31,[-45.05,42.02,0],[3.359,9.562,-0.018]],
    [0.32,[-46.57,42.35,0],[3.32,9.58,0]],
    [0.35,[-47.94,43.03,0],[3.32,9.58,0]],
    [0.39,[-49.66,44.08,0],[3.32,9.58,0]],
    [0.42,[-47.78,43.87,0],[3.971,9.633,0.06]],
    [0.44,[-46.37,43.18,0],[5.065,9.46,-0.039]],
    [0.45,[-45.08,42.13,0],[6.028,9.24,-0.236]],
    [0.46,[-44.61,40.43,0],[7.488,8.946,-0.436]],
    [0.5,[-37.55,31.28,0],[16.29,5.509,0.138]],
    [0.54,[-26.2,19.54,0],[24.555,1.089,4.914]],
    [0.56,[-19.43,14.1,0],[27.837,-1.677,8.946]],
    [0.58,[-13.46,9.14,0],[29.956,-4.373,13.263]],
    [0.61,[-6.61,3.28,0],[31.197,-8.143,19.244]],
    [0.635,[-3.43,0.51,0],[31.116,-10.927,23.005]],
    [0.65,[-2.86,0,0],[30.896,-12.406,24.535]],
]


def first_hand():
    # The textured lighter should bite into the top edge of the palm.
    return ([(t,[round(x+.4,3),round(y+.42,3),z]) for t,(x,y,z) in FIRST_HAND if t<.65]
            +[(.65,[-12.7,-12,10]),(.82,[-13,-10.5,10]),(1,[-13,-10.5,10]),
              (1.07,[-10.9,-8.5,11]),(1.19,[-14,-10,10]),(1.35,[-19,-16,9]),(1.52,[-24,-17,10])])


def third_hand():
    return ([(t,v) for t,v,_ in THIRD_HAND if t<.65]
            +[(.65,[-16,0,-1]),(.86,[-29,-3,-4]),(1,[-29,-3,-4]),
              (1.065,[-56,4,-5]),(1.16,[-24,-4,-6]),(1.25,[18,0,0]),(1.52,[-2,0,0])])


def pair(view,player,item):
    if view=='first':
        player['leftArm']['position']=key(first_hand())
    else:
        player['leftArm']['rotation']=key(third_hand())
        item['lighter_root']['position']=key((t,p) for t,_,p in THIRD_HAND)

def burn_loop():
    # A periodic preview of the runtime layers, independent of the ignition pose.
    import math
    def wave(t, cycles, phase=0):
        return math.sin(2*math.pi*t*cycles+phase)
    def track(fn):
        return key((round(k/20,2),[round(v,4) for v in fn(k/40)]) for k in range(41))
    result={'ember':dict(scale=[1,1,1]),'lighter_root':dict(scale=[0,0,0])}
    for i,name in enumerate(('fire_outer','fire_gold','fire_core','fire_tip')):
        def turn(t):
            return [4*wave(t,6+i),0,11+8*wave(t,1)+4*wave(t,2)+
                    (7+i*2)*wave(t,4+i,i*1.2)+4*wave(t,7+i,i*.5)]
        def stretch(t):
            return [1+.12*wave(t,7+i),1+.16*wave(t,4+i,i*1.2)+.075*wave(t,7+i),1]
        result[name]=dict(rotation=track(turn),scale=track(stretch))
    # Editor preview of the in-game liquid response to a sustained stride.
    result['surface']=dict(rotation=track(lambda t:[4.2*wave(t,4),0,8.4*wave(t,2)]))
    for sign,edge in ((-1,'front'),(1,'back')):
        result['wave_'+edge]=dict(rotation=track(lambda t:[0,0,sign*2.52*wave(t,2)]),
                                  position=track(lambda t:[0,.05+sign*.1176*wave(t,4),0]))
    result['rag_tail']=dict(rotation=track(lambda t:[0,0,3*wave(t,3)]))
    result['wisp']=dict(position=track(lambda t:[.3*wave(t,2),1.6+1.2*wave(t,1),0]),
                        scale=track(lambda t:[.57+.4*wave(t,1,1.4)]*3))
    for i in range(2):
        def u(t):return (t*(3+i)+i*.4)%1
        result['cinder_'+str(i)]=dict(position=track(lambda t:[wave(u(t),.75),5*u(t),0]),
                                      scale=track(lambda t:[math.sin(math.pi*u(t))]*3))
    return result


def holds(data):
    from copy import deepcopy
    for view in ('first','third'):
        for part in ('player','item'):
            name='animation.bedrock_throw.'+view+'_person_'+part
            bones=deepcopy(data['animations'][name]['bones'])
            for channels in bones.values():
                for channel,frames in channels.items():
                    if isinstance(frames,dict):
                        channels[channel]=max(((float(k),v) for k,v in frames.items() if float(k)<=.65))[1]
            if part=='item':bones.update(burn_loop())
            data['animations'][name+'_burn']=dict(loop=True,animation_length=2,bones=bones)

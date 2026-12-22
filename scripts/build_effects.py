# SPDX-License-Identifier: GPL-3.0-only
"""Original BedrockThrow particles and a low-amplitude, smoothly tapered cue."""
from pathlib import Path
import json
import subprocess
import imageio_ffmpeg
import numpy as np
from PIL import Image

RP = Path(__file__).resolve().parents[1]/'resource_pack'


def write(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, indent=2)+'\n', encoding='utf8', newline='\n')


def particle(name, rgb, width, speed, life, n, material='particles_blend'):
    alpha = '(1-variable.particle_age/variable.particle_lifetime)'
    size = f'{width} * (0.7 + 0.5 * variable.particle_age/variable.particle_lifetime)'
    components = {
        'minecraft:emitter_rate_instant': {'num_particles': n},
        'minecraft:emitter_lifetime_once': {'active_time': .05},
        'minecraft:emitter_shape_sphere': {'radius': .15, 'direction': 'outwards'},
        'minecraft:particle_lifetime_expression': {'max_lifetime': life},
        'minecraft:particle_initial_speed': speed,
        'minecraft:particle_motion_dynamic': {'linear_acceleration': [0, .35 if 'smoke' in name else 2, 0]},
        'minecraft:particle_appearance_billboard': {
            'size': [size, size], 'facing_camera_mode': 'lookat_xyz',
            'uv': {'texture_width': 32, 'texture_height': 32, 'uv': [0, 0], 'uv_size': [32, 32]}},
        'minecraft:particle_appearance_tinting': {'color': [*rgb, alpha]},
    }
    desc = {'identifier': 'bedrock_throw:'+name,
            'basic_render_parameters': {'material': material, 'texture': 'textures/particle/bt_soft'}}
    write(RP/f'particles/{name}.particle.json',
          {'format_version': '1.10.0','particle_effect': {'description': desc, 'components': components}})


def lighter_sounds():
    # Original mono Foley. Short, tapered one-shots so a cancel never leaves a loop behind.
    rng=np.random.default_rng(220)
    definitions={}
    for name,duration in [('open',.21),('strike',.086),('spark',.12),('ignite',.33),('close',.16)]:
        t=np.arange(int(duration*44100))/44100
        noise=rng.normal(size=len(t))
        if name in ('open','close'):
            hz=2310 if name=='open' else 1460
            samples=.13*noise*np.exp(-t*330)
            for h,v in [(1,.21),(1.55,.085),(2.43,.04)]:
                samples+=v*np.sin(t*hz*h*2*np.pi)*np.exp(-t*(24 if name=='open' else 39))
        elif name=='strike':
            samples=.14*np.diff(noise,prepend=0)*(.6+.4*np.sin(2*np.pi*(120*t+540*t*t)))
        elif name=='spark':
            samples=.19*noise*np.exp(-t*52)+.065*np.sin(2*np.pi*t*3200)*np.exp(-t*80)
        else:
            samples=np.convolve(noise,np.ones(30)/6,mode='same')*.095
            for offset in rng.uniform(.005,duration,9):
                samples+=.056*noise*np.exp(-np.abs(t-offset)*740)
        samples*=np.minimum(1,t*900)*np.minimum(1,(duration-t)*52)
        path='sounds/bedrock_throw/'+name
        definitions['bedrock_throw.'+name]={'category':'player','sounds':[path]}
        subprocess.run([imageio_ffmpeg.get_ffmpeg_exe(),'-loglevel','error','-y','-f','f32le','-ar','44100',
                       '-ac','1','-i','-','-c:a','libvorbis','-q:a','4','-fflags','+bitexact',str(RP/(path+'.ogg'))],
                       input=samples.astype('<f4').tobytes(),check=True)
    return definitions


def main():
    path = RP/'textures/particle/bt_soft.png'
    path.parent.mkdir(parents=True, exist_ok=True)
    y,x = np.mgrid[-15.5:16,-15.5:16]
    alpha = np.clip(1-(x*x+y*y)/246,0,1)**.72
    image = Image.new('RGBA',(32,32),'white')
    image.putalpha(Image.fromarray((alpha*225).astype('uint8')))
    image.save(path)
    for color,rgb in [('white',[.72,.74,.73]),('red',[.69,.17,.1]),
                      ('green',[.21,.53,.24]),('purple',[.51,.24,.61])]:
        particle('smoke_'+color,rgb,1.65,.52,1.7,4)
    import foley
    import fire_art
    fire_art.build()
    particle('flash',[1,.94,.72],1.6,2,.28,5,'particles_add')
    particle('steam',[.87,.91,.95],.24,.65,.62,6)
    particle('cinder',[1,.56,.12],.045,.23,.29,2,'particles_add')
    (RP/'sounds/bedrock_throw').mkdir(parents=True,exist_ok=True)
    write(RP/'sounds/sound_definitions.json',{'format_version':'1.14.0','sound_definitions':{
        **lighter_sounds(), **foley.build(),
        'bedrock_throw.ring': {'category':'player','sounds':['sounds/bedrock_throw/ring']}}})
    sound = RP/'sounds/bedrock_throw/ring.ogg'
    sound.parent.mkdir(parents=True,exist_ok=True)
    t = np.arange(441000)/44100
    envelope = np.minimum(t*50,1)*np.minimum((10-t)*4,1)*np.exp(-.28*t)
    samples = .12*envelope*(np.sin(t*2*np.pi*1620)+.25*np.sin(t*2*np.pi*1631))
    subprocess.run([imageio_ffmpeg.get_ffmpeg_exe(),'-loglevel','error','-y','-f','f32le','-ar','44100',
                    '-ac','1','-i','-','-c:a','libvorbis','-q:a','3','-fflags','+bitexact',str(sound)],
                   input=samples.astype('<f4').tobytes(),check=True)


if __name__=='__main__':
    main()

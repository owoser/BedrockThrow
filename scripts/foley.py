# SPDX-License-Identifier: GPL-3.0-only
"""Offline mono sound bank. Source recordings and licenses in THIRD_PARTY_NOTICES.md."""
from pathlib import Path
import subprocess
import wave
import imageio_ffmpeg
import numpy as np

ROOT = Path(__file__).resolve().parents[1]
HZ = 44100
FF = imageio_ffmpeg.get_ffmpeg_exe()
SOUNDS = ROOT/'resource_pack/sounds/bedrock_throw'


def decode(path):
    raw = subprocess.check_output([FF, '-loglevel', 'error', '-i', str(path), '-ac', '1',
                                   '-ar', str(HZ), '-f', 'f32le', '-'])
    return np.frombuffer(raw, '<f4').astype(float)


def unit(a):
    return a / max(1e-8, abs(a).max())


def fade(a, attack=.002, tail=.032):
    t = np.arange(len(a))/HZ
    return a*np.minimum(t/attack, 1)*np.minimum(t[::-1]/tail, 1)


def speed(a, factor):
    x = np.arange(len(a))
    return np.interp(np.arange(0, len(a), factor), x, a)


def low(a, n):
    return np.convolve(a, np.ones(n)/n, mode='same')


def mix(*layers):
    result = np.zeros(max(round(t*HZ)+len(a) for t,a in layers))
    for t,a in layers:
        i = round(t*HZ)
        result[i:i+len(a)] += a
    return result


def build():
    rng = np.random.default_rng(2404)
    src = {p.stem:decode(p) for p in sorted((ROOT/'assets/audio').iterdir()) if p.suffix in {'.mp3','.ogg'}}
    definitions = {}

    def take(key, start=0, seconds=10, rate=1):
        a = src[str(key)][round(start*HZ):round((start+seconds)*HZ)]
        return unit(fade(speed(a-a.mean(),rate)))

    def add(name, a, peak=.68):
        meta = definitions.setdefault('bedrock_throw.'+name, dict(category='player', sounds=[]))
        index = len(meta['sounds'])
        file = name + ('_'+str(index+1) if index else '')
        meta['sounds'].append('sounds/bedrock_throw/'+file)
        samples = fade(unit(np.tanh(a*1.35))*peak,.0004,.016)
        subprocess.run([FF,'-loglevel','error','-y','-f','f32le','-ar',str(HZ),'-ac','1','-i','-',
                        '-c:a','libvorbis','-q:a','4','-fflags','+bitexact',str(SOUNDS/(file+'.ogg'))],
                       input=samples.astype('<f4').tobytes(),check=True)

    def wind(duration, width, shape=2):
        t = np.arange(int(duration*HZ))/HZ
        a = rng.normal(size=len(t))
        return unit((low(a,width)-low(a,width*5))*np.sin(np.pi*t/duration)**shape)

    def strike(hz, decay, duration=.25):
        t = np.arange(int(duration*HZ))/HZ
        return fade(np.sin(2*np.pi*hz*t)*np.exp(-t*decay),.0007)

    for i in range(3):
        cloth = take('cloth'+str(i+1),.02,.4)
        pin = take(876008,[1.01,3.40,6.31][i],.37)
        latch = take(876008,7.36,.32,1.04-i*.07)
        tick = take(876008,[.056,2.38,3.62][i],.17)
        fall = take(259553,.115,1.34,.94+i*.06)
        knock = take('bookPlace'+str(i+1),0,.23,.83)
        water = take(667273,[.04,.14,.47][i],.42,.9+i*.09)
        for j,name in enumerate(('frag','smoke','flash','bottle')):
            prop = water if j==3 else speed(tick,[.86,1.23,1.04][j])
            belt = take('beltHandle'+str(i%2+1),.04,.3,.94+j*.06)
            add('draw_'+name,mix((0,cloth*.65),(.058,belt*.38),(.105,prop*.67)))
            add('stow_'+name,mix((0,prop*.42),(.03,cloth[::-1]*.54),(.123,take('dropLeather',.06,.19,.9+j*.06)*.5)),.51)
        add('pull',mix((0,tick*.34),(.035,pin)))
        add('insert',mix((0,pin[::-1]*.24),(.113,latch)))
        add('lever',mix((0,latch),(.037,speed(tick,1.42)*.55)))
        add('tink',fall,.56)
        add('jingle',tick,.41)
        add('slosh',water,.61)
        add('sleeve',cloth,.48)
        add('toss',mix((0,wind(.19,43)),(.013,speed(cloth,1.38)*.45)))
        add('swing',mix((0,wind(.30,78,3)),(.052,cloth*.43),(.063,wind(.194,18)*.35)))
        add('pass',mix((0,wind(.24,38,4)),(.027,wind(.18,9)*.19)))
        hard = mix((0,knock),(.006,speed(fall[:10000],.78)*.47),(.008,strike(375+23*i,25)*.28))
        add('stone',hard)
        add('metal',mix((0,hard),(.002,fall*.73),(.01,strike(785+42*i,12)*.29)))
        add('wood',mix((0,knock),(.008,strike(185+12*i,25)*.45),(.021,tick*.2)))
        add('soft',mix((0,low(knock,22)),(.009,cloth*.34)))
        add('bounce',mix((0,speed(knock,1.37)),(.01,tick*.43)))
        add('roll',mix(*[(n*.042+n*n*.004, speed(knock[:5300],1.33-.05*n)*.81**n)
                         for n in range(5)],(.02,low(cloth,10)*.4)),.42)
        add('splash',mix((0,speed(water,.76)),(.06,wind(.4,15)*.45),(.09,take(667273,.08,.6,1.23)*.6)))
        add('crackle',fade(take(181563,[1.6,9.1,19.2][i],.46),.035,.11),.29)
        add('fire',fade(take(181563,[4.73,12.1,25.5][i],1.53),.08,.19),.68)
        add('hiss',fade(take(211096,i*1.4,1.61),.12,.16),.45)
        # Preserve the seeded stream for the other cues after retiring the two
        # synthesized wind layers. Only the location recordings reach this mix.
        rng.normal(size=int(.245*HZ)+int(.205*HZ))
        key, start, span, rate = ((406646,1.222,.345,.96), (406647,2.187,.343,1.02),
                                  (382667,.554,.455,1.055))[i]
        breath = take(key,start,span,rate)
        # Remove close-mic rumble, keep the onset and taper into the smoke.
        add('blow',fade(breath-low(breath,315),.016,.108),.42)
    boom = take(67470,0,1.18)
    debris = mix(*[(rng.uniform(.15,.64),speed(tick,rng.uniform(.45,1.55))*rng.uniform(.03,.15)) for _ in range(9)])
    add('blast',mix((0,boom),(.01,strike(64,10,.6)*.54),(.028,speed(boom,.76)*.57),(0,debris)),.67)
    add('distant',mix((0,unit(low(speed(boom,.79),34))),(.14,unit(low(speed(boom,.68),57))*.4)),.77)
    add('bang',mix((0,speed(boom,1.57)),(.003,wind(.04,5)*.91),(.052,boom*.28)),.65)
    add('vent',mix((0,latch),(.025,fade(take(211096,0,.85),.05,.35)*.54)))
    add('glass',mix((0,take(212698,.485,1.77)),(.004,knock*.37),(.055,take(212698,.5,1.1,.84)*.34)),.75)
    add('pour',mix((0,take(667273,.046,.8,.78)),(.067,wind(.54,14)*.31)))
    add('spread',mix((0,wind(.48,95)),(.095,take(181563,5.55,1.03))))
    add('out',mix((0,fade(take(211096,.36,.41,.81),.025,.32)),(.04,water*.28)),.41)
    # CC0 765086: isolated lid, flint wheel and snap. Keep the wick transient
    # short and separate from the idle fire, with no sustained filtered hiss.
    for rate in (1., .968, 1.045):
        add('open', take(765086,.799,.178,rate), .53)
        wheel = take(765086,1.938,.09,rate)
        add('strike', wheel, .46)
        add('spark', mix((0,take(765086,1.972,.034,rate*1.1)),
                         (.009,strike(3900*rate,168,.033)*.09)),.17)
        puff = take(181563,5.551,.098,rate)
        t = np.arange(len(puff))/HZ
        add('ignite', fade((low(puff,8)-low(puff,85))*np.exp(-t*38),.006,.045),.24)
        add('close', take(765086,3.185,.213,rate),.51)
    return definitions


def audition(folder):
    # Construct an illustrative mix at listening levels. This is a
    # montage, independent of the server tick, listener distance and device.
    def cue(at, name, level):
        return at, decode(SOUNDS/(name+'.ogg'))*level

    sequences = [
        [(0,'draw_frag',.45),(.36,'jingle',.16),(.78,'pull',.58),(1.32,'insert',.48),
         (1.62,'stow_frag',.33)],
        [(0,'draw_frag_2',.45),(.54,'sleeve',.29),(.71,'pull_2',.58),(1.55,'lever',.6),
         (1.56,'swing',.72),(1.87,'pass',.35),(2.1,'tink',.27),(2.26,'stone',.55),
         (2.56,'bounce',.21),(2.89,'roll',.38),(5.05,'blast',.95)],
        [(0,'draw_smoke',.45),(.58,'pull_3',.58),(.88,'lever_2',.6),(.9,'toss',.43),
         (1.37,'metal',.56),(1.44,'tink_2',.24),(1.68,'roll_2',.31),
         (2.38,'vent',.48),(2.88,'hiss',.3),(4.33,'hiss_2',.15)],
        [(0,'draw_flash',.45),(.52,'pull',.58),(.82,'lever_3',.6),(.85,'toss_2',.46),
         (1.31,'wood',.55),(1.38,'tink_3',.24),(1.63,'soft',.22),(2.33,'bang',.84)],
        [(0,'draw_bottle',.45),(.54,'slosh',.27),(.98,'open',.51),(1.11,'strike',.51),
         (1.17,'spark',.51),(1.31,'ignite',.36),(1.55,'close',.51),(2,'crackle',.17),
         (2.87,'crackle_2',.17),(3.31,'blow',.30),(3.65,'stow_bottle',.33)],
        [(0,'draw_bottle_2',.45),(.48,'open',.51),(.6,'strike',.51),(.67,'spark',.51),
         (.81,'ignite',.36),(1.04,'close',.51),(1.35,'swing_3',.68),
         (1.91,'glass',.85),(1.96,'pour',.56),(2,'spread',.37),
         (2.36,'fire_2',.31),(3.76,'fire_3',.31),(5.11,'out',.29)],
    ]
    montage = np.concatenate([np.r_[mix(*(cue(*row) for row in scene)),np.zeros(HZ//2)]
                              for scene in sequences])
    subprocess.run([FF,'-loglevel','error','-y','-f','f32le','-ar',str(HZ),'-ac','1','-i','-',
                    '-b:a','192k',str(folder/'BedrockThrow-actions.mp3')],
                   input=(.83*unit(montage)).astype('<f4').tobytes(),check=True)


def preview():
    folder = ROOT/'build/listen'
    folder.mkdir(parents=True,exist_ok=True)
    audition(folder)
    groups = {
        '01-handling':'draw_frag stow_frag draw_smoke stow_smoke draw_flash stow_flash draw_bottle stow_bottle',
        '02-throw':'jingle pull insert pull lever tink sleeve toss swing pass',
        '03-contact':'stone metal wood soft bounce roll splash',
        '04-effects':'blast distant bang vent hiss hiss_2',
        '05-bottle':'slosh open strike spark ignite close crackle crackle_2 blow glass pour spread fire_2 out',
    }
    # Three takes at close range, then a lit wick. Relative gains match defaults.
    demo = np.concatenate([np.r_[mix(*[(sec, decode(SOUNDS/(name+suffix+'.ogg'))*.12)
                                     for sec,name in ((0,'open'),(.124,'strike'),(.19,'spark'),
                                                      (.327,'ignite'),(.562,'close'))],
                                    (.99,decode(SOUNDS/'crackle.ogg')*.174)),np.zeros(HZ//2)]
                           for suffix in ('','_2','_3')])
    with wave.open(str(folder/'06-lighter.wav'),'wb') as out:
        out.setparams((1,2,HZ,0,'NONE',''))
        out.writeframes((unit(demo)*24000).astype('<i2').tobytes())
    with wave.open(str(folder/'07-blow.wav'),'wb') as out:
        out.setparams((1,2,HZ,0,'NONE',''))
        for suffix in ('','_2','_3'):
            breath = decode(SOUNDS/('blow'+suffix+'.ogg'))
            out.writeframes((np.r_[breath,np.zeros(HZ//3)]*30000).astype('<i2').tobytes())
    all_audio = []
    for group, events in groups.items():
        a = np.concatenate([np.r_[decode(SOUNDS/(name+'.ogg')),np.zeros(int(.17*HZ))] for name in events.split()])
        all_audio.extend([a,np.zeros(HZ//2)])
        with wave.open(str(folder/(group+'.wav')),'wb') as out:
            out.setparams((1,2,HZ,0,'NONE',''))
            out.writeframes((a.clip(-1,1)*30000).astype('<i2').tobytes())
    subprocess.run([FF,'-loglevel','error','-y','-f','f32le','-ar',str(HZ),'-ac','1','-i','-',
                    '-b:a','160k',str(folder/'BedrockThrow-0.2.5.mp3')],
                   input=np.concatenate(all_audio).astype('<f4').tobytes(),check=True)


if __name__=='__main__':
    preview()

# SPDX-License-Identifier: GPL-3.0-only
"""Check the public event bank and both pose families without a running game."""
import json
import re
import subprocess
from pathlib import Path

import imageio_ffmpeg
import numpy as np

root = Path(__file__).resolve().parents[1]
rp = root / 'resource_pack'


def read(path):
    return json.loads(path.read_text(encoding='utf8'))


defs = read(rp/'sounds/sound_definitions.json')['sound_definitions']
table = (root/'src-common/state/Audio.h').read_text(encoding='utf8')
events = re.findall(r'\{"([a-z_]+)",\s*\w+\}', table)
assert len(events) == len(set(events)) == len(defs)
assert {'bedrock_throw.'+name for name in events} == set(defs)
files = set()
for key, entry in defs.items():
    paths = entry['sounds']
    assert entry['category'] == 'player' and len(paths) in (1, 3, 4, 5)
    if key.split('.')[-1] in {'pull','insert','blow','toss','swing','roll','crackle','fire','slosh','jingle','hiss','open','strike','spark','ignite','close'}:
        assert len(paths) >= 3
    samples = set()
    for name in paths:
        assert re.fullmatch('sounds/bedrock_throw/[a-z_0-9]+', name)
        p = rp/(name+'.ogg')
        assert p not in files
        files.add(p)
        data = p.read_bytes()
        assert data.startswith(b'OggS')
        header = data.index(b'\x01vorbis')
        assert data[header+11] == 1
        raw = subprocess.check_output([imageio_ffmpeg.get_ffmpeg_exe(), '-loglevel','error',
                                       '-i',str(p),'-f','f32le','-'])
        audio = np.frombuffer(raw, '<f4')
        assert np.isfinite(audio).all() and .01 < abs(audio).max() < 1.001, name
        if key == 'bedrock_throw.blow':
            assert .30 <= len(audio)/44100 <= .45
            assert np.sqrt(np.mean(audio[-882:]**2)) < .02
        if key == 'bedrock_throw.ignite':
            assert .08 < len(audio)/44100 < .12 and np.sqrt(np.mean(audio[-880:]**2)) < .02
        if key == 'bedrock_throw.crackle':
            assert len(audio) < 44100*.5 and np.sqrt(np.mean(audio**2)) < .09
        samples.add(raw)
    assert len(samples) == len(paths), key
assert files == set((rp/'sounds').rglob('*.ogg'))

for item in ('m67_frag','m18_smoke','m84_flash','molotov'):
    clips = read(root/f'assets/blockbench/{item}/player.animation.json')['animations']
    for view in ('first','third'):
        name = 'animation.bedrock_throw.'+view+'_person_'
        player = clips[name+'player']['bones']
        for arm in ('leftArm','rightArm'):
            times = [float(k) for k in player[arm]['rotation']]
            assert any(1 < t < 1.13 for t in times) and max(times) == 1.52
        bones = clips[name+'item']['bones']
        if item == 'molotov':
            assert 'safety_pin' not in bones and 'lighter_root' in bones
        else:
            assert bones['safety_pin']['scale']['0.3'] == [1]*3
            assert bones['spoon']['position']['0.7'] == [0]*3
hold = (rp/'animations/hold.animation.json').read_text()
assert all('v.bt_'+v in hold for v in ['power','draw','sway','lift','cancel'])
movement = read(rp/'animations/item.animation.json')['animations']['animation.bedrock_throw.molotov.movement']
assert '-8.4,8.4' in movement['bones']['surface']['rotation'][2]
assert '1.2 *' in movement['bones']['surface']['rotation'][0]
assert all('bt_extinguish' in movement['bones'][k]['scale'] for k in ('ember','after_smoke'))
print(f'PASS: {len(defs)} cues, {len(files)} decoded mono clips, paired arm tracks and cancellation')

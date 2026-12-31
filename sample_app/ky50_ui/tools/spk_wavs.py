#!/usr/bin/env python3
"""Import the KY50 factory prompts once. The board needs only the 24 kHz WAVs."""
import io
from pathlib import Path
import re
import subprocess
import sys
import wave
import zipfile

def convert(data):
    with wave.open(io.BytesIO(data)) as source:
        assert source.getparams()[:3] == (1, 2, 11025)
        frames = source.getnframes()
        pcm = source.readframes(frames)
        assert len(pcm) == frames * 2 and 0 < frames <= 60 * 11025
    out = subprocess.check_output([
        'ffmpeg', '-nostdin', '-loglevel', 'error', '-f', 's16le', '-ar', '11025',
        '-ac', '1', '-i', 'pipe:0', '-af', 'aresample=24000:filter_size=64',
        '-f', 's16le', 'pipe:1'], input=pcm)
    assert abs(len(out) // 2 - frames * 24000 / 11025) <= 1
    buf = io.BytesIO()
    with wave.open(buf, 'wb') as dest:
        dest.setparams((1, 2, 24000, 0, 'NONE', ''))
        dest.writeframes(out)
    return buf.getvalue()

def main(archive):
    target = Path(__file__).resolve().parents[1] / 'assets/spk'
    clips = {}
    with zipfile.ZipFile(archive) as z:
        for entry in z.infolist():
            if entry.is_dir():
                continue
            match = re.fullmatch(r'(ch|en)/([0-9]{3})\.wav', entry.filename)
            if not match or entry.file_size > 2*1024*1024 or entry.filename in clips:
                raise ValueError(entry.filename)
            clips[entry.filename] = convert(z.read(entry))
    assert sum(k.startswith('ch/') for k in clips) == 13 and len(clips) == 18
    catalog = []
    for name, wav in sorted(clips.items()):
        file = name.replace('/', '_')
        (target/file).write_bytes(wav)
        catalog.append('SPK_CLIP("%s", "%s")\n' % (file, name[:-4].replace('/', ' ').upper()))
    (target/'tracks.def').write_text(''.join(catalog))
    print('Imported', len(clips), 'prompts')

if __name__ == '__main__':
    main(sys.argv[1])

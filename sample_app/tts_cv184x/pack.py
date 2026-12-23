"""Build a standalone ARM test directory. No WAV or reference tensors go to the board."""
import hashlib
from pathlib import Path
import shutil
import sys

import numpy as np

assets, dest, binary = map(Path, sys.argv[1:])
dest.mkdir(parents=True, exist_ok=True)
manifest = {}
for line in (assets / 'SHA256SUMS').read_text().splitlines():
    digest, name = line.split(maxsplit=1)
    manifest[Path(name)] = digest


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def checked(name):
    path = assets / name
    if sha(path) != manifest[Path(name)]:
        raise ValueError('Asset checksum mismatch: ' + str(path))
    return path


files = ['tts_demo', 'phone_id_map.txt', 'tables.f32']
shutil.copy2(binary, dest / 'tts_demo')
shutil.copyfile(checked('phone_id_map.txt'), dest / 'phone_id_map.txt')
with np.load(checked('tables.npz')) as tables, (dest / 'tables.f32').open('wb') as out:
    for key, rows in [('phone', 94), ('tone', 6), ('pos', 384)]:
        data = tables[key]
        if data.shape != (rows, 128) or not np.isfinite(data).all():
            raise ValueError('Invalid table: ' + key)
        data.astype('<f4').tofile(out)
for net in ['enc', 'dec', 'voc4']:
    name = net + '_BF16.bmodel'
    shutil.copyfile(checked(net + '/' + name), dest / name)
    files.append(name)
(dest / 'SHA256SUMS').write_text(''.join(f'{sha(dest / n)}  {n}\n' for n in files))

"""Verify captured duration, Mel and waveform arrays against CV184X CModel."""
import argparse
import hashlib
from pathlib import Path
import wave
import numpy as np


def compare(name, x, y, threshold):
    if x.shape != y.shape or not np.isfinite(x).all():
        raise ValueError(f'{name} mismatched shape or invalid numbers: {x.shape} vs {y.shape}')
    a, b = (u.astype(np.float64).reshape(-1) for u in (x, y))
    cos = a @ b / np.linalg.norm(a) / np.linalg.norm(b)
    print(f'  {name} cos={cos:.9f} max_abs={abs(a-b).max():.9g} exact={np.array_equal(a,b)}')
    if not cos >= threshold:
        raise ValueError(f'{name} cosine below {threshold}')


def verify(folder, refdir, name):
    ref = np.load(refdir / ('result.npz' if name == 'long' else 'short_result.npz'))
    duration = np.fromfile(folder / (name+'.dur.i32'), '<i4')
    mel = np.fromfile(folder / (name+'.mel.f32'), '<f4').reshape(-1, 80)
    audio = np.fromfile(folder / (name+'.wave.f32'), '<f4').reshape(-1, 1)
    if not np.array_equal(duration, ref['dur']):
        raise ValueError(f'{name} duration mismatch: {duration} vs {ref["dur"]}')
    if len(audio) != len(mel)*300 or len(mel) != duration.sum():
        raise ValueError('unexpected frame count')
    print(f'{name} tokens={len(duration)} frames={len(mel)} seconds={len(audio)/24000:.3f}')
    compare('mel', mel, ref['mel'], 0.9999)
    compare('wave', audio, ref['wav'], 0.999)
    path = folder / (name+'.wav')
    with wave.open(str(path),'rb') as f:
        if f.getparams()[:4] != (1, 2, 24000, len(audio)):
            raise ValueError('unexpected WAV format')
        pcm = f.readframes(len(audio))
    if pcm != (np.clip(audio,-1,1)*32767).astype('<i2').tobytes():
        raise ValueError('invalid PCM conversion')
    reference = refdir / ('cmodel.wav' if name == 'long' else 'short_cmodel.wav')
    print('  WAV sha256=' + hashlib.sha256(path.read_bytes()).hexdigest(),
          'byte_identical=' + str(path.read_bytes() == reference.read_bytes()))


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('folder', type=Path)
    parser.add_argument('--assets', type=Path,
        default=Path(__file__).resolve().parents[4]/'TPU_SDK/tts_eval_cv184x_20261217')
    args = parser.parse_args()
    for name in ['long','short']:
        verify(args.folder, args.assets, name)

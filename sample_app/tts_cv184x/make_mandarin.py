"""Build the offline KY50 Mandarin lexicon with pypinyin 0.53.0. No Python on target."""
from pathlib import Path
from functools import lru_cache
import sys
from pypinyin import lazy_pinyin, Style
from pypinyin.constants import PHRASES_DICT
from pypinyin.contrib.tone_convert import to_initials, to_finals_tone3

here = Path(__file__).resolve().parent
ime = here.parent / 'ky50_ui/assets/ime/pinyin.tsv'
chars = set(''.join(line.split('\t')[1].strip() for line in ime.read_text().splitlines()))
vocab = {s.split()[0] for s in Path(sys.argv[1]).read_text().splitlines()}

@lru_cache(None)
def phones(s):
    initial = to_initials(s)
    final = to_finals_tone3(s, neutral_tone_with_five=True)
    if not final or final[-1] not in '12345':
        raise ValueError(s)
    f, tone = final[:-1], final[-1]
    if f == 'i' and initial in {'z','c','s'}:
        f = 'ii'
    if f == 'i' and initial in {'zh','ch','sh','r'}:
        f = 'iii'
    if f not in vocab or (initial and initial not in vocab):
        raise ValueError(s)
    return (initial + ' ' + f + tone).strip()

single = {ch: phones(lazy_pinyin(ch, style=Style.TONE3,neutral_tone_with_five=True)[0]) for ch in chars}
words = {}
for text, reading in PHRASES_DICT.items():
    if not 2 <= len(text) <= 6 or not chars.issuperset(text) or len(reading)!=len(text):
        continue
    try:
        syllables = [phones(r[0]) for r in reading]
    except ValueError:
        continue
    if syllables != [single[c] for c in text]:
        words[text] = '|'.join(syllables)
# Match the manually marked board prompts, including ambiguous readings.
words.update({'重试':'ch ong2|sh iii4','打卡':'d a3|k a3','工号':'g ong1|h ao4',
              '识别':'sh iii2|b ie2','开门':'k ai1|m en2','手掌':'sh ou3|zh ang3',
              '银行':'in2|h ang2','重庆':'ch ong2|q ing4','音乐':'in1|ve4'})
assert set('零一二三四五六七八九').issubset(single)
with (here / 'mandarin.tsv').open('w', encoding='utf-8') as out:
    for dictionary in (single, words):
        for key in sorted(dictionary):
            print(key, dictionary[key], sep='\t', file=out)
print(len(single), 'characters,',len(words),'phrase readings')

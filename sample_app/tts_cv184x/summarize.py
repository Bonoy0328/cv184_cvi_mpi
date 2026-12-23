"""Summarize one tts_demo log. First pair excluded from hot latency statistics."""
import argparse
import math
from pathlib import Path
from statistics import mean


def percentile(values, p):
    return sorted(values)[math.ceil(len(values)*p)-1]


def parse(line):
    return dict(field.split('=', 1) for field in line.split()[1:] if '=' in field)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('log',type=Path)
    parser.add_argument('--pairs',type=int,default=50)
    args = parser.parse_args()
    lines = args.log.read_text(errors='replace').splitlines()
    records = [parse(s) for s in lines if s.startswith('RUN ')]
    done = [parse(s) for s in lines if s.startswith('DONE ')]
    loads = [parse(s) for s in lines if s.startswith('READY ')]
    if len(done)!=1 or len(loads)!=1 or int(done[0]['utterances'])!=len(records) or len(records)!=2*args.pairs:
        raise SystemExit('incomplete log or unexpected sample count')
    print('load_ms', loads[0]['load_ms'], 'utterances',len(records))
    for name, count in [('long',206),('short',54)]:
        samples=[r for r in records if r['case']==name]
        if [int(r['iter']) for r in samples]!=list(range(1,args.pairs+1)):
            raise SystemExit('unexpected iterations for '+name)
        if len(set(r['pcm_hash'] for r in samples))!=1 or any(
            int(r['clip']) or int(r['frames'])!=count for r in samples):
            raise SystemExit('changed PCM, clipping or unexpected frame count for '+name)
        print(name,'first_run_ms',samples[0]['total_ms'],'warm_n',len(samples)-1,
              'pcm_hash',samples[0]['pcm_hash'])
        if len(samples)==1:
            continue
        for metric in ('first_ms','total_ms','rtf','enc_ms','dec_ms','voc_ms','max_block_ms'):
            v=[float(r[metric]) for r in samples[1:]]
            if not all(math.isfinite(x) and x>=0 for x in v):
                raise SystemExit('bad timing')
            print(f'  {metric:13s} mean={mean(v):.4f} p50={percentile(v,.50):.4f} '
                  f'p95={percentile(v,.95):.4f} max={max(v):.4f}')
    mem=[parse(s) for s in lines if s.startswith('MEM ')]
    for key in ('rss_kb','hwm_kb','available_kb','ion_used_bytes'):
        values=[int(row[key]) for row in mem if int(row[key])>=0]
        if values:
            print(key, 'start',values[0],'min',min(values),'max',max(values),'end',values[-1])


if __name__ == '__main__':
    main()

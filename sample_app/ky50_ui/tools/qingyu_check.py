#!/usr/bin/env python3
"""Run the V2-01 handoff tests with the application's LVGL host objects."""
from pathlib import Path
import hashlib
import subprocess
import tempfile
import zipfile

app = Path(__file__).resolve().parents[1]
package = app.parents[3]/'Doc/界面设计/晴屿_V2-01_软件部署包_LVGL9.6.0.zip'
component = app/'ui_v2/qingyu'
objects = sorted((app/'build/host/vendor/lvgl/src').rglob('*.o'))
if not objects:
    raise SystemExit('Build TARGET=host first')
if hashlib.sha256(package.read_bytes()).hexdigest() != 'fdf2e84b22c180a0e8b40839f7d5745a8775eac094237e455015c3a1428c9afb':
    raise SystemExit('Expected the original Qingyu V2-01 handoff ZIP')
with tempfile.TemporaryDirectory(dir=app/'build') as tmp:
    root = Path(tmp)
    tests = root/'tests'
    tests.mkdir()
    with zipfile.ZipFile(package) as archive:
        prefix = 'Qingyu_V2_01/'
        for line in archive.read(prefix+'SHA256SUMS.txt').decode('utf-8-sig').splitlines():
            digest, name = line.split('  ', 1)
            data = archive.read(prefix+name)
            if hashlib.sha256(data).hexdigest()!=digest:
                raise SystemExit('Checksum mismatch: '+name)
            if name in ('tests/sim.c','tests/fixture_nodes.inc','tests/sample.rgb','tests/golden.sha256'):
                (root/name).write_bytes(data)
            if name in ('firmware/assets.bin','firmware/generated.inc','firmware/pages.h'):
                if (component/Path(name).name).read_bytes()!=data:
                    raise SystemExit('Mismatched Qingyu assets: '+name)
    # The fixture include path is deliberately absent from the board build.
    for fixtures in (0,1):
        work = root/str(fixtures)
        work.mkdir()
        subprocess.run(['gcc','-std=gnu11','-O2','-I.','-Ivendor/lvgl','-Ivendor/lvgl/include',
                        '-I'+str(component),'-I'+str(work),'-DLV_CONF_INCLUDE_SIMPLE',
                        '-DQY_DESKTOP_FIXTURES='+str(fixtures),str(tests/'sim.c'),
                        str(component/'gate.c'),str(component/'fonts.c'),*objects,
                        '-Wl,--gc-sections','-lm','-o',str(work/'sim')],cwd=app,check=True)
        subprocess.run([work/'sim',component/'assets.bin',tests/'sample.rgb'],cwd=work,check=True)
    expected = (tests/'golden.sha256').read_text().splitlines()
    for line in expected:
        digest,name = line.split()
        buf = (root/'1'/name).read_bytes()
        if len(buf)!=480*854*2 or digest!=hashlib.sha256(buf).hexdigest():
            raise SystemExit('RGB565 difference: '+name)
    print('PASS: %d/%d Qingyu RGB565 frames' % (len(expected),len(expected)))

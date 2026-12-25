#!/usr/bin/env python3
from pathlib import Path
import hashlib
import sys
import tempfile
import subprocess as sp
import struct
import zipfile
from package import load_key, public_key, write_zip
from release import WORK, UB, HERE, run, compile_arm, SOC, cbytes, ARM, SDK

key=load_key(Path(sys.argv[1]))
work=WORK/'test'
work.mkdir(exist_ok=True)
(work/'trust.h').write_text('static const unsigned char ky_public_key[32]='+cbytes(public_key(key))+';\n')
include=['-I'+str(work),'-I'+str(UB/'board/cvitek/cv184x')]
for test in ('test','verify'):
    run('gcc','-std=gnu11','-O2','-Wall','-Wextra','-Werror','-DKY_TEST','-ffunction-sections','-Wl,--gc-sections',*include,
        HERE/(test+'.c'),HERE/'package.c',HERE/'flash.c','-lcrypto','-lz','-o',work/test)
compile_arm(work,SOC/'rootfs','verify',work/'verify-arm')
path=Path(sys.argv[2])
with zipfile.ZipFile(path) as z:
    body=z.read('ky50.bin')
version=struct.unpack_from('<I',body,36)[0]
with tempfile.TemporaryDirectory(dir=work) as d:
    tmp=Path(d)/'test.zip'
    def expect(name,rc,v=version-1):
        got=sp.run([work/'verify',tmp,str(v)]).returncode
        if got!=rc:
            raise RuntimeError(f'{name} expected {rc}, got {got}')
        print('PASS',name,flush=True)
    tmp.write_bytes(path.read_bytes())
    expect('valid',0)
    expect('same',7,version)
    expect('older',7,version+1)
    for off,name,rc in [(113,'signature',5),(227,'boot',8),(-5,'rootfs',8)]:
        blob=bytearray(body)
        blob[off]^=1
        write_zip(tmp,blob)
        expect(name,rc)
    blob=bytearray(body)
    blob[0]^=1
    blob[112:176]=key.sign(bytes(blob[:112]))
    write_zip(tmp,blob)
    expect('signed wrong hardware',6)
    tmp.write_bytes(path.read_bytes()[:-23])
    expect('truncated',4)
    with zipfile.ZipFile(tmp,'w') as z:
        z.writestr('../ky50.bin',body)
    expect('path traversal',4)
    with zipfile.ZipFile(tmp,'w') as z:
        z.writestr('ky50.bin',body)
        z.writestr('extra','unexpected')
    expect('extra member',4)
run(work/'test',path)
run('python3',HERE/'display.py',work/'messages.h')
run('gcc','-std=gnu11','-O2','-Wall','-Wextra','-Werror','-DKY_RECOVERY','-pthread',
    '-ffunction-sections','-Wl,--gc-sections',*include,HERE/'recovery_test.c',HERE/'package.c',
    '-lcrypto','-lz','-o',work/'recovery-test')
manifest_id=hashlib.sha256(body[:112]).hexdigest()
run(work/'recovery-test',path,manifest_id)

# Only the cached ZIP reader is linked from stage.c. No physical MTD,
# USB mounts, init control or reboot operations in either probe.
(work/'release.h').write_text('static const struct image ky_recovery={0};\n')
common=['-std=gnu11','-Os','-Wall','-Wextra','-Werror','-DKY_ONLINE','-DKY_RECOVERY',
        '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',*include,
        HERE/'online_test.c',HERE/'stage.c',HERE/'package.c']
run('gcc',*common,'-lcrypto','-lz','-o',work/'online-test')
run(work/'online-test',path,version-1,manifest_id)
run(ARM+'gcc','-static','-s','-mno-unaligned-access',
    '-I'+str(SDK/'ipcamera/prebuilt/openssl/include'),
    '-I'+str(SDK/'libsophon/3rdparty/arm/soc/include'),*common,
    SDK/'ipcamera/prebuilt/openssl/musl_arm32_lib/libcrypto.a',
    SDK/'ramdisk/rootfs/public/libz/musl_arm/lib/libz.a',
    '-latomic','-lpthread','-ldl','-o',work/'online-test-arm')

#!/usr/bin/env python3
"""Produce the initial PC image and a separately signed field update."""
import argparse
import gzip
import lzma
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess as sp
import tempfile
import xml.etree.ElementTree as ET
import zipfile
import zlib
from package import encode, write_zip, digest, public_key, load_key, PEB

HERE = Path(__file__).resolve().parent
UI = HERE.parent
SDK = UI.parents[2]
NAME = 'cv1842hp_wevb_0014a_spinand'
SOC = SDK/'install'/('soc_'+NAME)
UB = SDK/'u-boot-2021.10'
UT = UB/'build'/NAME/'tools'
ARM = str(SDK/'host-tools/gcc/arm-gnu-toolchain-11.3.rel1-x86_64-arm-none-linux-musleabihf/bin/arm-none-linux-musleabihf-')
TOOLS = SDK/'build/tools/common'
WORK = UI/'build/upgrade'
BASE = SDK/'install/ky50_ui_cv1842hp_spinand_20261223_r7_k13_k15_uart_usb'
ROOT_HASH = SDK.parent/'.ky50-signing/ky50-k13-k15-root.crypt'
LAYOUT = [('fip',2560),('BOOT',8192),('MISC',384),('ENV',128),('ENV_BAK',128),
          ('ROOTFS',71680),('SYSTEM',20480),('CFG',4096),('DATA',4096)]
# release.py starts from the UART/USB image, bypassing make firmware-install.
# Keep the stream ABI and the two-camera restart fix with their user space.
AUDIO = UI.parent/'ky50_audio/build/module'
RUNTIME = {
    'system/ky50-ui/run.sh': (UI/'run.sh', b'/sys/module/ky50_ai/version'),
    'system/ky50-ui/ky50_io.ko': (UI/'kernel/ky50_io.ko', b'version=2.0\0'),
    'system/ky50-ui/ky50_lights.ko': (UI/'kernel/ky50_lights.ko', b'version=2.1\0'),
    'system/ky50-ui/ky50_cards.ko': (UI/'kernel/ky50_cards.ko', b'version=2.0\0'),
    'system/ky50-ui/spk/ky50_ai.ko': (AUDIO/'ky50_ai.ko', b'version=1.1\0'),
    'system/ky50-ui/spk/ky50_ao.ko': (AUDIO/'ky50_ao.ko', b'version=2.2\0'),
    'system/ky50-ui/spk/ky50_play': (AUDIO.parent/'ky50_play', b'--dnvqe\0'),
    'system/ky50-ui/spk/long.wav': (UI/'assets/spk/long.wav', b'WAVEfmt '),
    'system/ko/cv184x_vi.ko': (SDK/'osdrv/interdrv/vi/cv184x_vi.ko', b'WDMA3 stalled: masked repeated frame_err'),
}
for clip in (UI/'assets/spk/tracks.def').read_text().splitlines():
    name = re.fullmatch(r'SPK_CLIP\("((?:ch|en)_\d{3}\.wav)", "[A-Z]{2} \d{3}"\)', clip)[1]
    RUNTIME['system/ky50-ui/spk/'+name] = (UI/'assets/spk'/name, b'WAVEfmt ')


def run(*args, **kw):
    sp.run(list(map(str,args)),check=True,**kw)


def check(ok,msg):
    if not ok:
        raise ValueError(msg)


def raw(path):
    data=path.read_bytes()
    magic,ver,hlen,count,total=struct.unpack_from('<4s4I',data)
    check((magic,ver,hlen,total)==(b'CIMG',1,64,len(data)-64),'CIMG header')
    pos=64
    chunks=[]
    for _ in range(count):
        typ,n,start,_,limit,_,crc=struct.unpack_from('<7I',data,pos)
        blob=data[pos+64:pos+64+n]
        check(len(blob)==n and zlib.crc32(blob)==crc,'CIMG checksum')
        chunks.append(blob)
        pos+=64+n
    check(pos==len(data),'CIMG tail')
    return b''.join(chunks)


def squash(ubi):
    chunks={}
    for off in range(0,len(ubi),PEB):
        block=ubi[off:off+PEB]
        check(block[:4]==b'UBI#' and block[2048:2052]==b'UBI!','UBI geometry')
        vol,idx=struct.unpack_from('>II',block,2056)
        if not vol:
            check(idx not in chunks,'UBI LEB')
            chunks[idx]=block[4096:]
    return b''.join(chunks[i] for i in range(len(chunks)))


def cbytes(data):
    return '{'+','.join(str(v) for v in data)+'}'


def compile_arm(work,root,src,out):
    lib=root/'lib'
    online=['-DKY_ONLINE',HERE/'stage.c'] if src=='agent' else []
    run(ARM+'gcc','-std=gnu11','-Os','-Werror','-Wall','-Wextra','-ffunction-sections',
        '-fdata-sections','-Wl,--gc-sections','-static-libgcc','-s','-I'+str(work),
        '-I'+str(UB/'board/cvitek/cv184x'),'-I'+str(SDK/'ipcamera/prebuilt/openssl/include'),
        '-I'+str(SDK/'libsophon/3rdparty/arm/soc/include'),
        '-I'+str(SDK/'linux_5.10/build'/NAME/'arm/usr/include'),
        *(['-DKY_RECOVERY','-mno-unaligned-access','-pthread'] if src=='recovery' else ['-DKY_AGENT']),
        HERE/(src+'.c'), HERE/'flash.c', HERE/'package.c', HERE/'usb.c',*online,
        '-L'+str(lib),'-Wl,-rpath-link,'+str(lib),'-lcrypto','-lz','-latomic','-o',out)


def compile_online(work,out):
    # After pivot_root the program, crypto and panel code must run without
    # a loader or any libraries from the old filesystem.
    mpi=SDK/'cvi_mpi'
    run('python3',HERE/'display.py',work/'messages.h','--online')
    run(ARM+'gcc','-std=gnu11','-Os','-Wall','-Wextra','-Werror',
        '-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-static','-s',
        '-mcpu=cortex-a53','-mfpu=neon-vfpv4','-mno-unaligned-access',
        '-DKY_RECOVERY','-DKY_ONLINE','-DKY50_LCD_RST_K13=1','-I'+str(work),
        '-I'+str(UB/'board/cvitek/cv184x'),'-I'+str(SDK/'ipcamera/prebuilt/openssl/include'),
        '-I'+str(SDK/'libsophon/3rdparty/arm/soc/include'),'-I'+str(mpi/'include'),
        '-I'+str(mpi/'include/isp'),'-I'+str(SDK/'osal/include'),
        '-I'+str(SDK/'linux_5.10/build'/NAME/'arm/usr/include'),
        HERE/'online.c',HERE/'online_display.c',HERE/'flash.c',HERE/'package.c',
        '-L'+str(mpi/'lib'),'-Wl,--start-group',
        SDK/'ipcamera/prebuilt/openssl/musl_arm32_lib/libcrypto.a',
        SDK/'ramdisk/rootfs/public/libz/musl_arm/lib/libz.a',
        '-lmipi','-lmipi_tx','-lsys','-lvo','-lvpss','-lvi','-lcvi_bin',
        '-Wl,--end-group','-lpthread','-lm','-latomic','-ldl','-o',out)
    check(out.stat().st_size<6*1024**2 and
          b'INTERP' not in sp.check_output([ARM+'readelf','-l',out]),'RAM init must be static')


def install_online(work,root):
    (root/'ky50-ram').mkdir(mode=0o700,exist_ok=True)
    table=root/'etc/inittab'
    text=table.read_text()
    entry='::restart:/ky50-ram/init'
    if entry not in text:
        old='::shutdown:/bin/umount -a -r'
        check(text.count(old)==1 and '::restart:' not in text,'Unsupported init configuration')
        check(b'QUIT: re-exec another init' in (root/'bin/busybox').read_bytes(),'No init re-exec')
        table.write_text(text.replace(old,'::shutdown:/sbin/ky50-unmount')+'\n'+entry+'\n')
    wrapper=root/'sbin/ky50-unmount'
    wrapper.write_text('#!/bin/sh\n[ -x /ky50-ram/init ] || exec /bin/umount -a -r\n')
    wrapper.chmod(0o755)
    compile_online(work,root/'system/ky50-ui/ky50_ram_init')


def make_recovery(work,root):
    for i,filename in enumerate(['kernel.lzma','board.dtb']):
        run(UT/'dumpimage','-T','flat_dt','-p',i,'-o',work/filename,work/'boot.spinand')
    init=work/'initfs'
    init.mkdir()
    for name in ['lib','sys','dev','proc','tmp']:
        (init/name).mkdir()
    for lib in ('libc.so','libcrypto.so.1.1','libatomic.so.1','libz.so.1'):
        shutil.copy(root/'lib'/lib,init/'lib'/lib)
    (init/'lib/ld-musl-armhf.so.1').symlink_to('libc.so')
    run('python3',HERE/'display.py',work/'messages.h')
    compile_arm(work,root,'recovery',init/'init')
    files=sorted(str(x.relative_to(init)) for x in init.rglob('*'))
    for f in files:
        os.utime(init/f,(0,0),follow_symlinks=False)
    data=sp.check_output(['cpio','--quiet','--reproducible','--owner=0:0','-o','-H','newc'],
                          cwd=init,input=('\n'.join(files)+'\n').encode())
    (work/'init.cpio.gz').write_bytes(gzip.compress(data,mtime=0))
    shutil.copy(HERE/'recovery.its',work)
    run(UT/'mkimage','-f','recovery.its','recovery.itb',cwd=work,
        env=dict(os.environ,SOURCE_DATE_EPOCH='1767225600'))
    for i,filename in enumerate(['kernel.lzma','init.cpio.gz','board.dtb']):
        run(UT/'dumpimage','-T','flat_dt','-p',i,'-o',work/'verify',work/'recovery.itb')
        check((work/'verify').read_bytes()==(work/filename).read_bytes(),'recovery FIT')
    return (work/'recovery.itb').read_bytes()


def install_root_hash(root,source):
    # Both PC and field images replace ROOTFS. Keep the same credential on updates.
    check(source.is_file() and not source.stat().st_mode & 0o077,
          'Use a private root hash file (0600)')
    value=source.read_text(encoding='ascii').rstrip('\n')
    check(re.fullmatch(r'\$6\$(?:rounds=[1-9][0-9]{3,8}\$)?[./0-9A-Za-z]{1,16}\$[./0-9A-Za-z]{86}',value),
          'Expected a single SHA512-crypt hash')
    shadow=root/'etc/shadow'
    check(shadow.is_file() and not shadow.is_symlink(),'Expected a regular /etc/shadow')
    text,count=re.subn(r'(?m)^root:[^:\n]*:',lambda m: 'root:'+value+':',shadow.read_text())
    check(count==1,'Expected exactly one root account')
    shadow.chmod(0o600)
    shadow.write_text(text)


def make_root(work,root,version,rec):
    d=work/str(version)
    d.mkdir()
    (work/'release.h').write_text(f'#define KY_VERSION {version}u\n'
        'static const struct image ky_recovery={.size='+str(len(rec))+',.sha='+cbytes(digest(rec))+'};\n')
    (root/'etc/ky50-version').write_text(str(version)+'\n')
    app=root/'system/ky50-ui'
    install_online(work,root)
    compile_arm(work,root,'agent',app/'ky50_update')
    run('mksquashfs',root,d/'root.sqsh','-comp','xz','-b','131072','-noappend',
        '-action-file',UI/'tools/pva.squashfs-actions',
        '-all-root','-no-progress','-processors','4',stdout=sp.DEVNULL)
    (d/'ubi.cfg').write_text('[rootfs]\nmode=ubi\nimage=root.sqsh\nvol_id=0\n'
                             'vol_type=dynamic\nvol_name=ROOTFS\nvol_flags=autoresize\n')
    run(TOOLS/'spinand_tool/ubinize','-p',PEB,'-m','2048','-o','rootfs.spinand','ubi.cfg',cwd=d)
    ubi=(d/'rootfs.spinand').read_bytes()
    image=squash(ubi)
    check(image.startswith((d/'root.sqsh').read_bytes()),'UBI readback')
    run('unsquashfs','-d',d/'verify',d/'root.sqsh',stdout=sp.DEVNULL)
    # These multi-block packs must be contiguous in the raw SquashFS image.
    # Extraction alone would also pass if an action silently matched no files.
    for name in ('pva.model','pva_face.model','pva_fingerprint.model'):
        path=Path('system/ky50-ui/pva')/name
        model=(root/path).read_bytes()
        check(model and model in image,'Expected uncompressed model: '+name)
        check((d/'verify'/path).read_bytes()==model,'Model readback: '+name)
    for file in ('etc/ky50-version','etc/shadow','etc/inittab','sbin/ky50-unmount','system/ky50-ui/ky50_ram_init',
                 'system/ky50-ui/ky50_update','system/ky50-ui/ky50_ui',*RUNTIME):
        check((d/'verify'/file).read_bytes()==(root/file).read_bytes(),file)
    return ubi


def sha_file(path):
    return digest(path.read_bytes()).hex()+'  '+path.name+'\n'


def verify_fip(fip,uboot,rtt):
    # The SDK replaces the first 32 bytes of BL33 with the compressed loader header.
    check(b'uart1' not in rtt and fip.find(rtt)==86016,'FIP small-core mismatch')
    marker=fip.rfind(b'B3MA')
    check(marker>86016+len(rtt) and (marker-4)%512==0,'No aligned BL33 header')
    loader=lzma.LZMADecompressor(format=lzma.FORMAT_ALONE)
    check(loader.decompress(fip[marker+28:])==uboot[32:] and loader.eof,'Stale FIP loader')


def stage_boot(work,base,v2):
    # The UART/USB base predates the Qingyu progress bar. Use the paired
    # kernel for both factory and field images, keeping the KY50 device tree.
    source=SOC if v2 and base==BASE else base
    image=work/'boot.cimg'
    shutil.copyfile(source/'boot.spinand',image)
    boot=raw(image)
    (work/'boot.spinand').write_bytes(boot)
    if v2:
        hdr=image.read_bytes()[:92]
        check(hdr[24:56].rstrip(b'\0')==b'BOOT' and struct.unpack_from('<I',hdr,72)[0]==0x280000
              and len(boot)<=8192*1024,'Unexpected KY50 BOOT layout')
        for i,target in enumerate(('check.lzma','check.dtb')):
            run(UT/'dumpimage','-T','flat_dt','-p',i,'-o',work/target,work/'boot.spinand',stdout=sp.DEVNULL)
        kernel=lzma.decompress((work/'check.lzma').read_bytes())
        check(b'QY01' in kernel and b'continuing ST7102 boot animation' in kernel,
              'Build the Qingyu startup driver and run pack_boot first')
        if source==SOC:
            check(kernel==(SDK/'linux_5.10/build'/NAME/'arch/arm/boot/Image').read_bytes(),
                  'Stale kernel in SDK BOOT, run pack_boot')
            (work/'baseline.itb').write_bytes(raw(base/'boot.spinand'))
            run(UT/'dumpimage','-T','flat_dt','-p',1,'-o',work/'baseline.dtb',work/'baseline.itb',stdout=sp.DEVNULL)
            check((work/'check.dtb').read_bytes()==(work/'baseline.dtb').read_bytes(),
                  'SDK BOOT device tree differs from the KY50 base')
    return boot


def factory(work,base,version,rec,ubi,dest):
    check(len(rec)<=6*1024**2,'Recovery too large')
    p12=b'ky50_p12=input\0' in (work/'root/system/ky50-ui/ky50_io.ko').read_bytes()
    rtc78=b' rtc78=%x level='
    p12_fix=p12 and rtc78 in (SOC/'fip.bin').read_bytes()[:86016]
    features=(UI/'build/board/ky50_features.h').read_text().splitlines()
    v2='#define KY50_UI_VERSION 2' in features
    app=(work/'root/system/ky50-ui/ky50_ui').read_bytes()
    check((b'KY50 UI V2' if v2 else b'KY50 UI V1') in app,'Application UI generation mismatch')
    sip=b'SIP INVITE sent video=' in app and b'enabled=%d volume=%d' in app
    if v2:
        check(p12_fix, 'K13/K15 V2 release requires the P12 input fix')
        dest=dest.with_name(dest.name.replace('k13_k15_online_', 'k13_k15_ui_v2_'))
    elif sip:
        check(p12_fix, 'K13/K15 SIP release requires the P12 input fix')
        dest=dest.with_name(dest.name.replace('k13_k15_online_', 'k13_k15_sip_'))
    elif p12_fix:
        dest=dest.with_name(dest.name.replace('k13_k15_online_', 'k13_k15_p12_fix_'))
    elif p12:
        dest=dest.with_name(dest.name.replace('k13_k15_', 'k13_k15_p12_input_'))
    dest.mkdir()
    xml=ET.parse(base/'partition_spinand.xml')
    for name,kb in [('RECOVERY',8192),('UPSTATE',1024)]:
        ET.SubElement(xml.getroot(),'partition',label=name,size_in_kb=str(kb),readonly='false',
                      file=name.lower()+'.spinand',mountpoint='',type='')
    xml.write(dest/'partition_spinand.xml',encoding='utf-8',xml_declaration=True)
    shutil.copyfile(work/'boot.cimg',dest/'boot.spinand')
    for file in ('cfg.spinand','data.spinand','system.spinand','flash_cv184x.bat'):
        shutil.copy(base/file,dest)
    shutil.copytree(base/'tools',dest/'tools')
    rtt=(SDK/'rt-thread/bsp/cvitek/c906_little/rtthread.bin').read_bytes()
    uboot=(UB/'build'/NAME/'u-boot.bin').read_bytes()
    frame=UB/'board/cvitek/cv184x'/('ky50_frame_v2.rgbz' if v2 else 'ky50_frame.rgbz')
    check(frame.read_bytes() in uboot,'Rebuild U-Boot with the application KY50_UI_VERSION')
    for name in ('fip.bin','fip_spl.bin'):
        blob=(SOC/name).read_bytes()
        verify_fip(blob,uboot,rtt)
        check((b'KY50 P12 BL2 mux=' in blob[:86016])==p12,
              name+' and ky50_io.ko disagree on KY50_P12_INPUT')
        check((rtc78 in blob[:86016])==p12_fix, 'Mismatched P12 RTC IO configuration in '+name)
        shutil.copy(SOC/name,dest)
    for name,blob in [('rootfs',ubi),('recovery',rec),('upstate',b'KY50-IDLE'.ljust(PEB,b'\xff'))]:
        file=name+'.spinand'
        (work/file).write_bytes(blob)
        run('python3',TOOLS/'image_tool/raw2cimg.py',work/file,dest,dest/'partition_spinand.xml')
        check(raw(dest/file)==blob,'CIMG readback '+name)
    for name,offset in [('rootfs',0xb20000),('recovery',0x6d20000),('upstate',0x7520000)]:
        b=(dest/(name+'.spinand')).read_bytes()
        check(struct.unpack_from('<I',b,72)[0]==offset and b[24:56].rstrip(b'\0')==name.upper().encode(),name)
    notes=(HERE/'factory.txt').read_text().replace('@VERSION@',str(version))
    if p12_fix:
        notes+=('\nP12 开门按键修正版。必须用电脑烧录含 FIP 的整包。\n'
                'BL2 将 P12 配成 PWR_GPIO3 输入，再将 0x05027078 的低三位设为 001，保留其他位。\n'
                '串口查找 KY50 P12 BL2，确认 mux=3、ddr3=0。若原值为 0x97，预期 rtc78=91。\n'
                '保持门锁端空载，松开按键进入「菜单 → 高级设置 → 工厂测试」。\n'
                '按下再松开 J19 开门按键，确认高→低→高和继电器吸合、释放。\n')
    elif p12:
        notes+=('\nP12 开门按键输入排查版。必须用电脑烧录含 FIP 的整包。\n'
                'BL2 起将 P12 设为 PWR_GPIO3 输入，关闭片内上下拉和弱电平保持。\n'
                '应用启动后可在首页执行 cat /sys/class/misc/ky50-io/p12，预期 mux=3 dir=in。\n'
                '先在首页测试，再到工厂主页面验证开门。进入工厂页前请松开按键并确保门锁端空载。\n')
    if v2:
        notes=notes.replace('菜单 → U盘功能','管理 → U 盘工具 → 固件升级')
        notes=notes.replace('菜单 → 高级设置 → 工厂测试','管理 → 系统设置 → 硬件自检')
        notes+=('\n晴屿 V2-01。开机时相机与算法并行启动，算法和人员库初始化结束后进入首页。\n'
                '等待期间进度条持续明暗变化。未授权时可在首页申请授权。默认空闲 60 秒进入时钟页。\n'
                'J7 指纹头 GC0328 的 PCLK 驱动为 10 mA。可在「管理 → 系统设置 → 硬件自检」切换 DVP 检查画面。\n')
        notes+=('管理 → 系统设置 → 硬件自检 → SPK测试。可选默认音频、13 段中文和 5 段英文。建议从 2 档试听。\n'
                'DnVQE 默认开启，点击开关可对照。开启时高级页的加强压缩降低内置压缩阈值。\n'
                '基本页可调滤波器、截止频率、增益与限峰，右上角「高级音效设置」可调五段均衡和动态压缩。\n'
                '两页共用当前测试音频。播放参数保存后也用于 TTS、识别播报和 MIC 回放。\n')
    if sip:
        menu='管理 → 通信设置' if v2 else '菜单 → 通讯设置'
        notes+=('\n可视对讲（仅用于可信局域网）\n'
                f'{menu} → 可视对讲，可修改开关、接听 IP、SIP 端口、分机号和通话音量。\n'
                '默认开启，1001@192.168.31.57:5060，音量 4 档。保存后下次呼叫生效。\n'
                '首页按门铃呼叫，工厂门铃测试仍只控制本地输出。无远程开锁功能。\n'
                '接听端请使用 Ubuntu 图形桌面，准备 Python 3.8～3.12、python3-gi、GTK 3、ffplay、parec 和 paplay。\n'
                '在解压目录执行下列命令，将 --bind 和 --board 分别改为电脑和门口机的实际 IPv4 地址。\n'
                'python3 -B tools/sip_desk.py --bind 192.168.31.57 --board 192.168.31.83\n'
                '电脑显示等待窗口后再按门铃，点接听后启用电脑麦克风。修改接听端口时同步加上 --port 参数。\n')
        shutil.copyfile(UI/'tools/sip_desk.py',dest/'tools/sip_desk.py')
    (dest/'README.txt').write_text(notes.replace('\n','\r\n'),encoding='utf-8-sig')
    names=sorted(x.relative_to(dest).as_posix() for x in dest.rglob('*') if x.is_file())
    (dest/'SHA256SUMS').write_text(''.join(digest((dest/n).read_bytes()).hex()+'  '+n+'\n' for n in names))
    out=dest.with_name(dest.name+'_USB.zip')
    with zipfile.ZipFile(out,'w',zipfile.ZIP_DEFLATED,compresslevel=5) as z:
        for n in names+['SHA256SUMS']:
            z.write(dest/n,dest.name+'/'+n)
    with zipfile.ZipFile(out) as z:
        for n in names+['SHA256SUMS']:
            check(z.read(dest.name+'/'+n)==(dest/n).read_bytes(),'factory archive '+n)
    Path(str(out)+'.sha256').write_text(sha_file(out))
    print(sha_file(out))


def main():
    ap=argparse.ArgumentParser()
    ap.add_argument('--key',type=Path,required=True)
    ap.add_argument('--base',type=Path,default=BASE)
    ap.add_argument('--first',type=int,help='Also build a PC installation package at this version')
    ap.add_argument('--version',type=int,required=True)
    ap.add_argument('--output',type=Path,required=True)
    ap.add_argument('--recovery',type=Path,help='Installed recovery.spinand for subsequent upgrades')
    ap.add_argument('--factory-only',action='store_true',help='Build a PC USB image reusing --recovery')
    ap.add_argument('--root-hash',type=Path,help='Private file containing one SHA512-crypt hash')
    args=ap.parse_args()
    key=load_key(args.key)
    base=args.base.resolve()
    check(not (args.output.exists() and any(args.output.iterdir())), 'Use a new output directory')
    check(bool(args.first)!=bool(args.recovery),'Specify either --first or --recovery')
    check(not args.factory_only or args.recovery,'--factory-only requires --recovery')
    check(0<args.version<=0xffffffff,'Invalid version')
    check(not args.first or 0<args.first<args.version,'Version order')
    xml=ET.parse(base/'partition_spinand.xml').getroot()
    check(xml.attrib['type']=='spinand' and
          [(x.attrib['label'],int(x.attrib['size_in_kb'])) for x in xml]==LAYOUT,'Unexpected baseline')
    check(all('#define '+x+' 1' in (UI/'build/board/ky50_features.h').read_text() for x in
              ['KY50_LCD_RST_K13','KY50_WIFI_EN_K15','KY50_ENABLE_PALM','KY50_ENABLE_FACE',
               'KY50_ENABLE_FINGERPRINT']), 'Build the K13/K15 application first')
    WORK.mkdir(parents=True,exist_ok=True)
    dest=args.output.resolve()
    dest.mkdir(exist_ok=True,parents=True)
    with tempfile.TemporaryDirectory(dir=WORK) as temp:
        w=Path(temp)
        (w/'trust.h').write_text('static const unsigned char ky_public_key[32]='+cbytes(public_key(key))+';\n')
        v2='#define KY50_UI_VERSION 2' in (UI/'build/board/ky50_features.h').read_text().splitlines()
        boot=stage_boot(w,base,v2)
        (w/'old.sqsh').write_bytes(squash(raw(base/'rootfs.spinand')))
        root=w/'root'
        run('unsquashfs','-d',root,w/'old.sqsh',stdout=sp.DEVNULL)
        if args.root_hash or ROOT_HASH.exists():
            install_root_hash(root,args.root_hash or ROOT_HASH)
        else:
            print('WARNING: retaining the root password from the base image')
        run(ARM+'strip','-o',root/'system/ky50-ui/ky50_ui',UI/'ky50_ui')
        for target,(src,marker) in RUNTIME.items():
            check(marker in src.read_bytes(),'Missing runtime update, rebuild '+str(src))
            shutil.copyfile(src,root/target)
        (root/'system/ky50-ui/run.sh').chmod(0o755)
        if args.first or args.factory_only:
            uboot=(UB/'build'/NAME/'u-boot.bin').read_bytes()
            check(b'cvi_update || ky50_boot' in uboot and b'8192K(RECOVERY),1024K(UPSTATE)' in uboot,
                  'Build the recovery FIP first')
        if args.first:
            rec=make_recovery(w,root)
            factory(w,base,args.first,rec,make_root(w,root,args.first,rec),
                    dest/('ky50_k13_k15_recovery_'+str(args.first)))
        else:
            rec=raw(args.recovery)
            run(UT/'dumpimage','-T','flat_dt','-p','1','-o',w/'init.gz',save_rec(w,rec))
            check(public_key(key) in gzip.decompress((w/'init.gz').read_bytes()),'Wrong recovery key')
        ubi=make_root(w,root,args.version,rec)
        if args.factory_only:
            factory(w,base,args.version,rec,ubi,dest/('ky50_k13_k15_online_'+str(args.version)))
            return
        out=dest/'KY50_UPDATE.zip'
        write_zip(out,encode(args.version,boot,ubi,key))
        Path(str(out)+'.sha256').write_text(sha_file(out))
        print(sha_file(out))


def save_rec(w,rec):
    path=w/'recovery.itb'
    path.write_bytes(rec)
    return path


if __name__=='__main__':
    main()

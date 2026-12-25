"""Generate only the text masks used by the initramfs. No panel driver or LVGL needed."""
from PIL import Image, ImageFont, ImageDraw
import sys

messages = {
    'TITLE':'U 盘固件升级',
    'USB':'正在检测 U 盘',
    'SIGN':'正在验证升级包签名',
    'CHECK':'正在读取并校验固件',
    'TIMEOUT':'读盘超时，未写入系统，即将返回',
    'RETRY':'读盘超时，请用原升级盘重启',
    'ROOT':'正在写入系统并校验',
    'BOOT':'正在写入内核并校验',
    'FINISH':'升级成功，即将重启',
    'WAIT':'请插入原升级 U 盘',
    'CANCEL':'未写入系统，即将返回',
    'VERSION':'目标版本不一致，即将返回',
    'CHANGED':'升级包标识不一致，即将返回',
    'LOCKED':'升级未完成，等待原升级包',
    'FAIL':'写入失败，请检查串口日志',
    'WARN':'请保持供电，勿拔出 U 盘',
    'STOP':'恢复环境异常，请联系维护人员',
}
if '--online' in sys.argv:
    messages.update({'SWITCH':'正在准备升级环境', 'RETURN':'准备失败，未写入系统，即将重启',
                     'INTERRUPT':'写入失败，请保留原盘并重新上电',
                     'VERIFY':'正在校验写入结果'})
with open(sys.argv[1],'w') as f:
    for name,text in messages.items():
        size = 32 if name=='TITLE' else 24
        font=ImageFont.truetype('/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc',size,index=2)
        im=Image.new('L',(448,52))
        draw=ImageDraw.Draw(im)
        draw.text(((448-font.getsize(text)[0])//2,(52-size)//2-size//4),text,font=font,fill=255)
        assert im.getbbox()[2]<448
        print('static const unsigned char msg_'+name+'[]={',file=f)
        for row in range(52):
            print(','.join(str(v) for v in im.crop((0,row,448,row+1)).tobytes())+',',file=f)
        print('};',file=f)
    if '--online' in sys.argv:
        font=ImageFont.truetype('/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc',30,index=2)
        print('static const unsigned char digits[11][32*44]={',file=f)
        for text in '0123456789%':
            im=Image.new('L',(32,44))
            ImageDraw.Draw(im).text(((32-font.getsize(text)[0])//2,-3),text,font=font,fill=255)
            print('{'+','.join(map(str,im.tobytes()))+'},',file=f)
        print('};',file=f)

#!/usr/bin/env python3
"""Bundle host LVGL renders into an offline HTML review sheet."""
from pathlib import Path
from base64 import b64encode
import subprocess
import sys

sections = {
    "开机与通行": "boot:开机 home:首页·以太网 home-wifi:首页·Wi-Fi home-dual:首页·双网 home-disconnected:首页·离线 standby:时钟待机 menu:管理中心 pin:密码输入 qr:扫码 bell:呼叫中 call:视频通话 pass:识别通过 fail:识别未通过",
    "人员管理": "users-icons:登记方式图标 users-all:五种方式与长字段 registered:登记卡和密码 users:未登记方式 form:人员资料 form-dates:起止时间 methods:验证方式 search:人员搜索 employee:输入工号 name:姓名输入 manage:批量管理 manage-icons:批量管理与图标",
    "资料与验证": "role:管理员权限 validity:有效期 card-register:登记门禁卡 pin-register:设置密码 registered-way:维护验证方式 remove-person:删除人员 remove-last:末位管理员确认 admin:管理提示 admin-pass:验证通过",
    "门禁与考勤": "door:门禁设置 door-bottom:门禁时段入口 group:时段组设置 week:每周通行时段 slot-edit:编辑时段 delay:开门延时 alarm:报警与门磁 port:外设接口 attendance:考勤设置 department:部门管理 shift:排班设置 rules:识别规则",
    "信息与数据": "record:信息查询 logs:通行记录 filter:记录筛选 count:登记统计 info:设备信息 data:数据管理",
    "通信与升级": "net:通信设置 eth-dhcp:有线自动获取 eth-static:有线手动设置 eth-wait:等待获取地址 wlan:无线网络 wlan-key:输入密码 wlan-symbols:输入符号 wlan-online:连接成功 wlan-forget:忘记网络 sip:可视对讲配置 sip-saved:对讲配置已保存 usb:U盘工具 upload:U盘上传 download:U盘下载 upgrade:固件升级",
    "系统设置": "system:系统设置 time:日期与时间 light:显示与补光 sound:声音与响铃 bio:生物识别 test:硬件自检",
    "自检子页": "tamper:防拆报警 speaker:喇叭 mic:麦克风 tts:语音合成 rtc:RTC测试 wiegand:韦根测试 rs485:RS485 rs232:RS232 uart:串口1 usb-host:USB主机 wifi:无线自检",
    "其他状态": "boot-early:引导首帧 boot-motion:应用启动动画 offline:离线未校时 no-camera:等待摄像头 users-empty:暂无人员 license-required:设备未授权 license-network:网络未连接 license-pending:申请授权中 license-verified:已授权 home-no-hand-status:首页叠层 camera-no-hand-status:预览叠层 communication:通信入口 factory-lights-off:关灯 factory-lights-on:开灯 factory-lights-unavailable:补光不可用 factory-rtsp-on:推流开启 factory-rtsp-off:推流关闭"
}
src, out = map(Path,sys.argv[1:3])
screens = out/'screens'
screens.mkdir(parents=True,exist_ok=True)
body = []
for i,(title,items) in enumerate(sections.items()):
    body.append(f'<section id="s{i}"><h2>{title}</h2><div class="grid">')
    for item in items.split():
        file, label = item.split(':')
        png = subprocess.check_output(['ffmpeg','-v','error','-i',str(src/(file+'.ppm')),
                                       '-f','image2pipe','-vcodec','png','-frames:v','1','-'])
        (screens/(file+'.png')).write_bytes(png)
        encoded = b64encode(png).decode()
        body.append(f'<button><img loading="lazy" width="480" height="854" alt="{label}" src="data:image/png;base64,{encoded}">{label}</button>')
    body.append('</div></section>')
html = '''<!doctype html><html lang="zh-CN"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>KY50 · 晴屿 V2-01 界面预览</title>
<style>
*{box-sizing:border-box}body{margin:auto;background:#eef4fb;color:#14355c;font:16px/1.6 system-ui,sans-serif}
header,main,nav{max-width:1320px;margin:auto;padding:0 4vw}header{padding-top:36px}
h1{font-size:32px;margin:0}strong{color:#1956b9;letter-spacing:.14em;font-size:14px}
p{color:#52667e}nav{display:flex;gap:18px;overflow:auto;position:sticky;top:0;background:#eef4fbf7;
border-bottom:1px solid #dae2ee;padding-block:15px;white-space:nowrap}a{color:#1956b9;text-decoration:none}
section{scroll-margin-top:78px;margin:30px auto 56px}.grid{display:grid;gap:24px 18px;grid-template-columns:repeat(auto-fill,minmax(min(210px,41vw),1fr))}
button{border:0;padding:0;color:inherit;cursor:zoom-in;background:none;font:inherit}
img{background:white;display:block;width:100%;height:auto;border-radius:14px;box-shadow:0 3px 15px #14284415;margin:0 auto 10px}
button:hover img,button:focus-visible img{outline:2px solid #1956b9}
dialog{padding:0;border:0;cursor:zoom-out;background:none}dialog::backdrop{background:#06152ee0}
dialog img{width:auto;margin:0;max-height:92vh;max-width:94vw;object-fit:contain}
</style>
<header><strong>KY50 / 五寸门禁终端</strong><h1>晴屿 V2-01</h1>
<p>LVGL 9.6.0　·　480 × 854　·　主机渲染预览<br>
点击截图可放大。画面使用交接包示例图和本机测试数据。硬件自检结果以实板为准。</p></header>
<nav>'''
html += ''.join(f'<a href="#s{i}">{label}</a>' for i,label in enumerate(sections))
html += '</nav><main>'+''.join(body)+'''</main><dialog><img alt="放大预览"></dialog>
<script>const box=document.querySelector('dialog')
document.querySelectorAll('button').forEach(b=>b.onclick=()=>{
box.firstChild.src=b.firstChild.src;box.firstChild.alt=b.firstChild.alt;box.showModal()})
box.onclick=()=>box.close()</script></html>'''
(out/'KY50_UI_V2.html').write_text(html,encoding='utf-8')
tiles = ['boot','home','standby','menu','users-icons','form','system','test']
subprocess.run(['ffmpeg','-v','error','-f','image2pipe','-vcodec','ppm','-i','pipe:0',
                '-vf','scale=360:-1,tile=4x2:padding=12:margin=12:color=0xdde5f3',
                '-frames:v','1','-y',str(out/'KY50_UI_V2.png')],
               input=b''.join((src/(n+'.ppm')).read_bytes() for n in tiles),check=True)
print('Preview screens',html.count('<button>'))

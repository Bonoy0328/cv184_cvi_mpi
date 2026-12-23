#include "factory_ports.h"
#include "ports_ui.h"
#include "ui_theme.h"
#include <stdio.h>
#include <string.h>

static lv_obj_t *result, *baud, *send, *tx, *rx, *sent, *text, *hex;
static lv_obj_t *usb_type, *usb_id, *usb_size;

static void update(lv_obj_t *label,const char *value)
{
    if(strcmp(lv_label_get_text(label),value))lv_label_set_text(label,value);
}

static lv_obj_t *button(lv_obj_t *root,int x,int w,const char *name,
                        lv_event_cb_t cb,enum ui_action id)
{
    lv_obj_t *b=theme_button(root,x,733,w,84,cb,id);
    theme_text(b,name,0,25,w-2,&ky50_font_24,TEXT);
    return b;
}

static void serial_page(lv_obj_t *root,enum ui_page page,lv_event_cb_t cb)
{
    int j6=page==UI_UART1,rs485=page==UI_RS485;
    theme_text(root,j6?"串口1测试 (J6)":rs485?"RS485测试":"RS232测试",82,82,316,&ky50_font_24,TEXT);
    theme_text(root,j6?"J6   3 TX   /   4 RX   /   2 GND":
               rs485?"J19   11 A   /   9 B   /   13 GND":"J19   17 TX   /   19 RX   /   13 GND",
               14,164,452,&ky50_font_20,ACCENT);
    theme_text(root,j6?"3.3 V TTL，测试前断开 4G 模组":
               rs485?"共用 UART3，请断开 RS232":"共用 UART3，请断开 RS485",
               12,205,456,&ky50_font_20,MUTED);
    lv_obj_t *rate=theme_button(root,24,256,432,74,cb,UI_ACTION_BAUD);
    theme_text(rate,"切换波特率",0,22,176,&ky50_font_20,TEXT);
    baud=theme_text(rate,"9600   8N1",176,22,254,&ky50_font_20,ACCENT);
    lv_obj_t *card=theme_box(root,24,350,432,246,LIST,255,20);
    tx=theme_text(card,"发送  0 B",0,16,432,&ky50_font_20,MUTED);
    sent=theme_text(card,"--",0,52,432,&ky50_font_24,TEXT);
    theme_box(card,20,103,392,1,LINE,255,0);
    rx=theme_text(card,"接收  0 B",0,117,432,&ky50_font_20,MUTED);
    text=theme_text(card,"--",6,156,420,&ky50_font_20,TEXT);
    hex=theme_text(card,"--",6,196,420,&ky50_font_20,ACCENT);
    result=theme_text(root,"正在打开串口",12,619,456,&ky50_font_24,ACCENT);
    theme_text(root,rs485?"回环需要对端原样回发，请勿短接 A/B":
                  j6?"回环可连接 J6 的 3、4 脚":"回环可连接 J19 的 17、19 脚",
                  8,671,464,&ky50_font_20,MUTED);
    button(root,24,208,"清空记录",cb,UI_ACTION_SERIAL_CLEAR);
    send=button(root,248,208,"发送测试",cb,UI_ACTION_SERIAL_SEND);
    theme_primary(send);
    lv_obj_add_state(send,LV_STATE_DISABLED);
}

void ui_serial_update(const struct serial_report *r)
{
    static const char *const states[]={
        [SER_READY]="串口已打开，等待收发", [SER_BUSY]="串口或引脚被占用",
        [SER_UNAVAILABLE]="串口不可用", [SER_IO_ERROR]="串口读写失败",
        [SER_SENDING]="正在发送", [SER_WAIT]="已发送，等待回环",
        [SER_MATCH]="回环校验通过", [SER_TIMEOUT]="已发送，未收到匹配回包",
        [SER_RESERVED]="小核占用 UART1，需更新固件"
    };
    enum ui_page page=ui_current_page();
    if(page!=UI_RS485 && page!=UI_RS232 && page!=UI_UART1)return;
    char line[56];
    snprintf(line,sizeof(line),"%u   8N1",r->baud);
    update(baud,line);
    snprintf(line,sizeof(line),"发送  %u B",r->tx);
    update(tx,line);
    snprintf(line,sizeof(line),"接收  %u B",r->rx);
    update(rx,line);
    update(sent,r->sent[0]?r->sent:"--");
    update(text,r->text[0]?r->text:"--");
    snprintf(line,sizeof(line),"HEX   %s",r->hex[0]?r->hex:"--");
    update(hex,line);
    update(result,states[r->state]);
    int error=r->state==SER_BUSY||r->state==SER_UNAVAILABLE||r->state==SER_IO_ERROR||r->state==SER_RESERVED;
    int waiting=r->state==SER_SENDING||r->state==SER_WAIT;
    lv_obj_set_style_text_color(result,lv_color_hex(error||r->state==SER_TIMEOUT?ERROR_FG:
                                r->state==SER_MATCH?ONLINE:ACCENT),0);
    lv_obj_set_state(send,LV_STATE_DISABLED,error||waiting);
    lv_obj_set_state(lv_obj_get_parent(baud),LV_STATE_DISABLED,waiting||r->state==SER_RESERVED);
}

static const char *device_type(unsigned type)
{
    switch(type) {
    case 1:return "音频设备";
    case 2:return "通讯设备";
    case 3:return "HID 输入设备";
    case 6:return "图像设备";
    case 7:return "打印机";
    case 8:return "USB 存储设备";
    case 14:return "视频设备";
    default:return "USB 设备";
    }
}

void ui_usb_update(const struct usb_report *r)
{
    static const char *const states[]={
        [USB_NO_HOST]="USB Host 不可用", [USB_EMPTY]="等待插入设备",
        [USB_FOUND]="USB 设备已识别", [USB_DISK_WAIT]="等待存储设备就绪",
        [USB_DISK_READ]="正在读取 U 盘", [USB_DISK_OK]="U 盘读取通过",
        [USB_DISK_ERROR]="U 盘读取失败", [USB_DISK_TIMEOUT]="U 盘读取超时"
    };
    if(ui_current_page()!=UI_USB_HOST)return;
    char line[64];
    update(result,states[r->state]);
    lv_obj_set_style_text_color(result,lv_color_hex(
        r->state==USB_NO_HOST||r->state==USB_DISK_ERROR||r->state==USB_DISK_TIMEOUT?ERROR_FG:
        r->state==USB_FOUND||r->state==USB_DISK_OK?ONLINE:ACCENT),0);
    update(usb_type,r->count?device_type(r->type):"--");
    if(r->count)snprintf(line,sizeof(line),"%04X  /  %04X",r->vid,r->pid);
    update(usb_id,r->count?line:"--");
    if(r->mib)snprintf(line,sizeof(line),"%llu MiB",(unsigned long long)r->mib);
    update(usb_size,r->mib?line:"--");
}

static lv_obj_t *usb_field(lv_obj_t *root,int y,const char *title)
{
    lv_obj_t *card=theme_box(root,24,y,432,94,LIST,255,16);
    theme_text(card,title,0,32,162,&ky50_font_20,MUTED);
    return theme_text(card,"--",156,31,268,&ky50_font_24,TEXT);
}

void ports_page(lv_obj_t *root,enum ui_page page,lv_event_cb_t cb)
{
    if(page!=UI_USB_HOST) {serial_page(root,page,cb);return;}
    theme_text(root,"USB Host测试",82,82,316,&ky50_font_24,TEXT);
    lv_obj_t *status=theme_box(root,24,174,432,144,CARD,255,20);
    theme_text(status,"J8   /   USB Host",0,22,432,&ky50_font_20,MUTED);
    result=theme_text(status,"正在检测",0,73,432,&ky50_font_24,ACCENT);
    usb_type=usb_field(root,340,"设备类型");
    usb_id=usb_field(root,448,"VID / PID");
    usb_size=usb_field(root,556,"存储容量");
    theme_text(root,"一次只接一个设备，U 盘只读测试",12,677,456,&ky50_font_20,MUTED);
    theme_primary(button(root,24,432,"重新检测",cb,UI_ACTION_USB_RESCAN));
}

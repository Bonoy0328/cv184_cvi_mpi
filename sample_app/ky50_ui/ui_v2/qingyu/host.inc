/* KY50 adapter. The read-only pack lives for the lifetime of the executable.
 * Check it once, never re-hash 2 MiB while navigating between settings. */
#include "host.h"
__asm__(".pushsection .rodata.qy_pack,\"a\"\n"
        ".balign 4\nqy_assets:\n"
        ".incbin \"ui_v2/qingyu/assets.bin\"\n"
        "qy_end:\n.popsection\n");
extern const uint8_t qy_assets[],qy_end[];
static lv_image_dsc_t icons[sizeof(images)/sizeof(images[0])];

bool qy_init(void)
{
    if((uintptr_t)qy_end-(uintptr_t)qy_assets!=PACK_SIZE || ((uintptr_t)qy_assets&3) ||
       pack_checksum(qy_assets,PACK_SIZE)!=QY_PACK_CRC32)return false;
    load_images(icons,qy_assets);
    return true;
}
const lv_image_dsc_t *qy_image(unsigned index)
{
    return index<sizeof(icons)/sizeof(*icons)?&icons[index]:NULL;
}
lv_obj_t *qy_node(unsigned index)
{
    return u.root && index<u.layout->count?u.v.items[index]:NULL;
}
lv_obj_t *qy_page(lv_obj_t *parent,gate_page_t page,const gate_options_t *options)
{
    if(u.root||!parent||!icons[0].data||(unsigned)page>=GATE_PAGE_COUNT)return NULL;
    u.opt=*options;
    u.managed=true;
    u.img=icons;
    u.theme=GATE_BAY;
    strcpy(u.time,"--:--");
    u.root=box(parent,0,0,480,854,0,0);
    lv_obj_add_event_cb(u.root,deleted,LV_EVENT_DELETE,NULL);
    draw_page(page);
    return u.root;
}
void qy_boot_frame(unsigned ms)
{
    if(gate_current()==GATE_BOOT)animate(ms>2800?2800:(int)ms);
}
void qy_video_ready(bool ready)
{
    if(gate_current()!=GATE_HOME)return;
    paint(u.root,ready ? 0 : 0xff102844);
    set_visible(u.v.no_video,!ready);
}
void qy_network(bool online)
{
    if(!u.root)return;
    /* No independent physical lock position feedback on KY50. Never infer it
     * from a relay command, door contact or authentication result. */
    set_visible(u.v.wifi,online);
    set_visible(u.v.offline,!online);
}

void qy_clear_time(void)
{
    if(!u.root||!u.v.clock)return;
    strcpy(u.time,"--:--");
    u.date[0]=0;
    lv_label_set_text(u.v.clock,u.time);
    lv_label_set_text(u.v.date,"");
}

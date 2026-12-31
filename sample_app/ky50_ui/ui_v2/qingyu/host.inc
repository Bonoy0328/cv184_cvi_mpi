/* KY50 adapter. The read-only pack lives for the lifetime of the executable.
 * Check it once, never re-hash 2 MiB while navigating between settings. */
#include "host.h"
#include "ui_theme.h"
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
/* V2-01 exports centered boxes sized to the prototype strings. Anchor the
 * setting columns to the card edges, including substituted and live values. */
static void align_settings(void)
{
    const node_t *layout=nodes+u.layout->start;
    if(u.layout->count<=5||layout[5].kind!=UI_SCROLL)return;
    for(unsigned i=6;i<u.layout->count;i++){
        const node_t *n=&layout[i];
        if(n->parent!=6||n->kind!=UI_TEXT)continue;
        Obj *label=u.v.items[i];
        if(!label)continue;
        int right=n->x+n->w;
        if(n->x==33||n->x==18){
            lv_obj_set_x(label,n->x==33?43:30);
            lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_LEFT,0);
        }else if(right==415||right==447){
            /* With/without a chevron. Leave space for the widest value. */
            lv_obj_set_x(label,right-10-n->w);
            lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_RIGHT,0);
        }
    }
}
lv_obj_t *qy_page(lv_obj_t *parent,gate_page_t page,const gate_options_t *options)
{
    if(u.root||!parent||!icons[0].data||(unsigned)page>=GATE_PAGE_COUNT)return NULL;
    u.opt=*options;
    u.managed=true;
    u.img=icons;
    u.theme=GATE_BAY;
    strcpy(u.time,page==GATE_HOME?"--:--:--":"--:--");
    u.root=box(parent,0,0,480,854,0,0);
    lv_obj_add_event_cb(u.root,deleted,LV_EVENT_DELETE,NULL);
    draw_page(page);
    if(page==GATE_HOME){
        /* Keep the 39 px clock and reserve a fixed slot for seconds. */
        lv_obj_set_width(u.v.clock,176);
        lv_obj_set_x(u.v.date,195);
    }
    if(page==GATE_HOME || page==GATE_STANDBY){
        /* KY50 has no lock position feedback. Use the rightmost slot for
         * the active network, keeping the template's lock indicators hidden. */
        bool home=page==GATE_HOME;
        int right=home?444:435;
        u.v.ethernet=theme_icon(u.root,&art_lan,right,home?41:49,home?0xffffff:0x14355c);
        lv_obj_set_x(u.v.wifi,right-(home?12:15));
        lv_obj_set_x(u.v.offline,right-40);
        set_visible(u.v.ethernet,false);
    }
    align_settings();
    return u.root;
}
void qy_boot_frame(unsigned ms)
{
    if(gate_current()!=GATE_BOOT)return;
    animate(ms>2800?2800:(int)ms);
    /* Keep the completed logo still and pulse the bar during longer loads. */
    if(ms>2800){
        unsigned phase=(ms-2800)%1400;
        unsigned pulse=phase<700?phase:1400-phase;
        lv_opa_t opacity=(lv_opa_t)(255-120*pulse/700);
        if(lv_obj_get_style_bg_opa(u.v.progress,0)!=opacity)
            lv_obj_set_style_bg_opa(u.v.progress,opacity,0);
    }
}
void qy_video_ready(bool ready)
{
    if(gate_current()!=GATE_HOME)return;
    paint(u.root,ready ? 0 : 0xff102844);
    set_visible(u.v.no_video,!ready);
}
void qy_network(bool ethernet,bool wifi)
{
    if(!u.v.ethernet)return;
    bool home=u.page==GATE_HOME;
    int cx=wifi?(home?406:391):(home?444:435);
    lv_obj_set_x(u.v.ethernet,cx-art_lan.header.w/2);
    set_visible(u.v.ethernet,ethernet);
    set_visible(u.v.wifi,wifi);
    set_visible(u.v.offline,!ethernet && !wifi);
}

void qy_clear_time(void)
{
    if(!u.root||!u.v.clock)return;
    strcpy(u.time,u.page==GATE_HOME?"--:--:--":"--:--");
    u.date[0]=0;
    lv_label_set_text(u.v.clock,u.time);
    lv_label_set_text(u.v.date,"");
}

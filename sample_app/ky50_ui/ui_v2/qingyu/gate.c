/* OEM access terminal, 480 x 854, LVGL 9.6.0 */
#include "gate.h"
#include <stdio.h>
#include <string.h>

#if LVGL_VERSION_MAJOR != 9 || LVGL_VERSION_MINOR != 6 || LVGL_VERSION_PATCH != 0
#error This implementation targets LVGL 9.6.0
#endif
typedef lv_obj_t Obj;
enum { UI_BOX, UI_TEXT, UI_SCROLL, UI_PART, UI_PROGRESS, UI_IMAGE, UI_CLOCK, UI_DATE,
       UI_PLACE, UI_TITLE, UI_WIFI, UI_LOCK, UI_RECEIPT, UI_MARK, UI_SWITCH, UI_KNOB };
typedef struct {
    uint8_t kind,parent;
    int16_t x,y,w,h;
    uint8_t radius,border;
    uint32_t color,line;
    uint16_t image;
    uint8_t size,left,part;
    const char *text,*action;
} node_t;
typedef struct {uint32_t offset; uint16_t w,h; uint8_t cf;} image_meta_t;
typedef struct {uint32_t bg,accent; uint16_t start,count;} page_meta_t;
#include "generated.inc"

typedef struct {
    Obj *items[MAX_NODES], *camera, *no_video, *clock, *date, *place, *wifi, *lock;
    Obj *ethernet, *offline, *open, *part[3], *title, *progress;
} view_t;
static struct {
    Obj *root;
    gate_theme_t theme;
    gate_options_t opt;
    gate_page_t page, stack[16];
    unsigned depth;
    const page_meta_t *layout;
    lv_image_dsc_t *img;
    bool managed;
    view_t v;
    lv_timer_t *boot;
    uint32_t start;
    unsigned hour,minute,second;
    bool online, locked, have_status;
    char time[sizeof "00:00:00"], date[64], place[80];
} u;

static void draw_page(gate_page_t page);
static void set_visible(Obj *o, bool show){
    if(!o)return;
    lv_obj_set_hidden(o,!show);
}
static void reset_style(Obj *o,int x,int y,int w,int h){
    lv_obj_remove_style_all(o);
    lv_obj_set_clickable(o,false);
    lv_obj_set_scrollable(o,false);
    lv_obj_set_size(o,w,h);
    lv_obj_set_pos(o,x,y);
}
static void paint(Obj *o,uint32_t argb){
    lv_obj_set_style_bg_color(o,lv_color_hex(argb&0xffffff),0);
    lv_obj_set_style_bg_opa(o,(lv_opa_t)(argb>>24),0);
}
static Obj *box(Obj *p,int x,int y,int w,int h,int radius,uint32_t c){
    Obj *o=lv_obj_create(p);
    reset_style(o,x,y,w,h);
    if(radius)lv_obj_set_style_radius(o,radius,0);
    if(c)paint(o,c);
    return o;
}
static Obj *pic(Obj *p,int x,int y,unsigned index){
    Obj *o=lv_image_create(p);
    const lv_image_dsc_t *image=&u.img[index];
    reset_style(o,x,y,image->header.w,image->header.h);
    lv_image_set_src(o,image);
    return o;
}
static Obj *label(Obj *p,int x,int y,int w,int h,int size,uint32_t c,const char *s,bool left){
    const lv_font_t *f=get_font(size);
    Obj *o=lv_label_create(p);
    reset_style(o,x,y+(h-f->line_height)/2,w,f->line_height);
    lv_obj_set_style_text_font(o,f,0);
    lv_obj_set_style_text_color(o,lv_color_hex(c&0xffffff),0);
    lv_obj_set_style_text_align(o,left?LV_TEXT_ALIGN_LEFT:LV_TEXT_ALIGN_CENTER,0);
    lv_label_set_long_mode(o,LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(o,s);
    return o;
}
const char *gate_key(gate_page_t page){
    return (unsigned)page<GATE_PAGE_COUNT?keys[page]:NULL;
}
gate_page_t gate_current(void){return u.root?u.page:GATE_PAGE_COUNT;}
static void clicked(lv_event_t *e){
    const char *s=lv_event_get_user_data(e);
    if(u.opt.event && u.opt.event(u.page,s,u.opt.ctx))return;
    if(!u.root)return;
    if(!strcmp(s,"back")){
        draw_page(u.depth?u.stack[--u.depth]:GATE_HOME);
        return;
    }
    gate_page_t next=GATE_PAGE_COUNT;
    if(!strncmp(s,"go:",3)){
        for(unsigned i=0;i<GATE_PAGE_COUNT;i++)if(!strcmp(s+3,keys[i])){next=(gate_page_t)i;break;}
    }else if(!strcmp(s,"new"))next=GATE_FORM;
    if(next==GATE_PAGE_COUNT||next==GATE_MENU||next==GATE_PASS)return;
    if(next<=GATE_HOME)u.depth=0;
    else if(u.depth<16)u.stack[u.depth++]=u.page;
    draw_page(next);
}
void gate_set_time(unsigned h,unsigned m,unsigned s,const char *date){
    if(!u.root||h>=24||m>=60||s>=60)return;
    bool show_seconds=u.managed && u.page==GATE_HOME;
    if(h!=u.hour||m!=u.minute||(show_seconds && s!=u.second)||u.time[0]=='-'){
        u.hour=h;u.minute=m;
        if(show_seconds)snprintf(u.time,sizeof u.time,"%02u:%02u:%02u",h,m,s);
        else snprintf(u.time,sizeof u.time,"%02u:%02u",h,m);
        if(u.v.clock)lv_label_set_text(u.v.clock,u.time);
    }
    if(date && strlen(date)<sizeof u.date && strcmp(date,u.date)){
        strcpy(u.date,date);
        if(u.v.date)lv_label_set_text(u.v.date,date);
    }
    u.second=s;
}
static void update_status(void){
    if(!u.have_status){
        set_visible(u.v.wifi,false);set_visible(u.v.offline,false);
        set_visible(u.v.open,false);set_visible(u.v.lock,false);return;
    }
    if(u.v.wifi)lv_obj_set_x(u.v.wifi,(u.page==GATE_HOME?394:376)-(u.locked?0:32));
    set_visible(u.v.wifi,u.online);set_visible(u.v.offline,!u.online);
    set_visible(u.v.lock,u.locked);set_visible(u.v.open,!u.locked);
}
void gate_set_status(const char *place,bool online,bool locked){
    if(!u.root)return;
    if(place && strlen(place)<sizeof u.place){
        strcpy(u.place,place);
        if(u.v.place)lv_label_set_text(u.v.place,u.place);
    }
    u.have_status=true;u.online=online;u.locked=locked;update_status();
}
bool gate_rgb(const lv_image_dsc_t *f){
    if(!u.v.camera)return false;
    if(f){
        int bpp=f->header.cf==LV_COLOR_FORMAT_RGB565?2:f->header.cf==LV_COLOR_FORMAT_RGB888?3:0;
        if(!bpp || !f->data || f->header.magic!=LV_IMAGE_HEADER_MAGIC ||
           f->header.w!=480||f->header.h!=854||f->header.stride<480*bpp||
           f->data_size<854u*f->header.stride)return false;
    }
    lv_image_set_src(u.v.camera,f);
    set_visible(u.v.camera,f!=NULL);set_visible(u.v.no_video,f==NULL);
    lv_obj_invalidate(u.v.camera);
    return true;
}
void gate_pin_length(unsigned length){
    if(gate_current()!=GATE_PIN)return;
    unsigned n=0;
    for(int i=0;i<u.layout->count;i++){
        const node_t *a=nodes+u.layout->start+i;
        if(a->kind!=UI_MARK)continue;
        Obj *o=u.v.items[i];
        const bool set=n++<length;
        paint(o,set?u.layout->accent:a->color);
        lv_obj_set_style_border_color(o,lv_color_hex((set?u.layout->accent:a->line)&0xffffff),0);
    }
}
bool gate_switch(const char *action,bool enabled){
    if(!u.root||!action)return false;
    bool match=false;
    for(int i=0;i+1<u.layout->count;i++){
        const node_t *a=nodes+u.layout->start+i;
        if(a->action)match=!strcmp(action,a->action);
        if(match && a->kind==UI_SWITCH && a[1].kind==UI_KNOB){
            paint(u.v.items[i],enabled?u.layout->accent:0xff8898a5);
            lv_obj_set_x(u.v.items[i+1],a->x+(enabled?28:4));
            paint(u.v.items[i+1],0xffffffff);
            set_visible(u.v.items[i],true);
            set_visible(u.v.items[i+1],true);
            return true;
        }
    }
    return false;
}
static unsigned ease(int t,int ms){
    if(t<=0)return 0;
    if(t>=ms)return 255;
    int n=(ms-t)*255/ms;
    return 255-(unsigned)(n*n*n/65025);
}
static void animate(int ms){
    for(int i=0;i<3;i++){
        const int16_t *d=motion[u.theme][i];
        int k=255-(int)ease(ms-d[5],d[6]);
        if(d[2])lv_image_set_rotation(u.v.part[i],d[2]*10*k/255);
        lv_obj_set_pos(u.v.part[i],136+d[0]*k/255,239+d[1]*k/255);
        lv_obj_set_style_image_opa(u.v.part[i],(lv_opa_t)(255-k),0);
    }
    int fade=(int)ease(ms-700,650);
    lv_obj_set_y(u.v.title,495+18*(255-fade)/255);
    lv_obj_set_style_text_opa(u.v.title,(lv_opa_t)fade,0);
    lv_obj_set_width(u.v.progress,6+154*ease(ms,2800)/255);
}
static void tick(lv_timer_t *timer){
    (void)timer;
    uint32_t elapsed=lv_tick_elaps(u.start);
    if(elapsed>=3000){gate_show(GATE_STANDBY);return;}
    if(!u.opt.reduced_motion)animate((int)elapsed);
}
static void stop_boot(void){
    if(u.boot){lv_timer_delete(u.boot);u.boot=NULL;}
}
static void draw_page(gate_page_t page){
    stop_boot();
    lv_obj_clean(u.root);
    memset(&u.v,0,sizeof u.v);
    u.page=page;
    u.layout=&deck[u.theme][page];
    paint(u.root,u.managed && page==GATE_HOME ? 0 : u.layout->bg);
    if(page==GATE_STANDBY){
        pic(u.root,0,0,wall[u.theme]);
    }
    if(page==GATE_HOME){
        u.v.camera=lv_image_create(u.root);
        reset_style(u.v.camera,0,0,480,854);
        set_visible(u.v.camera,false);
        u.v.no_video=label(u.root,0,396,480,55,23,0xffffff,"等待摄像头",false);
        pic(u.root,0,0,TOP_IMG);pic(u.root,0,709,BOTTOM_IMG);
    }
    const char *field=NULL;
    for(unsigned i=0;i<u.layout->count;i++){
        const node_t *a=nodes+u.layout->start+i;
        if(!a->kind && !a->w && !a->h)continue; /* empty device list slots */
        Obj *p=a->parent?u.v.items[a->parent-1]:u.root;
        Obj *o=NULL;
        if(a->action)field=a->action;
        if(a->text){
            const char *s=a->text;
            char receipt[112];
            if(a->kind==UI_CLOCK)s=u.time;
            else if(a->kind==UI_DATE)s=u.date;
            else if(a->kind==UI_PLACE)s=u.place;
            else if(a->kind==UI_RECEIPT){
                snprintf(receipt,sizeof receipt,"%s  %s",u.place,u.time);s=receipt;
            }else if(u.opt.text){
                const char *override=u.opt.text(page,field,i,s,u.opt.ctx);
                if(override)s=override;
            }
            int x=a->x,w=a->w;
            if(a->kind==UI_RECEIPT){x=50;w=380;}
            o=label(p,x,a->y,w,a->h,a->size,a->color,s,a->left!=0);
            if(a->kind==UI_CLOCK)u.v.clock=o;
            if(a->kind==UI_DATE)u.v.date=o;
            if(a->kind==UI_PLACE)u.v.place=o;
            if(a->kind==UI_TITLE){u.v.title=o;lv_obj_set_style_text_letter_space(o,5,0);}
        }else if(a->kind==UI_IMAGE||a->kind==UI_WIFI||a->kind==UI_LOCK||a->kind==UI_PART){
            o=pic(p,a->x,a->y,a->image);
            if(a->color!=255)lv_obj_set_style_image_opa(o,(lv_opa_t)a->color,0);
            if(a->kind==UI_PART){
                const int16_t *d=motion[u.theme][a->part];
                lv_image_set_pivot(o,d[3],d[4]);u.v.part[a->part]=o;
            }
            if(a->kind==UI_WIFI||a->kind==UI_LOCK){
                bool wifi=a->kind==UI_WIFI;
                int x=(page==GATE_HOME?346:334)+(wifi?0:60);
                uint32_t col=page==GATE_HOME?0xffffff:nodes[deck[u.theme][GATE_STANDBY].start].color;
                Obj *alt=label(p,x,a->y,60,a->h,19,col,wifi?"离线":"未上锁",false);
                if(wifi){u.v.wifi=o;u.v.offline=alt;}
                else {u.v.lock=o;u.v.open=alt;}
            }
        }else{
            o=box(p,a->x,a->y,a->w,a->h,a->radius,a->color);
            if(a->border){
                lv_obj_set_style_border_width(o,a->border,0);
                lv_obj_set_style_border_color(o,lv_color_hex(a->line&0xffffff),0);
                lv_obj_set_style_border_opa(o,(lv_opa_t)(a->line>>24),0);
            }
            if(a->kind==UI_PROGRESS)u.v.progress=o;
            if(a->kind==UI_SCROLL){
                lv_obj_set_clickable(o,true);
                lv_obj_set_scrollable(o,true);
                lv_obj_set_scroll_dir(o,LV_DIR_VER);
                lv_obj_set_scrollbar_mode(o,LV_SCROLLBAR_MODE_AUTO);
                lv_obj_set_style_bg_color(o,lv_color_hex(u.layout->accent&0xffffff),LV_PART_SCROLLBAR);
                lv_obj_set_style_bg_opa(o,90,LV_PART_SCROLLBAR);
                lv_obj_set_style_width(o,4,LV_PART_SCROLLBAR);
                lv_obj_set_style_pad_bottom(o,18,0);
            }
            if(a->action){
                lv_obj_set_clickable(o,true);
                lv_obj_add_event_cb(o,clicked,LV_EVENT_CLICKED,(void*)a->action);
                if(page!=GATE_STANDBY){
                    lv_obj_set_style_outline_width(o,2,LV_STATE_PRESSED);
                    lv_obj_set_style_outline_color(o,lv_color_hex(page==GATE_HOME?0xffffff:u.layout->accent&0xffffff),LV_STATE_PRESSED);
                    lv_obj_set_style_outline_opa(o,180,LV_STATE_PRESSED);
                }
            }
        }
#if !defined(QY_DESKTOP_FIXTURES) || !QY_DESKTOP_FIXTURES
        if(a->kind==UI_SWITCH || a->kind==UI_KNOB)set_visible(o,false);
#endif
        u.v.items[i]=o;
    }
    update_status();
    if(u.opt.bind){
        Obj *list = page==GATE_USERS ? u.v.items[17] : page==GATE_LOGS ? u.v.items[5] : NULL;
        u.opt.bind(page,list,u.opt.ctx);
    }
    if(page==GATE_BOOT){
        u.start=lv_tick_get();
        animate(u.opt.reduced_motion?2800:0);
        if(!u.managed)u.boot=lv_timer_create(tick,40,NULL);
    }
}
bool gate_show(gate_page_t page){
    if(!u.root||(unsigned)page>=GATE_PAGE_COUNT)return false;
    u.depth=0;
    draw_page(page);
    return true;
}
static void deleted(lv_event_t *e){
    (void)e;
    stop_boot();
    memset(&u,0,sizeof u);
}
void gate_destroy(void){if(u.root)lv_obj_delete(u.root);}
/* IEEE CRC-32 for accidental mixups. Verify firmware authenticity in the host. */
static uint32_t pack_checksum(const uint8_t *p,size_t n){
    static const uint32_t lut[16]={
        0x00000000u,0x1db71064u,0x3b6e20c8u,0x26d930acu,
        0x76dc4190u,0x6b6b51f4u,0x4db26158u,0x5005713cu,
        0xedb88320u,0xf00f9344u,0xd6d6a3e8u,0xcb61b38cu,
        0x9b64c2b0u,0x86d3d2d4u,0xa00ae278u,0xbdbdf21cu
    };
    uint32_t crc=0xffffffffu;
    while(n--){
        crc^=*p++;
        crc=(crc>>4)^lut[crc&15u];
        crc=(crc>>4)^lut[crc&15u];
    }
    return ~crc;
}
static void load_images(lv_image_dsc_t *img,const uint8_t *pack)
{
    for(size_t i=0;i<sizeof images/sizeof images[0];i++){
        const image_meta_t *m=images+i;
        lv_image_dsc_t *d=img+i;
        d->header.magic=LV_IMAGE_HEADER_MAGIC;
        d->header.w=m->w;d->header.h=m->h;
        d->header.cf=m->cf;
        d->header.stride=m->w*(m->cf==LV_COLOR_FORMAT_RGB565?2:4);
        d->data_size=d->header.stride*m->h;
        d->data=pack+m->offset;
    }
}
lv_obj_t *gate_create(lv_obj_t *parent,gate_theme_t theme,const uint8_t *pack,
                      size_t bytes,const gate_options_t *opt){
    if(u.root||!parent||!pack||bytes!=PACK_SIZE||((uintptr_t)pack&3u)||theme!=GATE_BAY)return NULL;
    if(pack_checksum(pack,bytes)!=QY_PACK_CRC32)return NULL;
    if(opt)u.opt=*opt;
    u.theme=theme;
    static lv_image_dsc_t standalone[sizeof(images)/sizeof(images[0])];
    load_images(standalone,pack);
    u.img=standalone;
    u.root=box(parent,0,0,480,854,0,0xff000000);
    lv_obj_add_event_cb(u.root,deleted,LV_EVENT_DELETE,NULL);
    u.place[0]=0;
    strcpy(u.time,"--:--");
    u.online=false;u.locked=false;
    gate_show(GATE_BOOT);
    return u.root;
}
#include "rows.inc"

#ifdef KY50_QY_PRODUCT
#include "host.inc"
#endif

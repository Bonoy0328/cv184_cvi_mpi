/* Qingyu V2-01: keep the supplied seven rows, edit on a modal layer. */
#include "screens.h"
#include "ui_theme.h"
#include <stdio.h>
#include <string.h>

enum field { BACK, SAVER, SLEEP, LCD, AUTO, WHITE, SENS, COUNT };
enum command { NEVER=10, ERASE, MINUS, PLUS, CANCEL, SAVE };
static const struct {
    const char *action,*label,*unit;
    int node,limit;
} items[COUNT]={
    {"set:0:1","界面返回"," 秒",10,3600},
    {"set:0:2","屏幕保护"," 秒",15,3600},
    {"set:0:3","睡眠时间"," 分钟",20,120},
    {"set:0:4","屏幕亮度","",25,255},
    {"set:1:1","自动补光","",31,1},
    {"set:1:2","补光亮度","",36,10},
    {"set:1:3","灵敏度","",41,255}
};
typedef lv_obj_t Obj;
static struct {
    Obj *shade,*number,*hint,*slider,*note;
    int field,value,replace;
} edit;
static int *setting(DisplayLight *s,int field)
{
    int *v[]={&s->back_s,&s->saver_s,&s->sleep_min,&s->lcd,&s->automatic,&s->white,&s->sensitivity};
    return v[field];
}
static void show_value(Obj *label,int index,int value)
{
    if(value<0)lv_label_set_text(label,"--");
    else if(!value)lv_label_set_text(label,"永不");
    else lv_label_set_text_fmt(label,"%d%s",value,items[index].unit);
}
static void refresh(void)
{
    DisplayLight s=*ui_light_config();
    for(int i=0;i<COUNT;i++){
        if(i==AUTO)continue;
        Obj *o=qy_node(items[i].node);
        lv_obj_set_x(o,229);lv_obj_set_width(o,176);
        lv_obj_set_style_text_align(o,LV_TEXT_ALIGN_RIGHT,0);
        show_value(o,i,*setting(&s,i));
        if(i==WHITE||i==SENS){
            lv_obj_set_clickable(qy_node(items[i].node-3),s.automatic);
            for(int j=-1;j<=1;j++)lv_obj_set_style_opa(qy_node(items[i].node+j),s.automatic?255:96,0);
        }
    }
    gate_switch(items[AUTO].action,s.automatic);
}
void light_page_open(void)
{
    memset(&edit,0,sizeof edit);
    edit.note=theme_text(qy_node(5),"",28,670,424,&ky_18,ERROR_FG);
    refresh();
}
static void message(const char *s,int error)
{
    lv_obj_set_style_text_color(edit.hint,lv_color_hex(error?ERROR_FG:MUTED),0);
    lv_label_set_text(edit.hint,s);
}
static void update(void)
{
    int k=edit.field;
    show_value(edit.number,k,edit.value);
    if(k==SENS)message("数值越大，越容易开启白光",0);
    else if(k==LCD)message("实时预览，取消可恢复原亮度",0);
    else if(k==WHITE)message("自动补光开启时的白光亮度",0);
    else {
        char text[96];
        snprintf(text,sizeof text,"1 ～ %d%s，或选择永不",items[k].limit,items[k].unit);
        message(text,0);
    }
    if(k==LCD && ui_light_preview(edit.value))message("背光调节失败，请检查驱动",1);
}
static void slide(lv_event_t *e)
{
    (void)e;
    edit.value=lv_slider_get_value(edit.slider);
    update();
}
static void key(lv_event_t *e)
{
    int id=(int)(intptr_t)lv_event_get_user_data(e);
    int k=edit.field,max=items[k].limit;
    if(id==CANCEL||id==SAVE){
        DisplayLight draft=*ui_light_config();
        if(id==SAVE){
            if(edit.value<0){message("请输入时间或选择永不",1);return;}
            *setting(&draft,k)=edit.value;
            if(!light_valid(&draft)){message("睡眠时间须晚于屏幕保护",1);return;}
            if(ui_light_commit(&draft)){message("设置失败，请重试",1);return;}
        }else if(k==LCD)ui_light_preview(draft.lcd);
        lv_obj_delete(edit.shade);
        edit.shade=NULL;
        refresh();
        return;
    }
    if(id==MINUS || id==PLUS){
        int v=edit.value+(id==PLUS?1:-1);
        if(v<1||v>max)return;
        lv_slider_set_value(edit.slider,v,LV_ANIM_OFF);
        edit.value=v;
    }else if(id==NEVER)edit.value=0;
    else if(id==ERASE)edit.value=edit.value>=10?edit.value/10:-1;
    else{
        int v=(edit.replace||edit.value<1?0:edit.value)*10+id;
        if(v<1||v>max){message("超出范围，请重新输入",1);return;}
        edit.value=v;
    }
    edit.replace=0;
    update();
}
static void button(Obj *parent,int x,int y,int w,const char *text,int id)
{
    Obj *b=theme_button(parent,x,y,w,64,key,id);
    if(id==SAVE)theme_primary(b);
    Obj *l=theme_text(b,text,0,0,w,&ky_23,id>=NEVER?PRIMARY:TEXT);
    lv_obj_center(l);
}
static Obj *level_slider(Obj *card,int y,int min,int max,int value,lv_event_cb_t cb)
{
    Obj *bar=lv_slider_create(card);
    lv_obj_remove_style_all(bar);
    lv_obj_set_pos(bar,116,y);lv_obj_set_size(bar,200,12);
    lv_slider_set_range(bar,min,max);
    lv_slider_set_value(bar,value,LV_ANIM_OFF);
    lv_obj_set_ext_click_area(bar,24);
    const int parts[]={LV_PART_MAIN,LV_PART_INDICATOR,LV_PART_KNOB};
    for(int i=0;i<3;i++){
        lv_obj_set_style_bg_color(bar,lv_color_hex(i?PRIMARY:LINE),parts[i]);
        lv_obj_set_style_bg_opa(bar,255,parts[i]);
        lv_obj_set_style_radius(bar,LV_RADIUS_CIRCLE,parts[i]);
    }
    lv_obj_set_style_pad_all(bar,10,LV_PART_KNOB);
    lv_obj_add_event_cb(bar,cb,LV_EVENT_VALUE_CHANGED,NULL);
    return bar;
}
static void build_editor(int k)
{
    int keypad=k<=SLEEP;
    int h=keypad?626:414;
    DisplayLight s=*ui_light_config();
    edit.field=k;edit.value=*setting(&s,k);edit.replace=1;
    edit.shade=theme_box(lv_screen_active(),0,0,480,854,TEXT,124,0);
    lv_obj_set_clickable(edit.shade,true);
    Obj *card=theme_box(edit.shade,24,(854-h)/2,432,h,CARD,255,24);
    theme_text(card,items[k].label,24,26,384,&ky_23,TEXT);
    theme_box(card,24,80,384,82,LIST,255,16);
    edit.number=theme_text(card,"",24,121-ky_31.line_height/2,384,&ky_31,PRIMARY);
    edit.hint=theme_text(card,"",12,179,408,&ky_18,MUTED);
    if(keypad){
        const char *labels[]={"1","2","3","4","5","6","7","8","9","永不","0","删除"};
        const int ids[]={1,2,3,4,5,6,7,8,9,NEVER,0,ERASE};
        for(int i=0;i<12;i++)button(card,24+i%3*132,224+i/3*75,120,labels[i],ids[i]);
    }else{
        button(card,24,237,62,"-",MINUS);
        button(card,346,237,62,"+",PLUS);
        edit.slider=level_slider(card,263,1,items[k].limit,edit.value,slide);
    }
    button(card,24,h-88,184,"取消",CANCEL);
    button(card,224,h-88,184,"保存",SAVE);
    update();
}
void light_page_action(const char *action)
{
    if(edit.shade)return;
    lv_label_set_text(edit.note,"");
    DisplayLight s=*ui_light_config();
    for(int k=0;k<COUNT;k++)if(!strcmp(action,items[k].action)){
        if(k==AUTO){
            s.automatic=!s.automatic;
            if(ui_light_commit(&s))lv_label_set_text(edit.note,"配置保存失败，请重试");
            refresh();
        }else if(k<AUTO||s.automatic)build_editor(k);
        return;
    }
}

/* Factory tests drive the outputs directly. Keep unsaved levels separate
 * from the system settings editor, including the manual white switch. */
static struct {
    Obj *number,*bar,*hint,*levels[10],*down,*up;
    int white,initial,current,min,max,failed;
    int (*apply)(int);
} test;

static int preset(int i)
{
    static const int lcd[]={1,64,128,192,255};
    return test.white?i+1:lcd[i];
}

static void test_update(int value)
{
    if(value<test.min || value>test.max)return;
    int error=(test.failed || value!=test.current) && test.apply(value);
    test.failed=error;
    if(!error)test.current=value;
    int v=test.current;
    lv_slider_set_value(test.bar,v,LV_ANIM_OFF);
    lv_obj_set_state(test.down,LV_STATE_DISABLED,v==test.min);
    lv_obj_set_state(test.up,LV_STATE_DISABLED,v==test.max);
    for(int i=0;i<(test.white?10:5);i++)theme_choice(test.levels[i],preset(i)==v);
    if(error)lv_label_set_text(test.number,"--");
    else if(!v)lv_label_set_text(test.number,"已关闭");
    else lv_label_set_text_fmt(test.number,"%d / %d",v,test.max);
    lv_obj_set_style_text_color(test.hint,lv_color_hex(error?ERROR_FG:MUTED),0);
    lv_label_set_text(test.hint,error?"亮度调节失败，请重试":"仅用于测试，退出后恢复");
}

static void test_change(lv_event_t *e)
{
    int id=(int)(intptr_t)lv_event_get_user_data(e);
    if(lv_event_get_code(e)==LV_EVENT_VALUE_CHANGED)test_update(lv_slider_get_value(test.bar));
    else if(id==MINUS || id==PLUS)test_update(test.current+(id==PLUS?1:-1));
    else if(id==CANCEL)test_update(test.white?0:test.initial);
    else test_update(preset(id));
}

static Obj *test_key(Obj *card,int x,int y,int w,const char *text,int id)
{
    Obj *b=theme_button(card,x,y,w,64,test_change,id);
    lv_obj_center(theme_text(b,text,0,0,w,&ky_23,TEXT));
    return b;
}

void light_test_open(Obj *root,int initial,int (*apply)(int))
{
    memset(&test,0,sizeof test);
    if(!apply || initial<0){
        theme_text(root,"设备不可用",24,300,432,&ky_23,ERROR_FG);
        return;
    }
    test.white=ui_current_page()==UI_WHITE_TEST;
    test.apply=apply;
    test.initial=test.current=initial;
    test.min=test.white?0:1;
    test.max=test.white?10:255;
    Obj *card=theme_box(root,24,108,432,274,CARD,255,22);
    theme_text(card,test.white?"当前白光亮度":"当前背光亮度",24,28,384,&ky_23,MUTED);
    test.number=theme_text(card,"",24,87,384,&ky_31,PRIMARY);
    test.down=test_key(card,24,173,62,"-",MINUS);
    test.up=test_key(card,346,173,62,"+",PLUS);
    test.bar=level_slider(card,199,test.min,test.max,initial,test_change);

    card=theme_box(root,24,404,432,244,CARD,255,22);
    theme_text(card,"快速选择",24,20,384,&ky_23,TEXT);
    for(int i=0;i<(test.white?10:5);i++){
        char text[12];snprintf(text,sizeof text,"%d",preset(i));
        test.levels[i]=test_key(card,24+i%5*78,74+i/5*80,72,text,i);
    }
    if(!test.white){
        /* A fixed grayscale strip lets the operator judge contrast at each level. */
        theme_box(card,23,161,386,52,LINE,255,0);
        for(int i=0;i<8;i++)theme_box(card,24+i*48,162,48,50,(i*255/7)*0x010101,255,0);
    }
    test.hint=theme_text(root,"",24,678,432,&ky_18,MUTED);
    theme_primary(test_key(root,24,742,432,test.white?"关闭白光":"恢复原亮度",CANCEL));
    test_update(initial);
}

void light_test_leave(enum ui_page next)
{
    if(!test.apply)return;
    int target=test.white && next!=UI_FACTORY?0:test.initial;
    int error=(test.failed || target!=test.current) && test.apply(target);
    if(error)ui_factory_status("亮度恢复失败，请检查驱动");
    printf("LIGHT test=%s last=%d restore=%d rc=%d\n",test.white?"white":"backlight",test.current,target,error);
    test.apply=NULL;
}

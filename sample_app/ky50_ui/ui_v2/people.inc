/* Included by user_ui.c to share enrollment, avatar validation and the IME. */
#include "ui_v2/screens.h"
#include "fingerprint.inc"
static char search_term[APP_NAME_BYTES];
static int people_filter;
static lv_obj_t *person_text(lv_obj_t *p,int x,int cy,int w,const char *s,const lv_font_t *font,uint32_t color)
{
    lv_obj_t *text=theme_text(p,s,x,cy-font->line_height/2,w,font,color);
    lv_obj_set_height(text,font->line_height);
    lv_obj_set_style_text_align(text,LV_TEXT_ALIGN_LEFT,0);
    lv_label_set_long_mode(text,LV_LABEL_LONG_MODE_DOTS);
    return text;
}
static void filter_people(lv_event_t *e)
{
    int id=(int)(intptr_t)lv_event_get_user_data(e);
    if(id==3)search_term[0]=0;
    else people_filter=id;
    ui_show(UI_USERS,0);
}

/* AppUser masks differ from gate_users(). Keep all five, in profile order. */
static const int method_order[]={0,1,3,4,2};
static const lv_image_dsc_t *method_icon(int type)
{
    static const unsigned icons[]={QY_FACE_ICON,QY_PALM_ICON,0,QY_CARD_ICON,QY_PIN_ICON};
    return type==2?&fingerprint_icon:qy_image(icons[type]);
}
static int method_icons(unsigned mask,const lv_image_dsc_t **icons)
{
    int n=0;
    for(unsigned j=0;j<5;j++){
        int type=method_order[j];
        if(mask&(1u<<type))icons[n++]=method_icon(type);
    }
    return n;
}

static void person_row(lv_obj_t *b,const AppUser *u,int row,int managing)
{
    int cy=managing?54:49;
    int end=managing?361:395;
    const char *warning=u->deleting?"删除待重试":
        u->face_state==CRED_MISSING||u->palm_state==CRED_MISSING||u->finger_state==CRED_MISSING?
        "需重新注册":NULL;
    const lv_image_dsc_t *icons[5];
    int count=method_icons(u->registered,icons);
    int pitch=count>3?31:36;
    int left=count?end-26-(count-1)*pitch:end;
    int limit=left-10;
    const char *name=*u->name?u->name:"未设置姓名";
    lv_point_t size;
    lv_text_get_size(&size,name,&ky_23,0,0,LV_COORD_MAX,LV_TEXT_FLAG_NONE);
    int badge=u->is_admin?82:0;
    /* A long name and the badge may share the space above the icons. */
    int lower=warning || (count && 74+size.x+badge>limit);
    int name_end=warning?end-114:lower?end:limit;
    for(int i=0;i<count;i++)
        theme_icon(b,icons[i],left+13+i*pitch,cy+(lower?17:0),ACCENT);
    if(warning){
        lv_obj_t *t=person_text(b,end-104,cy-16,104,warning,&gate_font_17,ERROR_FG);
        lv_obj_set_style_text_align(t,LV_TEXT_ALIGN_RIGHT,0);
    }
    show_avatar(b,u,row);
    int width=name_end-74-badge;
    person_text(b,74,cy-16,width,name,&ky_23,TEXT);
    if(u->is_admin){
        int x=74+LV_MIN(width,size.x)+9;
        lv_obj_t *chip=theme_box(b,x,cy-31,73,30,LIST,255,15);
        lv_obj_center(theme_text(chip,"管理员",0,0,73,&gate_font_17,PRIMARY));
    }
    char id[64];
    snprintf(id,sizeof id,"工号 %s",u->employee_id);
    person_text(b,74,cy+17,limit-74,id,&gate_font_17,MUTED);
    if(!managing)theme_icon(b,qy_image(QY_RIGHT),421,cy,MUTED);
}

static void people_page(void)
{
    lv_obj_set_style_bg_color(parent,lv_color_hex(CARD),0);
    theme_heading(parent,"人员管理",navigate,UI_MENU);
    if(data.ready){
        char count[16];snprintf(count,sizeof count,"(%d)",data.count);
        person_text(parent,221,44,73,count,&gate_font_21,MUTED);
    }
    lv_obj_t *b=button(parent,298,12,102,64,NULL,manage,0);
    theme_clear_button(b);
    lv_obj_center(theme_text(b,"管理",0,0,100,&gate_font_21,PRIMARY));
    b=button(parent,24,100,432,60,NULL,navigate,UI_USER_SEARCH);
    lv_obj_set_style_border_width(b,0,0);
    lv_obj_set_style_radius(b,18,0);
    lv_obj_set_style_bg_color(b,lv_color_hex(LIST),0);
    theme_icon(b,qy_image(QY_SEARCH),32,30,MUTED);
    person_text(b,60,30,288,*search_term?search_term:"搜索姓名或工号",
                *search_term?&ky_23:&gate_font_21,*search_term?TEXT:MUTED);
    if(*search_term){
        b=button(parent,378,101,76,58,NULL,filter_people,3);
        theme_clear_button(b);
        lv_obj_center(theme_text(b,"清空",0,0,74,&ky_18,ACCENT));
    }
    static const char *const tabs[]={"全部","管理员","普通用户"};
    for(int i=0;i<3;i++){
        b=button(parent,24+146*i,168,140,74,NULL,filter_people,i);
        theme_clear_button(b);
        lv_obj_center(theme_text(b,tabs[i],0,0,140,&gate_font_21,i==people_filter?PRIMARY:MUTED));
        if(i==people_filter)theme_box(b,51,69,38,5,PRIMARY,255,3);
    }
    theme_box(parent,24,242,432,1,LINE,255,0);
    lv_obj_t *list=theme_box(parent,0,243,480,490,CARD,255,0);
    lv_obj_set_scrollable(list,true);
    lv_obj_set_scroll_dir(list,LV_DIR_VER);
    int count=0;
    for(int i=0;i<data.count;i++){
        const AppUser *u=&data.users[i];
        if(people_filter && !!u->is_admin!=(people_filter==1))continue;
        if(*search_term && !strstr(u->name,search_term) && !strstr(u->employee_id,search_term))continue;
        b=button(list,24,98*count,432,98,NULL,open_user,u->local_id);
        theme_clear_button(b);
        person_row(b,u,count++,0);
        theme_box(b,0,97,432,1,LINE,255,0);
    }
    if(!count)theme_text(list,!data.ready?"人员库未就绪":data.count?"没有符合条件的人员":"暂无人员",8,196,464,&ky_23,MUTED);
    message_label=theme_text(parent,"",12,732,456,&ky_18,ACCENT);
    b=button(parent,24,758,432,72,NULL,add_user,0);
    theme_primary(b);
    lv_obj_set_style_border_width(b,0,0);
    lv_obj_set_style_radius(b,20,0);
    theme_icon(b,qy_image(QY_PLUS),162,36,0xffffff);
    person_text(b,184,36,168,"新增人员",&gate_font_25,0xffffff);
}

static lv_obj_t *profile_card(lv_obj_t *list,int y,int rows)
{
    return theme_box(list,24,y,432,rows*66,CARD,255,20);
}

static void profile_row(lv_obj_t *card,int row,const char *label,const char *value,
                        uint32_t color,lv_event_cb_t cb,int id,int arrow)
{
    lv_obj_t *b=button(card,0,row*66,432,66,NULL,cb,id);
    theme_clear_button(b);
    if(row)theme_box(b,18,0,396,1,LINE,255,0);
    person_text(b,18,33,132,label,&ky_23,TEXT);
    int two=strchr(value,'\n')!=NULL;
    const lv_font_t *font=two?&ky_18:&ky_23;
    lv_obj_t *text=person_text(b,154,33,230,value,font,color);
    lv_obj_set_style_text_align(text,LV_TEXT_ALIGN_RIGHT,0);
    if(two){
        lv_obj_set_style_text_line_space(text,0,0);
        lv_obj_set_height(text,2*font->line_height);
        lv_obj_set_y(text,33-font->line_height);
    }
    if(arrow)theme_icon(b,qy_image(QY_RIGHT),405,33,MUTED);
}

static void registration_type(lv_event_t *e);
/* A new person has already been saved. Offer all credentials without any
 * profile editing controls or another create/save action. */
static void types_page(void)
{
    theme_heading(parent,"选择注册方式",navigate,UI_USERS);
    message_label=theme_text(parent,"",10,703,460,&ky_18,ACCENT);
    const AppUser *u=selected_user();
    if(!u){message("用户不存在，请返回");return;}

    lv_obj_t *identity=theme_box(parent,24,106,432,108,CARD,255,20);
    show_avatar(theme_box(identity,20,0,60,108,CARD,0,0),u,0);
    person_text(identity,98,36,314,*u->name?u->name:"未设置姓名",&ky_23,TEXT);
    char id[64];snprintf(id,sizeof id,"工号 %s",u->employee_id);
    person_text(identity,98,72,314,id,&ky_18,MUTED);

    lv_obj_t *list=theme_box(parent,24,234,432,450,CARD,255,20);
    for(int j=0;j<5;j++){
        int i=method_order[j],enabled=registration_enabled[i];
        int registered=!!(u->registered&(1u<<i));
        lv_obj_t *row=button(list,0,j*90,432,90,NULL,registration_type,i);
        theme_clear_button(row);
        if(j)theme_box(row,18,0,396,1,LINE,255,0);
        theme_icon(row,method_icon(i),42,45,enabled||registered?ACCENT:MUTED);
        person_text(row,80,45,154,ways[i],&ky_23,TEXT);
        lv_obj_t *state=person_text(row,240,45,140,registered?"已登记":enabled?"登记":"暂未开放",
                                    &ky_23,registered?ONLINE:enabled?ACCENT:MUTED);
        lv_obj_set_style_text_align(state,LV_TEXT_ALIGN_RIGHT,0);
        if(enabled||registered)theme_icon(row,qy_image(QY_RIGHT),405,45,MUTED);
    }
    theme_primary(action_key(parent,24,758,432,72,"完成",navigate,UI_USERS));
}

static void profile_page(void)
{
    theme_heading(parent,"人员资料",navigate,UI_USERS);
    message_label=theme_text(parent,"",10,718,460,&ky_18,ACCENT);
    const AppUser *u=selected_user();
    if(!u){message("用户不存在，请返回");return;}
    lv_obj_t *list=theme_box(parent,0,90,480,625,BG,255,0);
    lv_obj_set_scrollable(list,true);lv_obj_set_scroll_dir(list,LV_DIR_VER);
    /* At the bottom start with the validity row, never half a role label. */
    lv_obj_set_style_pad_bottom(list,44,0);
    person_text(list,30,22,310,"基本信息",&ky_18,MUTED);
    lv_obj_t *card=profile_card(list,44,6);
    const char *const keys[]={"姓名","工号","管理员权限","有效期","门禁时段","部门"};
    char dates[80]="永久";
    if(u->valid_from||u->valid_until){
        stamp(dates,38,u->valid_from);strcat(dates,"\n");
        stamp(dates+strlen(dates),38,u->valid_until);
    }
    const char *const values[]={*u->name?u->name:"未设置姓名",u->employee_id,u->is_admin?"管理员":"普通用户",
        dates,group_label(1,u->profile),group_label(0,u->department)};
    for(int i=0;i<6;i++)profile_row(card,i,keys[i],values[i],MUTED,profile_field,i,1);
    person_text(list,30,467,310,"验证方式",&ky_18,MUTED);
    card=profile_card(list,493,5);
    for(int j=0;j<5;j++){
        int i=method_order[j],enabled=registration_enabled[i];
        int registered=!!(u->registered&(1u<<i));
        const char *s=registered?"已登记":enabled?"登记":"暂未开放";
        profile_row(card,j,ways[i],s,registered?ONLINE:enabled?ACCENT:MUTED,registration_type,i,enabled||registered);
    }
    danger(action_key(parent,24,758,432,70,"删除人员",remove_user,0));
}

/* Included by user_ui.c to share enrollment, avatar validation and the IME. */
#include "ui_v2/screens.h"
static char search_term[APP_NAME_BYTES];
static int people_filter;
static lv_obj_t *person_text(lv_obj_t *p,int x,int y,int w,const char *s,const lv_font_t *font,uint32_t color)
{
    lv_obj_t *text=theme_text(p,s,x,y,w,font,color);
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
static void people_page(void)
{
    lv_obj_set_style_bg_color(parent,lv_color_hex(CARD),0);
    theme_heading(parent,"人员管理",navigate,UI_MENU);
    lv_obj_t *b=button(parent,298,14,102,62,NULL,manage,0);
    theme_clear_button(b);
    theme_text(b,"管理",0,15,100,&ky_23,PRIMARY);
    b=button(parent,24,101,432,60,NULL,navigate,UI_USER_SEARCH);
    lv_obj_set_style_bg_color(b,lv_color_hex(0xf2f5fa),0);
    theme_icon(b,qy_image(QY_SEARCH),29,30,MUTED);
    person_text(b,56,14,292,*search_term?search_term:"搜索姓名或工号",&ky50_font_24,*search_term?TEXT:MUTED);
    if(*search_term){
        b=button(parent,378,102,76,58,NULL,filter_people,3);
        theme_clear_button(b);
        theme_text(b,"清空",0,15,74,&ky_18,ACCENT);
    }
    static const char *const tabs[]={"全部","管理员","普通用户"};
    for(int i=0;i<3;i++){
        b=button(parent,18+116*i,168,116,72,NULL,filter_people,i);
        theme_clear_button(b);
        theme_text(b,tabs[i],0,16,116,&ky_23,i==people_filter?PRIMARY:MUTED);
        if(i==people_filter)theme_box(b,36,66,44,5,PRIMARY,255,3);
    }
    lv_obj_t *list=theme_box(parent,0,242,480,475,CARD,255,0);
    lv_obj_set_scrollable(list,true);
    lv_obj_set_scroll_dir(list,LV_DIR_VER);
    int count=0;
    for(int i=0;i<data.count;i++){
        const AppUser *u=&data.users[i];
        if(people_filter && !!u->is_admin!=(people_filter==1))continue;
        if(*search_term && !strstr(u->name,search_term) && !strstr(u->employee_id,search_term))continue;
        b=button(list,24,100*count++,432,100,NULL,open_user,u->local_id);
        theme_clear_button(b);
        show_avatar(b,u);
        person_text(b,81,17,u->is_admin?125:205,*u->name?u->name:"未设置姓名",&ky50_font_24,TEXT);
        if(u->is_admin){
            lv_obj_t *chip=theme_box(b,207,17,76,30,LIST,255,8);
            theme_text(chip,"管理员",0,2,76,&ky_18,PRIMARY);
        }
        char id[64];
        snprintf(id,sizeof id,"工号 %s",u->employee_id);
        person_text(b,81,54,213,id,&ky_18,MUTED);
        if(u->deleting)person_text(b,290,37,108,"删除待重试",&ky_18,ERROR_FG);
        else if(u->face_state==CRED_MISSING||u->palm_state==CRED_MISSING||u->finger_state==CRED_MISSING)
            person_text(b,290,37,108,"需重新注册",&ky_18,ERROR_FG);
        else{
            int x=383;
            if(u->registered&CREDENTIAL_FINGER){theme_text(b,"指纹",x-44,38,44,&ky_18,ACCENT);x-=44;}
            if(u->registered&CREDENTIAL_PALM){theme_icon(b,qy_image(QY_PALM_ICON),x-15,50,ACCENT);x-=30;}
            if(u->registered&CREDENTIAL_FACE)theme_icon(b,qy_image(QY_FACE_ICON),x-15,50,ACCENT);
        }
        theme_icon(b,qy_image(QY_RIGHT),411,50,MUTED);
        theme_box(b,0,99,432,1,LINE,255,0);
    }
    if(!count)theme_text(list,!data.ready?"人员库未就绪":data.count?"没有符合条件的人员":"暂无人员",8,196,464,&ky_23,MUTED);
    message_label=theme_text(parent,"",12,717,456,&ky_18,ACCENT);
    theme_box(parent,0,745,480,1,LINE,255,0);
    b=button(parent,24,760,432,68,NULL,add_user,0);
    theme_primary(b);
    theme_icon(b,qy_image(QY_PLUS),160,34,0xffffff);
    person_text(b,182,18,190,"新增人员",&ky_23,0xffffff);
}

static void registration_type(lv_event_t *e);
static void profile_page(void)
{
    theme_heading(parent,"人员资料",navigate,UI_USERS);
    message_label=theme_text(parent,"",12,797,456,&ky_18,ACCENT);
    const AppUser *u=selected_user();
    if(!u){message("用户不存在，请返回");return;}
    person_text(parent,27,108,310,"基本信息",&ky_18,MUTED);
    lv_obj_t *card=theme_box(parent,24,148,432,228,CARD,255,21);
    const char *const keys[]={"姓名","工号","管理员权限"};
    const char *const values[]={*u->name?u->name:"未设置姓名",u->employee_id,u->is_admin?"管理员":"普通用户"};
    for(int i=0;i<3;i++){
        person_text(card,18,i*76+22,124,keys[i],&ky_23,TEXT);
        lv_obj_t *t=person_text(card,152,i*76+22,260,values[i],&ky50_font_24,MUTED);
        lv_obj_set_style_text_align(t,LV_TEXT_ALIGN_RIGHT,0);
        if(i)theme_box(card,18,i*76,396,1,LINE,255,0);
    }
    person_text(parent,27,393,310,"验证方式",&ky_18,MUTED);
    card=theme_box(parent,24,431,432,350,CARD,255,21);
    static const char *const ways[]={"人脸","掌静脉","指纹","门禁卡","密码"};
    static const int order[]={0,1,3,4,2};
    for(int j=0;j<5;j++){
        int i=order[j],enabled=i<=2 && registration_enabled[i];
        lv_obj_t *b=button(card,0,j*70,432,70,NULL,registration_type,i);
        theme_clear_button(b);
        if(j)theme_box(b,18,0,396,1,LINE,255,0);
        person_text(b,18,19,178,ways[i],&ky_23,TEXT);
        int registered=!!(u->registered&(1u<<i));
        const char *s=registered?"已登记":enabled?"登记":"暂未开放";
        lv_obj_t *t=person_text(b,203,19,171,s,&ky_23,registered?ONLINE:enabled?ACCENT:MUTED);
        lv_obj_set_style_text_align(t,LV_TEXT_ALIGN_RIGHT,0);
        if(enabled)theme_icon(b,qy_image(QY_RIGHT),402,35,MUTED);
    }
}

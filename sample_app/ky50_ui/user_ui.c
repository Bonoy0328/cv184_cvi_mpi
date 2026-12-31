#include "ky50_features.h"
#include "user_ui.h"
#include "ui_theme.h"
#include "ime.h"
#if KY50_UI_VERSION == 2
#include "ui_v2/screens.h"
#endif
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <limits.h>
#include <sys/stat.h>

static AccessSnapshot data;
static lv_obj_t *parent,*message_label,*employee_label,*name_area,*keyboard,*composition_label,*candidate_labels[5];
static lv_obj_t *progress_bar,*progress_label,*selected_label,*finger_round_label;
static enum ui_page current=UI_HOME;
/* Shared credential editors return to the page that launched them. */
static enum ui_page method_parent=UI_USER_TYPES;
static char employee[APP_EMPLOYEE_BYTES],name[APP_NAME_BYTES],composition[8];
static uint16_t selected_id=UINT16_MAX;
static uint8_t selected[APP_MAX_USERS];
static int chinese=1,upper,numeric,creating,ime_available;
static unsigned candidate_page,seen_event;
static int tts_level=4;
static enum tts_status tts_state;
static lv_obj_t *tts_keys[8], *tts_play_label;
static int tts_busy(void)
{
    return current==UI_TTS && (tts_state==TTS_SYNTH || tts_state==TTS_PLAYING || tts_state==TTS_STOPPING);
}
static lv_obj_t *button(lv_obj_t *p,int x,int y,int w,int h,const char *title,lv_event_cb_t cb,intptr_t id)
{
    lv_obj_t *o=theme_button(p,x,y,w,h,cb,id);
    if(title) {
        lv_obj_t *label=theme_text(o,title,0,0,w-4,&ky50_font_24,TEXT);
        lv_obj_center(label);
    }
    return o;
}
static void message(const char *s){if(message_label)lv_label_set_text(message_label,s);}
static int submit(AccessCommand *c)
{
    if(access_submit(c)){message("正在处理，请稍候");return -1;}return 0;
}
static void navigate(lv_event_t *e){ui_show((enum ui_page)(intptr_t)lv_event_get_user_data(e),0);}
static void heading(const char *title,enum ui_page back)
{
    theme_heading(parent,title,navigate,back);
    message_label=theme_text(parent,"",20,145,440,&ky50_font_20,ACCENT);
}
static AppUser *selected_user(void)
{
    for(int i=0;i<data.count;i++)if(data.users[i].local_id==selected_id)return &data.users[i];
    return NULL;
}
static void show_avatar(lv_obj_t *row,const AppUser *u,int index)
{
#if KY50_UI_VERSION == 2
    int cy=current==UI_USERS?49:54;
#else
    (void)index;
#endif
    char base[PATH_MAX],path[PATH_MAX],source[PATH_MAX+2];struct stat st;
    const char *directory=access_data_directory();
    if((u->registered&CREDENTIAL_FACE)&&*u->avatar&&*directory) {
        char dir[448];snprintf(dir,sizeof(dir),"%s/avatars",directory);
        if(realpath(dir,base)&&realpath(u->avatar,path)&&!strncmp(path,base,strlen(base))&&path[strlen(base)]=='/'&&
           !stat(path,&st)&&S_ISREG(st.st_mode)&&st.st_size>0&&st.st_size<=131072) {
            snprintf(source,sizeof(source),"S:%s",path);lv_image_header_t info;
            if(lv_image_decoder_get_info(source,&info)==LV_RESULT_OK&&info.w&&info.h&&info.w<=512&&info.h<=512) {
                lv_obj_t *image=lv_image_create(row);lv_image_set_src(image,source);
                int scale=256*56/(info.w>info.h?info.w:info.h);
#if KY50_UI_VERSION == 2
                lv_obj_set_pos(image,30-info.w*scale/512,cy-info.h*scale/512);
#else
                lv_obj_set_pos(image,12,16);
#endif
                lv_image_set_pivot(image,0,0);
                lv_image_set_scale(image,scale);return;
            }
        }
    }
#if KY50_UI_VERSION == 2
    if(current==UI_USERS||current==UI_USERS_MANAGE||current==UI_USER_TYPES){
        static const uint32_t bg[]={LIST,0xdaf2f0,0xecebfa},fg[]={PRIMARY,0x006961,0x5149ab};
        const char *str=*u->name?u->name:u->employee_id;
        char initial[5]={0};
        size_t bytes=strcspn(str,"\n");
        unsigned char c=(unsigned char)str[0];
        size_t n=c<128?1:c<224?2:c<240?3:4;
        if(n<=bytes)memcpy(initial,str,n);
        lv_obj_t *avatar=theme_box(row,0,cy-30,59,59,bg[index%3],255,30);
        lv_obj_t *letter=theme_text(avatar,initial,0,0,59,&ky_23,fg[index%3]);
        lv_obj_center(letter);
        return;
    }
#endif
    theme_icon(row,&art_users_row,41,48,ACCENT);
}
static const int registration_enabled[]={KY50_ENABLE_FACE,KY50_ENABLE_PALM,KY50_ENABLE_FINGERPRINT,1,1};
#if KY50_UI_VERSION == 1
static void types_text(unsigned mask,char *out,size_t n)
{
    static const char *names[]={"人脸","掌静脉","指纹","卡","密码"};out[0]=0;
    for(int i=0;i<5;i++)if(registration_enabled[i]&&(mask&(1u<<i))){size_t len=strlen(out);snprintf(out+len,n-len,"%s%s",len?" / ":"",names[i]);}
    if(!*out)snprintf(out,n,"未注册");
}
#endif
static unsigned selection_count(void){unsigned n=0;for(int i=0;i<APP_MAX_USERS;i++)n+=!!selected[i];return n;}
static void selection_changed(lv_event_t *e)
{
    unsigned id=(unsigned)(uintptr_t)lv_event_get_user_data(e);
    if(id>=APP_MAX_USERS)return;
    selected[id]=lv_obj_has_state(lv_event_get_target(e),LV_STATE_CHECKED);
    if(selected_label)lv_label_set_text_fmt(selected_label,"已选择 %u 人",selection_count());
}
static void open_user(lv_event_t *e)
{
    selected_id=(uint16_t)(uintptr_t)lv_event_get_user_data(e);
    ui_show(KY50_UI_VERSION==2?UI_USER_PROFILE:UI_USER_TYPES,0);
}
static void add_user(lv_event_t *e)
{
    (void)e;if(!data.ready){message("用户数据库尚未就绪");return;}
    employee[0]=name[0]=composition[0]=0;creating=0;ui_show(UI_USER_ID,0);
}
static void manage(lv_event_t *e){(void)e;memset(selected,0,sizeof(selected));ui_show(UI_USERS_MANAGE,0);}
#include "people_ui.inc"
static void delete_selected(lv_event_t *e)
{
    (void)e;AccessCommand c={.type=ACCESS_DELETE};
    if(data.busy){message("正在删除，请稍候");return;}
    for(int i=0;i<APP_MAX_USERS;i++)if(selected[i])c.ids[c.count++]=i;
    if(!c.count){message("请先勾选需要删除的用户");return;}
    int remaining=admin_count();
    for(int i=0;i<data.count;i++)if(data.users[i].is_admin&&selected[data.users[i].local_id])remaining--;
    confirm_action(c,admin_count()&&!remaining);
}
#if KY50_UI_VERSION == 2
#include "ui_v2/people.inc"
#endif
static void users_page(int managing)
{
#if KY50_UI_VERSION == 2
    if(!managing){people_page();return;}
#endif
    heading(managing?"管理用户":"用户管理",managing?UI_USERS:UI_MENU);
    if(managing) {
        selected_label=message_label;
        lv_obj_set_pos(message_label,23,149);
        lv_label_set_text_fmt(message_label,"已选择 %u 人",selection_count());
    } else {
        lv_obj_t *txt=theme_text(parent,"本机用户",23,165,142,&ky50_font_20,TEXT);
        lv_obj_set_style_text_align(txt,LV_TEXT_ALIGN_LEFT,0);
        lv_obj_t *count=theme_text(parent,"",234,165,223,&ky50_font_20,MUTED);
        lv_obj_set_style_text_align(count,LV_TEXT_ALIGN_RIGHT,0);
        lv_label_set_recolor(count,true);
        lv_label_set_text_fmt(count,"#6CCAFA %d# / %d",data.count,APP_MAX_USERS);
        lv_obj_set_pos(message_label,23,200);
        theme_box(parent,23,229,434,5,LINE,255,3);
        if(data.count>0) {
            int width=(434*data.count+APP_MAX_USERS-1)/APP_MAX_USERS;
            theme_box(parent,23,229,width,5,ACCENT,255,3);
        }
    }
    int top=managing?182:245;
    lv_obj_t *list=theme_box(parent,23,top,434,739-top,KY50_UI_VERSION==2?CARD:LIST,255,15);
    lv_obj_set_style_border_width(list,1,0);
    lv_obj_set_style_border_color(list,lv_color_hex(KY50_UI_VERSION==2?LINE:0x24415f),0);
    lv_obj_set_style_clip_corner(list,true,0);
    lv_obj_set_scrollable(list,true);lv_obj_set_scroll_dir(list,LV_DIR_VER);lv_obj_set_scrollbar_mode(list,LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_bg_color(list,lv_color_hex(ACCENT),LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(list,145,LV_PART_SCROLLBAR);
    if(!data.count) {
        int y=(739-top)/2-60;
        theme_icon(list,&art_users_empty,216,y,ACCENT);
        theme_text(list,data.ready?"暂无用户":"正在读取用户数据",5,y+60,422,&ky50_font_24,TEXT);
        if(data.ready && !managing)theme_text(list,"点击下方「添加用户」",5,y+108,422,&art_small,MUTED);
    }
    for(int i=0;i<data.count;i++) {
        AppUser *u=&data.users[i];
        lv_obj_t *row=button(list,0,i*108,432,108,NULL,open_user,u->local_id);
        lv_obj_set_style_bg_color(row,lv_color_hex(KY50_UI_VERSION==2?CARD:LIST),0);
        lv_obj_set_style_border_side(row,LV_BORDER_SIDE_BOTTOM,0);
        lv_obj_set_style_border_color(row,lv_color_hex(KY50_UI_VERSION==2?LINE:0x284260),0);
        lv_obj_set_style_radius(row,0,0);
        if(managing)lv_obj_set_clickable(row,false);
#if KY50_UI_VERSION == 2
        person_row(row,u,i,1);
#else
        show_avatar(row,u,i);
        lv_obj_t *n=theme_text(row,*u->name?u->name:"未设置姓名",82,8,managing?288:338,&ky50_font_24,TEXT);
        lv_obj_set_style_text_align(n,LV_TEXT_ALIGN_LEFT,0);lv_label_set_long_mode(n,LV_LABEL_LONG_DOT);
        char line[192];snprintf(line,sizeof(line),"ID  %s",u->employee_id);
        n=theme_text(row,line,82,39,managing?288:338,&ky50_font_20,MUTED);lv_obj_set_style_text_align(n,LV_TEXT_ALIGN_LEFT,0);lv_label_set_long_mode(n,LV_LABEL_LONG_DOT);
        types_text(u->registered,line,sizeof(line));
        if(u->deleting)snprintf(line,sizeof(line),"删除待重试");
        else if(KY50_ENABLE_FACE&&u->face_state==CRED_MISSING)snprintf(line,sizeof(line),"人脸需重新注册");
        else if(KY50_ENABLE_PALM&&u->palm_state==CRED_MISSING)snprintf(line,sizeof(line),"掌静脉需重新注册");
        n=theme_text(row,line,82,69,managing?288:338,&ky50_font_20,ACCENT);lv_obj_set_style_text_align(n,LV_TEXT_ALIGN_LEFT,0);
#endif
        if(managing) {
            lv_obj_t *check=lv_checkbox_create(row);lv_checkbox_set_text(check,"");lv_obj_set_pos(check,372,29);
            lv_obj_set_style_pad_all(check,8,0);lv_obj_set_style_pad_all(check,6,LV_PART_INDICATOR);
            lv_obj_set_style_bg_opa(check,LV_OPA_COVER,LV_PART_INDICATOR);
            lv_obj_set_style_bg_color(check,lv_color_hex(BG),LV_PART_INDICATOR);
            lv_obj_set_style_border_width(check,2,LV_PART_INDICATOR);
            lv_obj_set_style_border_color(check,lv_color_hex(MUTED),LV_PART_INDICATOR);
            lv_obj_set_style_radius(check,5,LV_PART_INDICATOR);
            lv_obj_set_style_bg_image_src(check,LV_SYMBOL_OK,LV_PART_INDICATOR|LV_STATE_CHECKED);
            lv_obj_set_style_bg_image_recolor(check,lv_color_hex(BG),LV_PART_INDICATOR|LV_STATE_CHECKED);
            lv_obj_set_style_bg_color(check,lv_color_hex(ACCENT),LV_PART_INDICATOR|LV_STATE_CHECKED);
            if(u->local_id<APP_MAX_USERS&&selected[u->local_id])lv_obj_add_state(check,LV_STATE_CHECKED);
            lv_obj_add_event_cb(check,selection_changed,LV_EVENT_VALUE_CHANGED,(void*)(uintptr_t)u->local_id);
        }
    }
    /* Footer is outside the scroll container and remains visible. */
    lv_obj_t *first=button(parent,23,749,210,81,NULL,managing?delete_selected:add_user,0);
    lv_obj_t *second=button(parent,247,749,210,81,NULL,managing?navigate:manage,UI_USERS);
    theme_primary(first);
    lv_obj_set_style_bg_color(second,lv_color_hex(SECONDARY),0);
    if(!managing) {
        theme_icon(first,&art_add,48,40,TEXT);
        theme_icon(second,&art_edit,48,40,TEXT);
    }
    theme_text(first,managing?"删除":"添加用户",managing?0:63,23,managing?208:118,&ky50_font_24,TEXT);
    theme_text(second,managing?"返回":"管理用户",managing?0:63,23,managing?208:118,&ky50_font_24,TEXT);

}
static void id_key(lv_event_t *e)
{
    int k=(int)(intptr_t)lv_event_get_user_data(e);size_t n=strlen(employee);
    if(k==10){if(n)employee[n-1]=0;}else if(k==11)employee[0]=0;
    else if(n<APP_EMPLOYEE_BYTES-1){employee[n]='0'+k;employee[n+1]=0;}
    lv_label_set_text(employee_label,*employee?employee:"请输入数字工号");message("");
}
static void confirm_id(lv_event_t *e)
{
    (void)e;if(!store_employee_valid(employee)){message("工号不能为空，只能输入数字");return;}
    if(current==UI_EMPLOYEE_EDIT){edit_field(FIELD_EMPLOYEE,employee,0);return;}
    for(int i=0;i<data.count;i++)if(!strcmp(data.users[i].employee_id,employee)){message("工号已存在，请重新输入");return;}
    composition[0]=0;candidate_page=0;ui_show(UI_USER_NAME,0);
}
static void id_page(void)
{
    enum ui_page back=current==UI_EMPLOYEE_EDIT?UI_USER_PROFILE:UI_USERS;
    heading("输入工号",back);
    lv_obj_t *field=theme_box(parent,24,186,432,112,CARD,255,14);
    employee_label=theme_text(field,*employee?employee:"请输入数字工号",16,22,400,&ky50_font_24,TEXT);
#if KY50_UI_VERSION == 2
    lv_obj_center(employee_label);
#endif
    theme_text(parent,"最多 32 位数字，保留前导零",20,306,440,&ky50_font_20,MUTED);
    static const char *keys[]={"1","2","3","4","5","6","7","8","9","删除","0","清空"};
    for(int i=0;i<12;i++) {
        lv_obj_t *key=button(parent,24+(i%3)*148,352+(i/3)*98,136,86,NULL,id_key,i<9?i+1:i==9?10:i==10?0:11);
        theme_key(key,keys[i],i==9);
    }
    button(parent,24,760,208,70,"返回",navigate,back);theme_primary(button(parent,248,760,208,70,"确认",confirm_id,0));
}
static const char *const lower_map[]={"q","w","e","r","t","y","u","i","o","p","\n","a","s","d","f","g","h","j","k","l","\n","大写","z","x","c","v","b","n","m","删除","\n","中/英","数字","空格","返回","确认",""};
static const char *const upper_map[]={"Q","W","E","R","T","Y","U","I","O","P","\n","A","S","D","F","G","H","J","K","L","\n","小写","Z","X","C","V","B","N","M","删除","\n","中/英","数字","空格","返回","确认",""};
static const char *const number_map[]={"1","2","3","4","5","6","7","8","9","0","\n","-","_",".","@","#","/","(",")","删除","\n","字母","空格","返回","确认",""};
static void update_candidates(void)
{
    if(!composition_label)return;
    lv_label_set_text_fmt(composition_label,numeric?"数字输入%s":upper?"大写英文%s":
                          chinese?"拼音：%s":"英文输入%s",chinese?composition:"");
    const char *candidates=ime_lookup(composition);
    for(unsigned i=0;i<5;i++){char c[5];ime_candidate(candidates,candidate_page*5+i,c);lv_label_set_text(candidate_labels[i],c);}
}
static void commit_text(const char *s)
{
    if(!name_area||tts_busy())return;
    lv_textarea_add_text(name_area,s);
    if(current==UI_TTS)ui_tts_state(TTS_IDLE);
    else if(current==UI_USER_NAME)app_utf8_copy(name,sizeof(name),lv_textarea_get_text(name_area));
}
static void choose_candidate(lv_event_t *e)
{
    if(tts_busy())return;
    char c[5];unsigned i=(unsigned)(uintptr_t)lv_event_get_user_data(e);
    if(!ime_candidate(ime_lookup(composition),candidate_page*5+i,c)){commit_text(c);composition[0]=0;candidate_page=0;update_candidates();}
}
static void candidate_move(lv_event_t *e)
{
    if(tts_busy())return;
    int delta=(int)(intptr_t)lv_event_get_user_data(e);
    if(delta<0){if(candidate_page)--candidate_page;}else if((candidate_page+1)*5<ime_count(ime_lookup(composition)))++candidate_page;
    update_candidates();
}
static void confirm_name(void)
{
#if KY50_UI_VERSION == 2
    if(current==UI_USER_SEARCH){
        if(*composition){message("请选择汉字，或切换英文输入");return;}
        app_utf8_copy(search_term,sizeof search_term,lv_textarea_get_text(name_area));
        ui_show(UI_USERS,0);return;
    }
#endif
    if(creating||data.busy){message("正在保存，请稍候");return;}
    if(*composition){message("请选择汉字，或切换英文输入");return;}
    app_utf8_copy(name,sizeof(name),lv_textarea_get_text(name_area));
    if(!store_name_valid(name)){message("姓名最多 32 个字符");return;}
    if(current==UI_PROFILE_TEXT){edit_field(FIELD_NAME,name,0);return;}
    if(current==UI_GROUP_TEXT){
        if(!*name){message("名称不能为空");return;}
        strcpy(draft.name,name);ui_show(UI_GROUP_EDIT,0);return;
    }
    AccessCommand c={.type=ACCESS_CREATE};strcpy(c.employee_id,employee);strcpy(c.name,name);
    if(!submit(&c)){creating=1;message("正在保存用户");}
}
static void name_key(lv_event_t *e)
{
    (void)e;
    if(current!=UI_TTS&&creating)return;
    unsigned key=lv_buttonmatrix_get_selected_button(keyboard);if(key==LV_BUTTONMATRIX_BUTTON_NONE)return;
    const char *s=lv_buttonmatrix_get_button_text(keyboard,key);if(!s)return;
    if(current==UI_TTS) {
        if(!strcmp(s,"返回")) {ui_show(UI_FACTORY,0);return;}
        if(tts_busy())return;
        if(!strcmp(s,"确认")) {
            if(!*composition) {message("请点击播放");return;}
            s="空格";
        }
    }
    if(!strcmp(s,"确认")){confirm_name();return;}
    if(current==UI_PROFILE_TEXT&&!strcmp(s,"返回")){ui_show(UI_USER_PROFILE,0);return;}
    if(current==UI_GROUP_TEXT&&!strcmp(s,"返回")){ui_show(UI_GROUP_EDIT,0);return;}
    if(current==UI_USER_SEARCH&&!strcmp(s,"返回")){ui_show(UI_USERS,0);return;}
    if(!strcmp(s,"返回")){app_utf8_copy(name,sizeof(name),lv_textarea_get_text(name_area));composition[0]=0;ui_show(UI_USER_ID,0);return;}
    if(!strcmp(s,"删除")) {
        size_t n=strlen(composition);if(n)composition[n-1]=0;else lv_textarea_delete_char(name_area);
        if(current==UI_TTS)ui_tts_state(TTS_IDLE);
        else if(current==UI_USER_NAME)app_utf8_copy(name,sizeof(name),lv_textarea_get_text(name_area));
        candidate_page=0;update_candidates();return;
    }
    if(!strcmp(s,"中/英")) {
        if(*composition){commit_text(composition);composition[0]=0;}
        chinese=!chinese;if(chinese&&!ime_available){chinese=0;message("拼音词典不可用，请使用英文");}
        upper=0;update_candidates();
    } else if(!strcmp(s,"大写")||!strcmp(s,"小写"))upper=!upper;
    else if(!strcmp(s,"数字")||!strcmp(s,"字母")) {
        if(*composition){commit_text(composition);composition[0]=0;}numeric=!numeric;update_candidates();
    } else if(!strcmp(s,"空格")) {
        if(*composition){char c[5];if(!ime_candidate(ime_lookup(composition),candidate_page*5,c)){commit_text(c);composition[0]=0;candidate_page=0;update_candidates();}}
        else commit_text(" ");
    } else if(chinese&&!numeric&&!upper&&s[0]>='a'&&s[0]<='z'&&!s[1]) {
        size_t n=strlen(composition);if(n<6){composition[n]=s[0];composition[n+1]=0;candidate_page=0;update_candidates();}
    } else {if(*composition){commit_text(composition);composition[0]=0;update_candidates();}commit_text(s);}
    lv_buttonmatrix_set_map(keyboard,numeric?number_map:upper?upper_map:lower_map);
    update_candidates();
}
static void text_editor(int speech)
{
    if(!speech) {
        if(current==UI_USER_SEARCH)heading("搜索人员",UI_USERS);
        else if(current==UI_GROUP_TEXT)heading(profiles?"时段组名称":"部门名称",UI_GROUP_EDIT);
        else heading("输入姓名",current==UI_PROFILE_TEXT?UI_USER_PROFILE:UI_USER_ID);
        theme_text(parent,current==UI_GROUP_TEXT?"名称最多 32 个字符":current==UI_USER_SEARCH?"输入姓名或工号，点击确认查询":"姓名可留空，支持中文、字母和数字",20,174,440,&ky50_font_20,MUTED);
    }
    name_area=lv_textarea_create(parent);lv_obj_set_pos(name_area,24,speech?150:218);lv_obj_set_size(name_area,432,speech?98:110);
    lv_obj_set_style_text_font(name_area,&ky50_font_24,0);lv_obj_set_style_text_color(name_area,lv_color_hex(TEXT),0);
    lv_obj_set_style_bg_opa(name_area,LV_OPA_COVER,0);lv_obj_set_style_radius(name_area,12,0);
    lv_obj_set_style_pad_all(name_area,12,0);lv_obj_set_style_border_width(name_area,1,0);
    lv_obj_set_style_border_color(name_area,lv_color_hex(LINE),0);
    lv_obj_set_style_border_width(name_area,2,LV_PART_CURSOR);lv_obj_set_style_border_color(name_area,lv_color_hex(ACCENT),LV_PART_CURSOR);
    lv_obj_set_style_bg_color(name_area,lv_color_hex(CARD),0);lv_textarea_set_max_length(name_area,speech?64:32);lv_textarea_set_text(name_area,speech?"":name);
    if(speech) {
        lv_textarea_set_placeholder_text(name_area,"请输入中文、英文或数字");
        lv_obj_set_style_text_color(name_area,lv_color_hex(MUTED),LV_PART_TEXTAREA_PLACEHOLDER);
    }
    lv_textarea_set_cursor_pos(name_area,LV_TEXTAREA_CURSOR_LAST);
    composition_label=theme_text(parent,"",24,speech?252:338,432,&ky50_font_20,ACCENT);
    int y=speech?288:380;
    button(parent,12,y,48,52,"<",candidate_move,-1);
    for(int i=0;i<5;i++) {lv_obj_t *b=button(parent,66+i*70,y,64,52,NULL,choose_candidate,i);candidate_labels[i]=theme_text(b,"",0,10,64,&ky50_font_24,TEXT);}
    button(parent,420,y,48,52,">",candidate_move,1);
    keyboard=lv_buttonmatrix_create(parent);lv_obj_set_pos(keyboard,8,speech?350:450);lv_obj_set_size(keyboard,464,speech?274:384);
    lv_obj_set_style_bg_color(keyboard,lv_color_hex(BG),0);lv_obj_set_style_border_width(keyboard,0,0);
    lv_obj_set_style_pad_all(keyboard,3,0);lv_obj_set_style_pad_gap(keyboard,5,0);
    lv_obj_set_style_text_font(keyboard,&ky50_font_20,LV_PART_ITEMS);lv_obj_set_style_text_color(keyboard,lv_color_hex(TEXT),LV_PART_ITEMS);
    lv_obj_set_style_bg_color(keyboard,lv_color_hex(CARD),LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(keyboard,LV_OPA_COVER,LV_PART_ITEMS);lv_obj_set_style_radius(keyboard,8,LV_PART_ITEMS);
    lv_obj_set_style_border_width(keyboard,1,LV_PART_ITEMS);lv_obj_set_style_border_color(keyboard,lv_color_hex(LINE),LV_PART_ITEMS);
    lv_obj_set_style_bg_color(keyboard,lv_color_hex(PRESSED),LV_PART_ITEMS|LV_STATE_PRESSED);
    lv_buttonmatrix_set_map(keyboard,numeric?number_map:upper?upper_map:lower_map);
    lv_obj_add_event_cb(keyboard,name_key,LV_EVENT_VALUE_CHANGED,NULL);
    if(!ime_available){chinese=0;message("拼音词典不可用，请使用英文");}
    update_candidates();
}
const char *ui_tts_text(void)
{
    return current==UI_TTS&&name_area?lv_textarea_get_text(name_area):"";
}
int ui_tts_level(void) { return tts_level; }
void ui_tts_state(enum tts_status state)
{
    if(current!=UI_TTS)return;
    tts_state=state;
    const char *text=state==TTS_SYNTH?"正在合成语音":state==TTS_PLAYING?"正在播放":
        state==TTS_DONE?"播放完成":state==TTS_FAILED?"合成或播放失败，请重试":
        state==TTS_STOPPING?"正在停止":state==TTS_TOO_LONG?"文字过长，请分次播放":"最多 64 个字符";
    message(text);
    lv_label_set_text(tts_play_label,tts_busy()?"停止":"播放");
    for(int i=0;i<8;i++) {
        theme_choice(tts_keys[i],i+1==tts_level);
        lv_obj_set_state(tts_keys[i],LV_STATE_DISABLED,tts_busy());
    }
}
static void tts_control(lv_event_t *e)
{
    int id=(int)(intptr_t)lv_event_get_user_data(e);
    if(tts_busy()) {
        if(!id&&tts_state!=TTS_STOPPING)ui_tts_request(1);
        return;
    }
    if(id<0) {
        lv_textarea_set_text(name_area,"");composition[0]=0;candidate_page=0;
        update_candidates();ui_tts_state(TTS_IDLE);
    } else if(id>0) {
        tts_level=id;ui_tts_state(TTS_IDLE);
    } else if(*composition)message("请先选择汉字或切换英文");
    else if(!*ui_tts_text() || strspn(ui_tts_text()," .-_@#/()")==strlen(ui_tts_text()))
        message("请先输入文字或数字");
    else ui_tts_request(0);
}
static void tts_page(void)
{
    chinese=1;numeric=upper=0;candidate_page=0;composition[0]=0;
    heading("",UI_FACTORY);
    theme_subtitle(parent,"TTS测试");
    lv_obj_set_y(message_label,704);
    text_editor(1);
    theme_text(parent,"音量",10,650,60,&ky50_font_20,TEXT);
    for(int i=0;i<8;i++) {
        char digit[]={(char)('1'+i),0};
        tts_keys[i]=button(parent,74+i*50,638,45,54,digit,tts_control,i+1);
    }
    button(parent,24,750,144,80,"清空",tts_control,-1);
    lv_obj_t *play=button(parent,180,750,276,80,NULL,tts_control,0);
    theme_primary(play);
    tts_play_label=theme_text(play,"",0,0,274,&ky50_font_24,TEXT);
    lv_obj_center(tts_play_label);
    ui_tts_state(TTS_IDLE);
}
static void registration_type(lv_event_t *e)
{
    way=(int)(intptr_t)lv_event_get_user_data(e);
    AppUser *u=selected_user();
    if(!u||u->deleting)return;
    if(u->registered&(1u<<way))ui_show(UI_WAY,0);
    else start_method(way,0);
}
static void start_method(int type,int replace)
{
    AppUser *u=selected_user();
    if(type==3||type==4){ui_show(type==3?UI_CARD_SET:UI_PIN_SET,0);return;}
    if(type>2 || !registration_enabled[type]){message(KY50_UI_VERSION==2?"此注册方式暂未开放":"此注册方式暂未实现");return;}
    if(!u||u->deleting){message("用户不可用");return;}

    if(type==2&&data.finger_offline){message("指纹模组不可用");return;}
    if(type==2?!data.finger_ready:type==0?!data.face_ready:!data.palm_ready){message("算法不可用");return;}
    enrollment_kind=type==2?CREDENTIAL_FINGER:type==0?CREDENTIAL_FACE:CREDENTIAL_PALM;
    AccessCommand c={.type=ACCESS_ENROLL,.local_id=u->local_id,.modality=enrollment_kind,.replace=replace};if(!submit(&c))ui_show(UI_PALM_ENROLL,0);
}
#if KY50_UI_VERSION == 1
static void types_page(void)
{
    heading("选择注册方式",UI_USERS);AppUser *u=selected_user();
    if(!u){message("用户不存在，请返回");return;}
    lv_obj_t *card=theme_box(parent,24,180,432,110,CARD,255,12);show_avatar(card,u,0);
    theme_text(card,*u->name?u->name:"未设置姓名",82,12,340,&ky50_font_24,TEXT);
    char id[64];snprintf(id,sizeof(id),"ID  %s",u->employee_id);theme_text(card,id,82,54,340,&ky50_font_20,MUTED);
    static const char *titles[]={"人脸","掌静脉","指纹","卡","密码"};
    int row=0;
    for(int i=0;i<5;i++) {
        if(!registration_enabled[i])continue;
        lv_obj_t *b=button(parent,24,316+row++*100,432,86,NULL,registration_type,i);
        theme_text(b,titles[i],22,26,150,&ky50_font_24,TEXT);
        theme_text(b,u->registered&(1u<<i)?"已注册":"点击注册",208,28,202,&ky50_font_20,ACCENT);
    }
}
#endif
static void enroll_page(void)
{
    heading(enrollment_kind==CREDENTIAL_FINGER?"指纹注册":enrollment_kind==CREDENTIAL_FACE?"人脸注册":"掌静脉注册",method_parent);
    if(enrollment_kind==CREDENTIAL_FINGER) {
        lv_obj_set_style_bg_color(parent,lv_color_hex(BG),0);
        lv_obj_set_style_bg_opa(parent,LV_OPA_COVER,0);
        theme_text(parent,"请使用同一手指完成5次按压",24,230,432,&ky50_font_24,TEXT);
        finger_round_label=theme_text(parent,"第1次 / 共5次",24,298,432,&ky50_font_24,ACCENT);
        progress_label=theme_text(parent,"0%",24,360,432,&ky50_font_24,TEXT);
        progress_bar=lv_bar_create(parent);lv_obj_set_pos(progress_bar,40,420);lv_obj_set_size(progress_bar,400,24);
        lv_bar_set_range(progress_bar,0,100);lv_bar_set_value(progress_bar,0,LV_ANIM_OFF);
        lv_obj_set_style_bg_color(progress_bar,lv_color_hex(LINE),0);
        lv_obj_set_style_bg_color(progress_bar,lv_color_hex(ACCENT),LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(progress_bar,LV_OPA_COVER,0);lv_obj_set_style_bg_opa(progress_bar,LV_OPA_COVER,LV_PART_INDICATOR);
        lv_obj_set_pos(message_label,28,492);lv_obj_set_width(message_label,424);
        theme_text(parent,"每次采集10帧\n采满后请抬起手指，保持离开2秒",28,630,424,&ky50_font_20,MUTED);
        theme_text(parent,"点击返回可取消本次注册",28,750,424,&ky50_font_20,MUTED);
        message("请将同一手指放在指纹采集区");return;
    }
    /* Transparent middle: the main RGB preview and IR-derived overlay remain
     * at full-screen coordinates. No additional inset or rescaling. */
    lv_obj_set_style_bg_opa(parent,0,0);
    theme_box(parent,0,0,480,174,BG,220,0); /* Place below existing heading objects. */
    lv_obj_move_to_index(lv_obj_get_child(parent,-1),0);
    lv_obj_t *bottom=theme_box(parent,0,674,480,180,BG,235,0);
    theme_text(bottom,enrollment_kind==CREDENTIAL_FINGER?"请保持同一手指在指纹采集区":enrollment_kind==CREDENTIAL_FACE?"请正对摄像头，并移开手掌":"请保持同一只手掌，手指朝上",12,10,456,&ky50_font_20,TEXT);
    progress_bar=lv_bar_create(bottom);lv_obj_set_pos(progress_bar,24,58);lv_obj_set_size(progress_bar,432,20);
    lv_bar_set_range(progress_bar,0,data.total>0?data.total:1);lv_bar_set_value(progress_bar,data.progress,LV_ANIM_OFF);
    lv_obj_set_style_bg_color(progress_bar,lv_color_hex(LINE),0);
    lv_obj_set_style_bg_color(progress_bar,lv_color_hex(ACCENT),LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(progress_bar,LV_OPA_COVER,0);lv_obj_set_style_bg_opa(progress_bar,LV_OPA_COVER,LV_PART_INDICATOR);
    lv_obj_set_style_radius(progress_bar,10,0);lv_obj_set_style_radius(progress_bar,10,LV_PART_INDICATOR);
    progress_label=theme_text(bottom,"准备采集",24,88,432,&ky50_font_24,TEXT);
    theme_text(bottom,"返回可取消本次注册",20,130,440,&ky50_font_20,MUTED);
    message(enrollment_kind==CREDENTIAL_FINGER?"正在准备指纹画面":"正在准备 RGB 画面和红外采集");
}
int user_ui_writing(void){return creating||waiting;}
void user_ui_before_page(enum ui_page next)
{
    if(next==UI_USER_TYPES||next==UI_USER_PROFILE)method_parent=next;
#if KY50_UI_VERSION == 2
    if(current==UI_USER_SEARCH||next==UI_USER_SEARCH){composition[0]=0;candidate_page=0;upper=numeric=0;chinese=1;}
    if(next==UI_MENU||next==UI_HOME){search_term[0]=0;people_filter=0;}
#endif
    if(current==UI_USER_NAME&&name_area)app_utf8_copy(name,sizeof(name),lv_textarea_get_text(name_area));
    if(current==UI_TTS){composition[0]=0;candidate_page=0;upper=numeric=0;chinese=1;}
    if(current==UI_PALM_ENROLL&&next!=UI_PALM_ENROLL){AccessCommand c={.type=ACCESS_CANCEL};access_submit(&c);}
    if(next==UI_PROFILE_TEXT||next==UI_GROUP_TEXT){composition[0]=0;candidate_page=0;upper=numeric=0;chinese=1;}
    if(next==UI_GROUP_LIST&&current==UI_DOOR){profiles=1;picking=0;}
    enter_context(next);
    current=next;parent=message_label=employee_label=name_area=keyboard=composition_label=progress_bar=progress_label=selected_label=finger_round_label=NULL;
    for(int i=0;i<5;i++)candidate_labels[i]=NULL;
}
int user_ui_build(lv_obj_t *root,enum ui_page next)
{
    parent=root;
#if KY50_UI_VERSION == 2
    if(next==UI_USER_PROFILE){profile_page();return 1;}
#endif
    if(people_page_build(next))return 1;
    if((next<UI_USERS||next>UI_USERS_MANAGE)&&next!=UI_TTS&&next!=UI_USER_SEARCH&&next!=UI_PROFILE_TEXT&&next!=UI_GROUP_TEXT&&next!=UI_EMPLOYEE_EDIT)return 0;
    if(!ime_available)ime_available=ime_load("assets/ime/pinyin.tsv")==0;
    switch(next){case UI_USERS:users_page(0);break;case UI_USERS_MANAGE:users_page(1);break;
    case UI_EMPLOYEE_EDIT:case UI_USER_ID:id_page();break;case UI_PROFILE_TEXT:case UI_GROUP_TEXT:case UI_USER_NAME:text_editor(0);break;
#if KY50_UI_VERSION == 2
    case UI_USER_SEARCH:text_editor(0);lv_textarea_set_text(name_area,search_term);break;
#endif
    case UI_TTS:tts_page();break;
    case UI_USER_TYPES:types_page();break;case UI_PALM_ENROLL:enroll_page();break;default:break;}
    return 1;
}
void user_ui_update(const AccessSnapshot *snapshot)
{
    int event_new=snapshot->event_sequence!=seen_event;
    if(snapshot->recognition_sequence!=data.recognition_sequence){
        admin_prompt_until=0;
        hide_previous_result=0;
    }
    data=*snapshot;
    if(event_new) {
        seen_event=data.event_sequence;
        waiting=0;
        if(number_label)number_update();
        if(data.event==ACCESS_EVENT_OPEN){
            if(data.event_epoch==ui_epoch&&current==UI_INPUT)ui_show(UI_HOME,0);
            return;
        }
        if(data.event==ACCESS_EVENT_DIRECTORY){
            if(current==UI_GROUP_EDIT||current==UI_CONFIRM){picking=0;ui_show(profiles?UI_GROUP_LIST:UI_DEPARTMENT,0);message(data.message);}
            return;
        }
        if(data.event==ACCESS_EVENT_UPDATED){
            if(current==UI_ROLE||current==UI_PERIOD||current==UI_GROUP_LIST||current==UI_EMPLOYEE_EDIT||
               current==UI_PROFILE_TEXT||current==UI_CONFIRM||current==UI_CARD_SET||current==UI_PIN_SET){
                ui_show(method_parent,0);message(data.message);
            }
            return;
        }
        if(data.event==ACCESS_EVENT_DELETED&&current==UI_CONFIRM){
            memset(selected,0,sizeof selected);ui_show(UI_USERS,0);message(data.message);return;
        }
        if(data.event==ACCESS_EVENT_CREATED) {
            selected_id=data.selected_id;creating=0;
            if(current==UI_USER_NAME){ui_show(UI_USER_TYPES,0);message(data.message);return;}
        } else if(data.event==ACCESS_EVENT_ENROLLED) {
            if(current==UI_PALM_ENROLL){ui_show(method_parent,0);message(data.message);return;}
        } else if(data.event==ACCESS_EVENT_DELETED||data.event==ACCESS_EVENT_ERROR) {
            creating=0;
            if(current==UI_USERS_MANAGE)memset(selected,0,sizeof(selected));
            if(current==UI_PALM_ENROLL&&!data.registering){ui_show(method_parent,0);message(data.message);return;}
        }
    }
    if(current==UI_USERS||current==UI_USERS_MANAGE) {
        ui_show(current,0);if(event_new)message(data.message);
    } else if(current==UI_PALM_ENROLL) {
        if(enrollment_kind==CREDENTIAL_FINGER) {
            int percent=data.total>0?data.progress*100/data.total:0;if(percent<0)percent=0;if(percent>100)percent=100;
            if(progress_bar)lv_bar_set_value(progress_bar,percent,LV_ANIM_OFF);
            if(progress_label)lv_label_set_text_fmt(progress_label,"%d%%",percent);
            if(finger_round_label)lv_label_set_text_fmt(finger_round_label,"第%d次 / 共5次",data.finger_enroll_press>0?data.finger_enroll_press:1);
        } else {
            if(progress_bar){lv_bar_set_range(progress_bar,0,data.total>0?data.total:1);lv_bar_set_value(progress_bar,data.progress,LV_ANIM_OFF);}
            if(progress_label)lv_label_set_text_fmt(progress_label,"注册进度  %d / %d",data.progress,data.total);
        }
        message(data.message);
    } else if(event_new)message(data.message);
}
void user_ui_shutdown(void)
{
    wipe_text(digits,sizeof digits);wipe_text(first_pin,sizeof first_pin);wipe_text(login_id,sizeof login_id);
    admin_prompt_until=0;session=0;ime_close();ime_available=0;
}
const char *user_ui_employee_text(void){return employee;}
const char *user_ui_name_text(void){return name_area?lv_textarea_get_text(name_area):name;}
const char *user_ui_composition(void){return composition;}

unsigned user_ui_enrollment_kind(void){return enrollment_kind;}

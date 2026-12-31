/* Shared people editors, verification and management session.
 * Only the UI thread touches these drafts. Secrets never enter a snapshot. */
#if KY50_UI_VERSION == 2
#define PEOPLE_FONT ky_23
#define PEOPLE_SMALL ky_18
#else
#define PEOPLE_FONT ky50_font_24
#define PEOPLE_SMALL ky50_font_20
#endif
static unsigned enrollment_kind=CREDENTIAL_PALM,ui_epoch;
static const char *const ways[]={"人脸","掌静脉","指纹","门禁卡","密码"};
static int way,session,waiting;
/* A management prompt never switches off normal door recognition. */
#define ADMIN_PROMPT_MS 2000u
static uint64_t admin_prompt_until;
static int hide_previous_result;
static int profiles,picking,weekday,edit_slot,period_end;
static AccessGroup draft;
static int64_t period[2];
static char digits[33],first_pin[33],login_id[33];
static int second;
static unsigned pin_ticket;
static lv_obj_t *number_label;
static AccessCommand confirmation;
static enum ui_page confirm_back;
static int extra_confirm;
static void start_method(int type,int replace);
static void wipe_text(char *v,size_t len){volatile char *p=v;while(len--)*p++=0;}
static int admin_count(void)
{
    int count=0;
    for(int i=0;i<data.count;i++)count+=data.users[i].is_admin;
    return count;
}
int user_ui_admin_tick(uint64_t now)
{
    if(admin_prompt_until&&now>=admin_prompt_until){
        admin_prompt_until=0;
        return 1;
    }
    return 0;
}
const char *user_ui_result(const AccessSnapshot *s,int *positive)
{
    *positive=s->matched>0;
    if(!admin_prompt_until)return hide_previous_result?"":s->recognition;
    *positive=s->ready;
    return s->ready?"请验证管理员":"人员库未就绪，请稍后重试";
}
enum ui_page user_ui_guard(enum ui_page page)
{
    uint64_t now=ui_monotonic_ms();
    switch(page){
    case UI_HOME:case UI_BOOT:case UI_STANDBY:session=0;return page;
    case UI_INPUT:case UI_BELL:case UI_QR:return page;
    default:break;
    }
    if(!session){
        if(!data.ready||(admin_count()&&
            !(current==UI_HOME&&page==UI_MENU&&access_take_admin(now)))){
            if(current==UI_HOME){
                hide_previous_result=1;
                admin_prompt_until=now+ADMIN_PROMPT_MS;
            }
            return UI_HOME;
        }
        session=1;
    }
    return page;
}
static void enter_context(enum ui_page page)
{
    admin_prompt_until=0;hide_previous_result=0;
    waiting=0;second=0;number_label=NULL;
    wipe_text(digits,sizeof digits);wipe_text(first_pin,sizeof first_pin);
    wipe_text(login_id,sizeof login_id);
    ui_epoch=access_context_set(page==UI_HOME||page==UI_STANDBY?CTX_DOOR:
        page==UI_INPUT?CTX_PIN:page==UI_DATA_CONFIRM?CTX_MAINTENANCE:
        page==UI_CARD_SET?CTX_BIND:page==UI_PIN_SET?CTX_SET_PIN:CTX_OFF);
}
static AccessCommand user_command(enum access_command_type type)
{
    const AppUser *u=selected_user();
    return (AccessCommand){.type=type,.local_id=selected_id,.record_id=u?u->record_id:0};
}
static void send_edit(AccessCommand *c)
{
    if(waiting||data.busy){message("正在处理，请稍候");return;}
    if(!submit(c)){waiting=1;message("正在处理，请稍候");}
}
void user_ui_card(const char *token)
{
    if(!data.ready||waiting)return;
    if(current!=UI_CARD_SET&&current!=UI_HOME&&current!=UI_STANDBY)return;
    AccessCommand c=user_command(ACCESS_CARD);
    app_utf8_copy(c.secret,sizeof c.secret,token);
    if(current==UI_CARD_SET)send_edit(&c);
    else access_submit(&c);
    wipe_text(c.secret,sizeof c.secret);
}
static void edit_field(enum user_field field,const char *text,int value)
{
    AccessCommand c=user_command(ACCESS_EDIT);
    c.field=field;c.value=value;
    if(text)app_utf8_copy(c.name,sizeof c.name,text);
    if(field==FIELD_PERIOD){c.from=period[0];c.until=period[1];}
    send_edit(&c);
}
static void people_heading(const char *title,enum ui_page back)
{
    theme_heading(parent,title,navigate,back);
    message_label=theme_text(parent,"",8,KY50_UI_VERSION==2?102:142,464,&PEOPLE_SMALL,ERROR_FG);
}
static lv_obj_t *action_key(lv_obj_t *p,int x,int y,int w,int h,const char *text,lv_event_cb_t cb,int id)
{
    lv_obj_t *b=button(p,x,y,w,h,NULL,cb,id);
    lv_obj_t *t=theme_text(b,text,0,0,w-10,&PEOPLE_FONT,TEXT);
    lv_obj_center(t);return b;
}
static void danger(lv_obj_t *b)
{
    theme_primary(b);lv_obj_set_style_bg_color(b,lv_color_hex(0xb93240),0);
    lv_obj_set_style_border_width(b,0,0);
}
static void confirm_action(AccessCommand c,int twice)
{
    confirmation=c;extra_confirm=twice;confirm_back=current;
    ui_show(UI_CONFIRM,0);
}
static void do_confirm(lv_event_t *e)
{
    (void)e;
    if(extra_confirm){extra_confirm=0;confirmation.confirmed=1;ui_show(UI_CONFIRM,0);return;}
    send_edit(&confirmation);
}
static void confirm_page(void)
{
    people_heading("操作确认",confirm_back);
    const char *what=confirmation.type==ACCESS_DELETE?"删除人员及全部验证方式":
        confirmation.type==ACCESS_REMOVE?"删除此验证方式":confirmation.type==ACCESS_GROUP?"删除此分组":"取消管理员权限";
    theme_box(parent,24,195,432,405,CARD,255,24);
    theme_text(parent,what,38,235,404,&PEOPLE_FONT,TEXT);
    char who[256];
    const AppUser *u=selected_user();
    if(confirmation.type==ACCESS_GROUP)snprintf(who,sizeof who,"%s",draft.name);
    else if(confirm_back==UI_USERS_MANAGE)snprintf(who,sizeof who,"共选择 %d 人",confirmation.count);
    else {
        snprintf(who,sizeof who,"%s",u&&*u->name?u->name:"未设置姓名");
        char line[60];snprintf(line,sizeof line,"工号 %s",u?u->employee_id:"");
        theme_text(parent,line,41,403,398,&PEOPLE_SMALL,MUTED);
        if(confirmation.type==ACCESS_REMOVE)theme_text(parent,ways[way],42,450,396,&PEOPLE_FONT,ERROR_FG);
    }
    lv_obj_t *label=theme_text(parent,who,48,300,384,&PEOPLE_FONT,TEXT);
    lv_obj_set_height(label,PEOPLE_FONT.line_height*2);
    lv_label_set_long_mode(label,LV_LABEL_LONG_MODE_DOTS);
    theme_text(parent,confirmation.confirmed?"最后一位管理员将被移除\n此后无需验证即可进入管理中心":
        extra_confirm?"涉及最后一位管理员，需再次确认":"此操作无法撤销",35,509,410,&PEOPLE_SMALL,ERROR_FG);
    action_key(parent,24,745,207,76,"取消",navigate,confirm_back);
    danger(action_key(parent,247,745,209,76,confirmation.confirmed?"再次确认":"确认",do_confirm,0));
}
#if KY50_UI_VERSION == 2
static void remove_user(lv_event_t *e)
{
    (void)e;const AppUser *u=selected_user();if(!u)return;
    AccessCommand c=user_command(ACCESS_DELETE);
    c.ids[0]=selected_id;c.count=1;
    confirm_action(c,u->is_admin&&admin_count()==1);
}
#endif
static void role_change(lv_event_t *e)
{
    int admin=(int)(intptr_t)lv_event_get_user_data(e);
    const AppUser *u=selected_user();if(!u)return;
    if(admin&&!u->registered){message("请先登记一种验证方式");return;}
    if(!admin&&u->is_admin&&admin_count()==1){
        AccessCommand c=user_command(ACCESS_EDIT);c.field=FIELD_ADMIN;
        confirm_action(c,1);return;
    }
    edit_field(FIELD_ADMIN,NULL,admin);
}
static void method_action(lv_event_t *e)
{
    if(!lv_event_get_user_data(e)){start_method(way,1);return;}
    const AppUser *u=selected_user();if(!u)return;
    if(u->is_admin&&u->registered==(1u<<way)){message("请先登记其他方式或取消管理员权限");return;}
    AccessCommand c=user_command(ACCESS_REMOVE);c.modality=1u<<way;
    confirm_action(c,0);
}
static const AccessGroup *group_items(int p){return p?data.directory.profile:data.directory.department;}
static int group_count(int p){return p?data.directory.profiles:data.directory.departments;}
static const char *group_label(int p,int id)
{
    if(!id)return p?"全天通行":"未分配";
    for(int i=0;i<group_count(p);i++)if(group_items(p)[i].id==id)return group_items(p)[i].name;
    return "请重新选择";
}
static void stamp(char *out,size_t n,int64_t utc)
{
    struct tm t;time_t seconds=utc+28800;
    if(utc&&gmtime_r(&seconds,&t))strftime(out,n,"%Y-%m-%d %H:%M",&t);
    else snprintf(out,n,"请选择");
}
#if KY50_UI_VERSION == 2
static void profile_field(lv_event_t *e)
{
    const AppUser *u=selected_user();if(!u||u->deleting)return;
    int field=(int)(intptr_t)lv_event_get_user_data(e);
    switch(field){
    case FIELD_EMPLOYEE:strcpy(employee,u->employee_id);ui_show(UI_EMPLOYEE_EDIT,0);break;
    case FIELD_NAME:strcpy(name,u->name);ui_show(UI_PROFILE_TEXT,0);break;
    case FIELD_ADMIN:ui_show(UI_ROLE,0);break;
    case FIELD_PERIOD:period[0]=u->valid_from;period[1]=u->valid_until;ui_show(UI_PERIOD,0);break;
    default:profiles=field==FIELD_PROFILE;picking=1;ui_show(UI_GROUP_LIST,0);break;
    }
}
#endif
static int date_number(const char *s,int64_t *utc)
{
    if(strlen(s)!=12)return 0;
    int y,m,d,h,i;
    if(sscanf(s,"%4d%2d%2d%2d%2d",&y,&m,&d,&h,&i)!=5||y<2000||y>2099||m<1||m>12||h>23||i>59)return 0;
    int days=0;
    for(int a=1970;a<y;a++)days+=365+(a%4==0&&(a%100!=0||a%400==0));
    int md[]={31,28+(y%4==0),31,30,31,30,31,31,30,31,30,31};
    if(d<1||d>md[m-1])return 0;
    for(int a=1;a<m;a++)days+=md[a-1];
    *utc=((int64_t)(days+d-1)*1440+h*60+i-480)*60;
    return 1;
}
static int clock_number(const char *s,int end)
{
    int hour=(s[0]-'0')*10+s[1]-'0',min=(s[2]-'0')*10+s[3]-'0';
    if(end&&hour==24&&!min)return 1440;
    return hour>23||min>59?-1:hour*60+min;
}
static void number_update(void)
{
    char buf[72];
    if(waiting){lv_label_set_text(number_label,"正在处理，请稍候");return;}
    if(current==UI_NUMBER_EDIT){
        const char *pattern=edit_slot<0?"____-__-__  __:__":"__:__  -  __:__";
        strcpy(buf,pattern);
        for(int i=0,j=0;buf[i]&&digits[j];i++)if(buf[i]=='_')buf[i]=digits[j++];
    }else if(current==UI_PIN_SET||second){
        size_t n=strlen(digits);
        memset(buf,'*',n);buf[n]=0;
        if(!n)strcpy(buf,current==UI_PIN_SET&&second?"请再次输入新密码":"请输入数字密码");
    }else strcpy(buf,*digits?digits:"请输入工号");
    lv_label_set_text(number_label,buf);
}
static void number_key(lv_event_t *e)
{
    if(waiting)return;
    int n=strlen(digits),i=(int)(intptr_t)lv_event_get_user_data(e);
    int max=current==UI_NUMBER_EDIT?(edit_slot<0?12:8):32;
    if(i==10){if(n)digits[n-1]=0;}
    else if(i==11)wipe_text(digits,sizeof digits);
    else if(n<max){digits[n]='0'+i;digits[n+1]=0;}
    number_update();message("");
}
static void number_submit(lv_event_t *e)
{
    (void)e;
    if(waiting)return;
    if(current==UI_NUMBER_EDIT){
        if(edit_slot<0){
            if(!date_number(digits,&period[period_end])){message("日期或时间无效");return;}
            ui_show(UI_PERIOD,0);
        }else{
            if(strlen(digits)!=8){message("请输入起止时分");return;}
            int a=clock_number(digits,0),b=clock_number(digits+4,1);
            if(a<0||b<0||a==b){message("时间无效或起止相同");return;}
            draft.day[weekday][edit_slot]=(AccessSlot){a,b};
            ui_show(UI_WEEK,0);
        }
        return;
    }
    if(!second&&current!=UI_PIN_SET){
        if(!*digits){message("请输入工号");return;}
        strcpy(login_id,digits);second=1;
    }else{
        if(strlen(digits)<6){message("密码为 6 至 32 位数字");return;}
        if(!second){
            AccessCommand c=user_command(ACCESS_PREPARE_PIN);
            if(!++pin_ticket)++pin_ticket;
            c.pin_ticket=pin_ticket;
            strcpy(c.secret,digits);
            int rc=submit(&c);
            wipe_text(c.secret,sizeof c.secret);
            if(rc)return;
            strcpy(first_pin,digits);second=1;
        }
        else if(current==UI_PIN_SET&&strcmp(first_pin,digits)){
            wipe_text(first_pin,sizeof first_pin);second=0;message("两次密码不同，请重新输入");
        }else{
            AccessCommand c=user_command(current==UI_PIN_SET?ACCESS_SAVE_PIN:ACCESS_PIN);
            if(current==UI_PIN_SET)c.pin_ticket=pin_ticket;
            else {strcpy(c.employee_id,login_id);strcpy(c.secret,digits);}
            send_edit(&c);wipe_text(c.secret,sizeof c.secret);
            wipe_text(first_pin,sizeof first_pin);second=0;
        }
    }
    wipe_text(digits,sizeof digits);number_update();
}
static void number_page(void)
{
    const int number=current==UI_NUMBER_EDIT;
    enum ui_page back=number?(edit_slot<0?UI_PERIOD:UI_WEEK):
        current==UI_PIN_SET?method_parent:UI_HOME;
    people_heading(number?(edit_slot<0?(period_end?"结束时间":"开始时间"):"编辑时段"):
        current==UI_PIN_SET?"设置密码":"密码开门",back);
    lv_obj_t *field=theme_box(parent,24,188,432,98,CARD,255,18);
    number_label=theme_text(field,"",16,16,400,&PEOPLE_FONT,TEXT);
    lv_obj_set_style_text_align(number_label,LV_TEXT_ALIGN_CENTER,0);
#if KY50_UI_VERSION == 2
    lv_obj_center(number_label);
#endif
    number_update();
    theme_text(parent,number?(edit_slot<0?"北京时间，输入年月日时分":"结束早于开始时，自动跨到次日"):
        current==UI_PIN_SET?"输入两次相同的 6 至 32 位数字":"先输入工号，再输入 6 至 32 位密码",12,302,456,&PEOPLE_SMALL,MUTED);
    static const char *const keys[]={"1","2","3","4","5","6","7","8","9","删除","0","清空"};
    for(int i=0;i<12;i++)
        action_key(parent,24+i%3*148,350+i/3*96,136,83,keys[i],number_key,i<9?i+1:i==9?10:i==10?0:11);
    action_key(parent,24,750,208,78,"返回",navigate,back);
    theme_primary(action_key(parent,248,750,208,78,"确认",number_submit,0));
}
static void edit_period(lv_event_t *e)
{
    int i=(int)(intptr_t)lv_event_get_user_data(e);
    if(i<2){period_end=i;edit_slot=-1;ui_show(UI_NUMBER_EDIT,0);return;}
    if(i==2)period[0]=period[1]=0;
    else if(!period[0]||period[0]>=period[1]){message("请设置有效的起止时间");return;}
    edit_field(FIELD_PERIOD,NULL,0);
}
static void period_page(void)
{
    people_heading("有效期",UI_USER_PROFILE);
    for(int i=0;i<2;i++){
        char v[48];stamp(v,sizeof v,period[i]);
        theme_text(parent,i?"结束时间":"开始时间",24,190+i*172,432,&PEOPLE_SMALL,MUTED);
        action_key(parent,24,229+i*172,432,92,v,edit_period,i);
    }
    theme_text(parent,"按北京时间判断，结束时刻起失效\n管理员不受时间限制",12,556,456,&PEOPLE_SMALL,MUTED);
    action_key(parent,24,750,202,75,"设为永久",edit_period,2);
    theme_primary(action_key(parent,242,750,214,75,"保存有效期",edit_period,3));
}
static void choose_group(lv_event_t *e)
{
    int index=(int)(intptr_t)lv_event_get_user_data(e);
    if(picking){
        edit_field(profiles?FIELD_PROFILE:FIELD_DEPARTMENT,NULL,index<0?0:group_items(profiles)[index].id);
        return;
    }
    draft=index<0?(AccessGroup){0}:group_items(profiles)[index];
    weekday=0;
    ui_show(UI_GROUP_EDIT,0);
}
static void group_list(void)
{
    if(current==UI_DEPARTMENT)profiles=picking=0;
    people_heading(picking?(profiles?"选择门禁时段":"选择部门"):profiles?"门禁时段":"部门管理",
        picking?UI_USER_PROFILE:profiles?UI_DOOR:UI_ATTENDANCE);
    lv_obj_t *list=theme_box(parent,20,176,440,picking?644:550,BG,255,0);
    lv_obj_set_scrollable(list,true);lv_obj_set_scroll_dir(list,LV_DIR_VER);
    const AppUser *u=selected_user();
    for(int i=-1;i<group_count(profiles);i++){
        const AccessGroup *g=i<0?NULL:group_items(profiles)+i;
        lv_obj_t *b=button(list,2,82*(i+1),436,74,NULL,choose_group,i);
        if(!picking&&!g)lv_obj_set_clickable(b,false);
        lv_obj_t *t=theme_text(b,g?g->name:group_label(profiles,0),20,21,300,&PEOPLE_FONT,TEXT);
        lv_obj_set_style_text_align(t,LV_TEXT_ALIGN_LEFT,0);lv_obj_set_height(t,34);
        lv_label_set_long_mode(t,LV_LABEL_LONG_MODE_DOTS);
        char text[36];
        if(picking)strcpy(text,u&&(profiles?u->profile:u->department)==(g?g->id:0)?"已选":"选择");
        else if(!g)strcpy(text,"默认");
        else snprintf(text,sizeof text,"%d 人  >",g->members);
        lv_obj_t *status=theme_text(b,text,320,24,106,&PEOPLE_SMALL,ACCENT);
#if KY50_UI_VERSION == 2
        lv_obj_set_height(t,PEOPLE_FONT.line_height);
        lv_obj_align(t,LV_ALIGN_LEFT_MID,20,0);
        lv_obj_align(status,LV_ALIGN_RIGHT_MID,-8,0);
#else
        (void)status;
#endif
    }
    if(!picking)theme_primary(action_key(parent,24,754,432,72,profiles?"新增时段组":"新增部门",choose_group,-1));
}
static void group_action(lv_event_t *e)
{
    int i=(int)(intptr_t)lv_event_get_user_data(e);
    if(i==0){strcpy(name,draft.name);ui_show(UI_GROUP_TEXT,0);return;}
    if(i==1){ui_show(UI_WEEK,0);return;}
    AccessCommand c={.type=ACCESS_GROUP,.value=profiles,.group=draft};
    if(i==2){
        if(draft.members){message("仍有人员使用，请先调整人员资料");return;}
        c.remove=1;confirm_action(c,0);return;
    }
    if(!*draft.name){message("请先填写名称");return;}
    if(profiles&&!store_schedule_valid(&draft)){message("时段重叠，请检查跨日时段");return;}
    send_edit(&c);
}
static const char *const week_names[]={"一","二","三","四","五","六","日"};
static void group_editor(void)
{
    people_heading(profiles?"时段组设置":"部门设置",profiles?UI_GROUP_LIST:UI_DEPARTMENT);
    theme_text(parent,profiles?"时段组名称":"部门名称",24,198,432,&PEOPLE_SMALL,MUTED);
    lv_obj_t *title=action_key(parent,24,246,432,112,*draft.name?draft.name:"点击填写名称",group_action,0);
    lv_obj_t *label=lv_obj_get_child(title,0);
#if KY50_UI_VERSION == 2
    lv_obj_set_style_max_height(label,PEOPLE_FONT.line_height*2,0);
#else
    lv_obj_set_height(label,PEOPLE_FONT.line_height*2);
#endif
    lv_label_set_long_mode(label,LV_LABEL_LONG_MODE_DOTS);
    lv_obj_center(label);
    if(profiles){
        action_key(parent,24,386,432,82,"编辑每周时段",group_action,1);
        for(int i=0;i<7;i++){
            int n=0;
            for(int j=0;j<3;j++)n+=!!(draft.day[i][j].start||draft.day[i][j].end);
            char line[32];snprintf(line,sizeof line,"%s\n%d段",week_names[i],n);
            theme_text(parent,line,24+i*62,504,60,&PEOPLE_SMALL,n?ACCENT:MUTED);
        }
        theme_text(parent,"未配置时段的当天没有新的通行时段",10,618,460,&PEOPLE_SMALL,MUTED);
    }
    if(draft.id)danger(action_key(parent,24,748,202,78,"删除",group_action,2));
    theme_primary(action_key(parent,draft.id?244:24,748,draft.id?212:432,78,"保存",group_action,3));
}
static void week_action(lv_event_t *e)
{
    int i=(int)(intptr_t)lv_event_get_user_data(e);
    if(i<7)weekday=i;
    else if(i<10){edit_slot=i-7;ui_show(UI_NUMBER_EDIT,0);return;}
    else if(i<13)draft.day[weekday][i-10]=(AccessSlot){0};
    else if(i==13||i==14){
        memset(draft.day[weekday],0,sizeof draft.day[weekday]);
        if(i==13)draft.day[weekday][0].end=1440;
    }else if(i==15){
        for(int d=0;d<7;d++)if(d!=weekday)memcpy(draft.day[d],draft.day[weekday],sizeof draft.day[d]);
    }else{ui_show(UI_GROUP_EDIT,0);return;}
    ui_show(UI_WEEK,0);
}
static void week_editor(void)
{
    people_heading("每周通行时段",UI_GROUP_EDIT);
    for(int i=0;i<7;i++)
        theme_choice(action_key(parent,18+64*i,181,58,64,week_names[i],week_action,i),i==weekday);
    theme_text(parent,"按开始日设置，每天最多三段",15,264,450,&PEOPLE_SMALL,MUTED);
    for(int i=0;i<3;i++){
        AccessSlot s=draft.day[weekday][i];char line[60];
        if(!s.start&&!s.end)snprintf(line,sizeof line,"设置第 %d 段",i+1);
        else snprintf(line,sizeof line,"%02d:%02d - %s%02d:%02d",s.start/60,s.start%60,s.end<s.start?"次日 ":"",s.end/60,s.end%60);
        action_key(parent,24,315+i*88,324,74,line,week_action,7+i);
        action_key(parent,360,315+i*88,96,74,"清除",week_action,10+i);
    }
    action_key(parent,24,590,207,62,"全天通行",week_action,13);
    action_key(parent,247,590,209,62,"全天禁止",week_action,14);
    action_key(parent,24,666,432,62,"复制当天到其余六天",week_action,15);
    theme_primary(action_key(parent,24,753,432,73,"完成并返回设置",week_action,16));
    if(!store_schedule_valid(&draft))message("有重叠时段，请修改后再保存");
}
static int people_page_build(enum ui_page page)
{
    switch(page){
    case UI_CARD_SET:
        people_heading("登记门禁卡",method_parent);
        theme_text(parent,"请刷 ID 卡或 IC 卡",20,337,440,&PEOPLE_FONT,ACCENT);
        theme_text(parent,"每人一张，登记成功后替换原卡",10,411,460,&PEOPLE_SMALL,MUTED);
        action_key(parent,24,749,432,78,"取消",navigate,method_parent);break;
    case UI_ROLE:{
        people_heading("管理员权限",UI_USER_PROFILE);
        const AppUser *u=selected_user();
        if(!u)break;
        for(int i=0;i<2;i++)theme_choice(action_key(parent,24,244+116*i,432,88,i?"管理员":"普通用户",role_change,i),u->is_admin==i);
        theme_text(parent,"管理员不受有效期和门禁时段限制\n可验证进入管理中心",20,550,440,&PEOPLE_SMALL,MUTED);
        break;}
    case UI_WAY:
        people_heading(ways[way],method_parent);
        theme_text(parent,"已登记，重录成功后替换原方式",12,222,456,&PEOPLE_SMALL,MUTED);
        theme_primary(action_key(parent,24,308,432,80,"重新录入",method_action,0));
        danger(action_key(parent,24,414,432,80,"删除",method_action,1));
        action_key(parent,24,520,432,80,"取消",navigate,method_parent);break;
    case UI_PERIOD:period_page();break;
    case UI_CONFIRM:confirm_page();break;
    case UI_NUMBER_EDIT:case UI_INPUT:case UI_PIN_SET:number_page();break;
    case UI_DEPARTMENT:case UI_GROUP_LIST:group_list();break;
    case UI_GROUP_EDIT:group_editor();break;
    case UI_WEEK:week_editor();break;
    default:return 0;
    }
    return 1;
}

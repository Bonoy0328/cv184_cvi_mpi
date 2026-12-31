/* Two explicit confirmations. Only the second sends the reviewed operation
 * to the access owner. Leaving the page invalidates that review's epoch. */
static const struct {
    const char *title,*scope,*done;
} maintenance[]={
    [DATA_RECORDS]={"删除全部记录","包括未导出的记录。\n人员、验证方式、部门和时段保留。","全部记录已删除"},
    [DATA_USERS]={"删除全部用户","删除所有人员、头像和五种验证方式。\n保留历史记录、部门和时段。\n此后可直接进入管理中心。","全部用户已删除"},
    [DATA_ADMINS]={"清除管理员权限","管理员将变为普通用户，保留验证方式。\n开门将受有效期和门禁时段限制。\n此后可直接进入管理中心。","管理员权限已清除"},
    [DATA_ALL]={"删除全部数据","包括所有人员、头像、验证方式和记录。\n保留设备设置和算法授权。\n此后可直接进入管理中心。","全部业务数据已删除"}
};
static struct {
    enum data_action action;
    unsigned epoch,sequence;
    enum { DATA_LOADING, DATA_FIRST, DATA_SECOND, DATA_SAVING, DATA_RESULT } step;
    uint32_t changed;
    O *title,*bar,*card,*scope,*warning,*cancel,*confirm,*caption;
} dm;

static void maintenance_end(int done,const char *message)
{
    dm.step=DATA_RESULT;u.waiting=0;
    lv_obj_set_hidden(dm.cancel,true);
    lv_obj_set_hidden(dm.confirm,true);
    lv_obj_set_hidden(dm.card,true);
    lv_obj_set_hidden(dm.scope,true);
    lv_label_set_text(dm.title,done?"操作完成":"操作未完成");
    lv_obj_set_style_bg_color(dm.bar,lv_color_hex(done?ONLINE:ERROR_FG),0);
    lv_label_set_text(dm.warning,message);
    lv_obj_set_y(dm.warning,342);
    lv_obj_set_style_text_font(dm.warning,&ky_23,0);
    lv_obj_set_style_text_color(dm.warning,lv_color_hex(done?ONLINE:ERROR_FG),0);
    O *b=theme_button(u.root,24,750,432,76,nav,UI_DATA);
    theme_primary(b);
    lv_obj_center(theme_text(b,"返回数据管理",0,0,418,&ky_23,0xffffff));
}
static void maintenance_confirm(lv_event_t *e)
{
    (void)e;
    if(dm.step==DATA_FIRST){
        dm.step=DATA_SECOND;dm.changed=lv_tick_get();
        lv_label_set_text(dm.title,"最后确认");
        lv_obj_set_style_bg_color(dm.bar,lv_color_hex(ERROR_FG),0);
        lv_label_set_text(dm.caption,dm.action==DATA_ADMINS?"确认清除":"确认删除");
        lv_obj_set_style_bg_color(dm.confirm,lv_color_hex(ERROR_FG),0);
        lv_obj_set_style_border_color(dm.confirm,lv_color_hex(ERROR_FG),0);
        lv_obj_set_style_bg_color(dm.confirm,lv_color_hex(0x982a30),LV_STATE_PRESSED);
        lv_label_set_text(dm.warning,"操作无法撤销，请再次确认");
        return;
    }
    if(dm.step!=DATA_SECOND||lv_tick_elaps(dm.changed)<400)return;
    AccessCommand cmd={.type=ACCESS_DATA_APPLY,.action=dm.action,.confirmed=1,
                       .review_sequence=dm.sequence};
    if(access_submit(&cmd)){maintenance_end(0,"操作繁忙，请重试");return;}
    dm.step=DATA_SAVING;u.waiting=1;
    lv_obj_add_state(dm.cancel,LV_STATE_DISABLED);
    lv_obj_add_state(dm.confirm,LV_STATE_DISABLED);
    lv_label_set_text(dm.caption,"处理中");
    lv_label_set_text(dm.warning,"正在处理，请勿断电");
}

static void maintenance_row(int i,int n,const char *name,int count)
{
    int cy=(2*i+1)*300/(2*n);
    if(i)theme_box(dm.card,19,i*300/n,394,1,LINE,255,0);
    O *label=theme_text(dm.card,name,20,cy-ky_23.line_height/2,316,&ky_23,TEXT);
    lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_LEFT,0);
    O *num=theme_text(dm.card,"",317,cy-ky_23.line_height/2,94,&ky_23,PRIMARY);
    lv_obj_set_style_text_align(num,LV_TEXT_ALIGN_RIGHT,0);
    lv_label_set_text_fmt(num,"%d",count);
}
static void maintenance_update(const DataReview *r)
{
    if((dm.step!=DATA_LOADING&&dm.step!=DATA_SAVING)||r->sequence==dm.sequence||
       r->action!=dm.action||r->epoch!=dm.epoch)return;
    dm.sequence=r->sequence;
    if(r->state==DATA_FAILED){maintenance_end(0,r->message);return;}
    if(dm.step==DATA_SAVING&&r->state==DATA_DONE){maintenance_end(1,maintenance[dm.action].done);return;}
    if(r->state!=DATA_REVIEW||dm.step!=DATA_LOADING){maintenance_end(0,"请返回后重新选择");return;}
    const DataCounts *c=&r->counts;
    switch(dm.action){
    case DATA_RECORDS:
        maintenance_row(0,2,"通行与考勤记录",c->records);
        maintenance_row(1,2,"管理操作审计",c->audits);
        break;
    case DATA_ADMINS:
        maintenance_row(0,2,"将转为普通用户",c->admins);
        maintenance_row(1,2,"保留人员总数",c->users);
        break;
    case DATA_USERS:
        maintenance_row(0,5,"人员总数",c->users);
        maintenance_row(1,5,"其中管理员",c->admins);
        maintenance_row(2,5,"已登记验证方式",c->credentials);
        maintenance_row(3,5,"生物模板",r->templates);
        maintenance_row(4,5,"人员头像",r->avatars);
        break;
    case DATA_ALL:
        maintenance_row(0,6,"人员总数",c->users);
        maintenance_row(1,6,"已登记验证方式",c->credentials);
        maintenance_row(2,6,"通行与考勤记录",c->records);
        maintenance_row(3,6,"管理操作审计",c->audits);
        maintenance_row(4,6,"部门",c->departments);
        maintenance_row(5,6,"门禁时段组",c->profiles);
        break;
    }
    dm.step=DATA_FIRST;
    lv_label_set_text(dm.title,"核对影响范围");
    lv_label_set_text(dm.warning,"操作无法撤销");
    lv_obj_remove_state(dm.confirm,LV_STATE_DISABLED);
}

static void maintenance_open(int feature)
{
    memset(&dm,0,sizeof dm);
    if(feature<DATA_RECORDS||feature>DATA_ALL){theme_heading(u.root,"数据管理",nav,UI_DATA);return;}
    dm.action=(enum data_action)feature;
    dm.sequence=ui_access_state()->review.sequence;
    dm.epoch=access_context_set(CTX_MAINTENANCE);
    theme_heading(u.root,maintenance[feature].title,nav,UI_DATA);
    dm.title=theme_text(u.root,"正在读取数据",24,112,432,&ky_23,TEXT);
    theme_box(u.root,174,158,62,5,PRIMARY,255,3);
    dm.bar=theme_box(u.root,244,158,62,5,LINE,255,3);
    dm.card=theme_box(u.root,24,190,432,300,CARD,255,20);
    dm.scope=theme_text(u.root,maintenance[feature].scope,16,532,448,&ky_18,MUTED);
    lv_obj_set_style_text_line_space(dm.scope,9,0);
    dm.warning=theme_text(u.root,"",24,668,432,&ky_18,ERROR_FG);
    dm.cancel=theme_button(u.root,24,750,204,76,nav,UI_DATA);
    lv_obj_center(theme_text(dm.cancel,"取消",0,0,190,&ky_23,TEXT));
    dm.confirm=theme_button(u.root,244,750,212,76,maintenance_confirm,0);
    theme_primary(dm.confirm);
    dm.caption=theme_text(dm.confirm,"继续",0,0,200,&ky_23,0xffffff);
    lv_obj_center(dm.caption);
    lv_obj_add_state(dm.confirm,LV_STATE_DISABLED);
    AccessCommand query={.type=ACCESS_DATA_QUERY,.action=dm.action};
    if(access_submit(&query))maintenance_end(0,"操作繁忙，请重试");
}

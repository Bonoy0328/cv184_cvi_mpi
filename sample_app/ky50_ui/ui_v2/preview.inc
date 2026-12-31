#include "ui_v2/screens.h"
#include "design_assets.h"

static void shot(const char *dir,const char *name,enum ui_page expected)
{
    step();ui_render();
    if(ui_current_page()!=expected)fprintf(stderr,"Expected %d for %s, got %d\n",expected,name,ui_current_page());
    assert(ui_current_page()==expected);
    save(dir,name);
}
static void go(int x,int y,enum ui_page target)
{
    tap(x,y);
    if(ui_current_page()!=target)fprintf(stderr,"Tap %d,%d expected %d got %d\n",x,y,target,ui_current_page());
    assert(ui_current_page()==target);
}

static void check_network(bool wired,bool wireless)
{
    bool home=ui_current_page()==UI_HOME;
    lv_obj_t *wifi=qy_node(home?2:1),*root=lv_obj_get_parent(wifi),*lan=NULL;
    for(unsigned i=0;i<lv_obj_get_child_count(root);i++){
        lv_obj_t *o=lv_obj_get_child(root,i);
        if(lv_obj_check_type(o,&lv_image_class) && lv_image_get_src(o)==&art_lan)lan=o;
    }
    lv_obj_t *offline=find_label(root,"离线");
    assert(lan && offline && !lv_obj_is_hidden(lan)==wired && !lv_obj_is_hidden(wifi)==wireless);
    assert(lv_obj_is_hidden(offline)==(wired||wireless));
    assert(lv_obj_is_hidden(qy_node(home?3:2)));
    if(wired && wireless){
        lv_obj_update_layout(root);
        assert(lv_obj_get_x(lan)+lv_obj_get_width(lan)<lv_obj_get_x(wifi));
        assert(lv_obj_get_x(wifi)+lv_obj_get_width(wifi)<=UI_WIDTH);
        if(home)assert(lv_obj_get_x(qy_node(1))+lv_obj_get_width(qy_node(1))<lv_obj_get_x(lan));
    }
}

/* Pure view fixtures, never enroll mock credentials in the test database. */
static void people_layout_check(const char *dir)
{
    static AccessSnapshot view;
    view=*ui_access_state();
    assert(view.count>=5);
    const char *names[]={"陈宇航","林晓雨","周明轩","苏晴","张浩然"};
    const unsigned masks[]={CREDENTIAL_FACE|CREDENTIAL_PALM,CREDENTIAL_FACE|CREDENTIAL_CARD,
        CREDENTIAL_PALM|CREDENTIAL_CARD,CREDENTIAL_FACE|CREDENTIAL_PALM,CREDENTIAL_FACE|CREDENTIAL_CARD};
    for(int i=0;i<5;i++){
        AppUser *u=view.users+i;
        strcpy(u->name,names[i]);
        snprintf(u->employee_id,sizeof u->employee_id,"%d",1001+i);
        u->is_admin=i==0;
        u->registered=masks[i];
    }
    user_ui_update(&view);ui_render();save(dir,"users-icons");
    lv_obj_t *screen=lv_screen_active();
    lv_obj_t *row=lv_obj_get_parent(find_label(screen,"工号 1001"));
    assert(lv_obj_get_child_count_by_type(row,&lv_image_class)==3);
    const unsigned icons[]={QY_FACE_ICON,QY_PALM_ICON,QY_CARD_ICON,QY_PIN_ICON};
    for(int i=0;i<2;i++){
        lv_obj_t *img=lv_obj_get_child_by_type(row,i,&lv_image_class);
        lv_area_t a;lv_obj_get_coords(img,&a);
        assert(lv_image_get_src(img)==qy_image(icons[i]));
        assert((a.x1+a.x2+1)/2==370+36*i&&(a.y1+a.y2+1)/2==292);
    }
    view.users[0].registered=CREDENTIAL_FACE|CREDENTIAL_PALM|CREDENTIAL_CARD|CREDENTIAL_PASSWORD|CREDENTIAL_FINGER;
    view.users[1].registered=CREDENTIAL_FINGER;
    view.users[2].registered=CREDENTIAL_PASSWORD;
    view.users[3].registered=0;
    view.users[4].face_state=CRED_MISSING;
    view.users[4].registered=CREDENTIAL_CARD;
    strcpy(view.users[4].employee_id,"00000000000000000000000000001005");
    strcpy(view.users[0].name,"欧阳晓宇Alex");
    user_ui_update(&view);ui_render();save(dir,"users-all");
    row=lv_obj_get_parent(find_label(screen,"工号 1001"));
    assert(lv_obj_get_child_count_by_type(row,&lv_image_class)==6);
    for(int i=0;i<4;i++)assert(lv_image_get_src(lv_obj_get_child_by_type(row,i,&lv_image_class))==qy_image(icons[i]));
    assert(lv_obj_get_child_count_by_type(lv_obj_get_parent(find_label(screen,"工号 1004")),&lv_image_class)==1);
    assert(find_label(screen,"需重新注册"));
    ui_show(UI_USERS_MANAGE,0);ui_render();save(dir,"manage-icons");
    assert(find_label(screen,"欧阳晓宇Alex"));
    assert(lv_obj_get_child_count_by_type(lv_obj_get_parent(find_label(screen,"工号 1001")),&lv_image_class)==5);
    ui_show(UI_USERS,0);
    /* Every subset uses AppUser bits, including bit 2 (finger) after PIN. */
    view.count=32;
    for(int mask=0;mask<view.count;mask++){
        AppUser *u=view.users+mask;
        *u=(AppUser){.local_id=mask,.registered=mask};
        snprintf(u->employee_id,sizeof u->employee_id,"%04d",mask);
    }
    user_ui_update(&view);ui_render();
    const unsigned bits[]={CREDENTIAL_FACE,CREDENTIAL_PALM,CREDENTIAL_CARD,CREDENTIAL_PASSWORD,CREDENTIAL_FINGER};
    for(int mask=0;mask<view.count;mask++){
        char id[32];snprintf(id,sizeof id,"工号 %04d",mask);
        row=lv_obj_get_parent(find_label(screen,id));
        unsigned n=0;
        for(int i=0;i<5;i++)if(mask&bits[i]){
            lv_obj_t *img=lv_obj_get_child_by_type(row,n++,&lv_image_class);
            assert(img);
            if(i<4)assert(lv_image_get_src(img)==qy_image(icons[i]));
            else assert(((const lv_image_dsc_t *)lv_image_get_src(img))->data_size==26*26);
        }
        assert(lv_obj_get_child_count_by_type(row,&lv_image_class)==n+1);
        assert(lv_image_get_src(lv_obj_get_child_by_type(row,n,&lv_image_class))==qy_image(QY_RIGHT));
    }
    user_ui_update(ui_access_state());step();
    assert(find_label(screen,"工号 001")&&!find_label(screen,"工号 1001"));
    puts("PASS all 32 method combinations, icon positions, long fields, missing template and empty state");
}

static void new_person_check(const char *dir)
{
    lv_obj_t *s=lv_screen_active();
    go(245,793,UI_USER_ID);shot(dir,"employee",UI_USER_ID);
    tap(238,691);tap(238,691);tap(86,392);
    go(330,792,UI_USER_NAME);shot(dir,"name",UI_USER_NAME);
    tap_name_key("中/英");tap_name_key("a");tap_name_key("确认");
    shot(dir,"registration",UI_USER_TYPES);
    assert(find_label(s,"选择注册方式")&&find_label(s,"工号 001"));
    assert(!find_label(s,"基本信息")&&!find_label(s,"删除人员")&&!find_label(s,"人员资料"));
    assert(find_label(s,"人脸")&&find_label(s,"掌静脉")&&find_label(s,"门禁卡")&&
           find_label(s,"密码")&&find_label(s,"指纹"));
    if(KY50_ENABLE_FACE){
        go(180,279,UI_PALM_ENROLL);step();
        uint8_t frame[1]={0};HandPoseRes_t absent={0};FacePoseRes_t face={0};
        access_observe_finger(0,1,business_time);
        access_biometrics_frame(frame,frame,540,960,&absent,0,&face,1,1,business_time+=1000);step();
        assert(ui_current_page()==UI_USER_TYPES&&ui_faces[0]&&find_label(s,"已登记"));
        go(180,279,UI_WAY);go(230,453,UI_CONFIRM);go(350,785,UI_USER_TYPES);
        assert(!ui_faces[0]&&!find_label(s,"已登记"));
    }
    if(KY50_ENABLE_PALM){go(180,369,UI_PALM_ENROLL);go(42,44,UI_USER_TYPES);}
    if(KY50_ENABLE_FINGERPRINT){
        go(180,639,UI_PALM_ENROLL);step();assert(ui_finger_area);
        go(42,44,UI_USER_TYPES);step();assert(!ui_finger_area);
    }
    go(180,549,UI_PIN_SET);go(44,44,UI_USER_TYPES);
    go(180,459,UI_CARD_SET);go(215,788,UI_USER_TYPES);
    go(180,459,UI_CARD_SET);user_ui_card("C:00019999");step();
    shot(dir,"registration-card",UI_USER_TYPES);assert(find_label(s,"已登记"));
    go(180,459,UI_WAY);go(230,559,UI_USER_TYPES);
    go(180,459,UI_WAY);go(230,453,UI_CONFIRM);go(350,785,UI_USER_TYPES);
    assert(!find_label(s,"已登记"));
    go(220,793,UI_USERS);assert(find_label(s,"工号 001"));
    go(180,290,UI_USER_PROFILE);
    assert(find_label(s,"人员资料")&&find_label(s,"基本信息")&&find_label(s,"删除人员"));
    assert(!find_label(s,"选择注册方式"));
    go(41,44,UI_USERS);
    puts("PASS new registration, method return paths and separate profile entry");
}

static void profile_layout_check(const char *dir)
{
    static AccessSnapshot view;
    view=*ui_access_state();
    view.users[1].valid_from=1794312000;
    view.users[1].valid_until=1825848000;
    strcpy(view.users[1].name,"夏雨晴 Sunny");
    user_ui_update(&view);ui_show(UI_USER_PROFILE,0);ui_render();save(dir,"form-dates");
    const char *keys[]={"姓名","工号","管理员权限","有效期","门禁时段","部门"};
    for(int i=0;i<6;i++){
        lv_obj_t *key=find_label(lv_screen_active(),keys[i]);
        lv_obj_t *row=lv_obj_get_parent(key);
        lv_obj_t *value=lv_obj_get_child_by_type(row,1,&lv_label_class);
        lv_area_t a,b;
        lv_obj_get_coords(key,&a);lv_obj_get_coords(value,&b);
        assert(a.x1==42&&b.x2==407&&abs(a.y1+a.y2-b.y1-b.y2)<=1);
        assert(lv_obj_get_style_text_font(value,0)==(i==3?&ky_18:&ky_23));
        assert(lv_obj_get_style_text_font(key,0)==&ky_23);
    }
    user_ui_update(ui_access_state());ui_show(UI_USER_PROFILE,0);step();
}
static void grid_check(const char *dir)
{
    go(400,770,UI_MENU);go(224,783,UI_ADVANCED);
    shot(dir,"system",UI_ADVANCED);
    go(204,625,UI_FACTORY);
    ui_factory_lights(0,1);
    for(int i=IO_KEY;i<=IO_FIRE;i++)ui_io_result(i,"高电平");
    shot(dir,"test",UI_FACTORY);
    assert(find_label(lv_screen_active(),"硬件自检"));
    static const struct {const char *key,*image;enum ui_page page;} sub[]={
        {"防拆报警测试","tamper",UI_TAMPER},{"Wi-Fi测试","wifi",UI_WIFI},
        {"RTC测试","rtc",UI_RTC_TEST},{"韦根测试","wiegand",UI_WIEGAND_TEST},
        {"RS485测试","rs485",UI_RS485},{"RS232测试","rs232",UI_RS232},
        {"串口1测试(J6)","uart",UI_UART1},{"USB Host测试","usb-host",UI_USB_HOST},
#if KY50_LCD_RST_K13
        {"SPK测试","speaker",UI_SPEAKER},{"MIC测试","mic",UI_MIC},{"TTS测试","tts",UI_TTS},
#endif
    };
    for(size_t i=0;i<sizeof sub/sizeof sub[0];i++){
        tap_factory(sub[i].key);shot(dir,sub[i].image,sub[i].page);
        if(sub[i].page==UI_SPEAKER)speaker_check(dir);
        go(46,45,UI_FACTORY);
    }
    const struct {const char *key;enum ui_action action;} actions[]={
        {"RGB显示",UI_ACTION_RGB},{"IR显示",UI_ACTION_IR},{"DVP显示",UI_ACTION_DVP},
        {"IC刷卡测试",UI_ACTION_IC},{"ID刷卡测试",UI_ACTION_ID},{"门铃测试",UI_ACTION_BELL},
        {"Wi-Fi 扫描",UI_ACTION_WIFI},{"以太网测试",UI_ACTION_ETH},{"继电器测试",UI_ACTION_RELAY},
#if KY50_ENABLE_FACE
        {"人脸双摄对齐",UI_ACTION_FACE_IR_CALIBRATE},
#endif
    };
    for(size_t i=0;i<sizeof actions/sizeof actions[0];i++){
        tap_factory(actions[i].key);assert(ui_take_action()==actions[i].action);
    }
    tap_factory("屏幕测试");
    for(int i=0;i<6;i++)tap(220,345);
    assert(ui_current_page()==UI_FACTORY);
    lights_check(dir);rtsp_check(dir);
    go(46,45,UI_ADVANCED);
    if(KY50_BIOMETRICS){
        go(231,548,UI_PARAMETERS);
        shot(dir,"bio",UI_PARAMETERS);
        go(46,45,UI_ADVANCED);
    }
    go(43,45,UI_MENU);
    puts("PASS hardware self-test routes, commands, real-time input labels and return");
}

static void maintenance_check(const char *dir,int apply)
{
    lv_obj_t *screen=lv_screen_active();
    static const char *const names[]={"records","users","admins","all"};
    static const char *const done[]={"全部记录已删除","全部用户已删除","管理员权限已清除","全部业务数据已删除"};
    int before=ui_access_state()->count;
    for(int i=0;!apply&&i<4;i++){
        go(182,182+i*76,UI_DATA_CONFIRM);step();
        assert(find_label(screen,"核对影响范围"));
        assert(ui_access_state()->review.action==(enum data_action)(i+1));
        char file[48];snprintf(file,sizeof file,"data-%s",names[i]);
        shot(dir,file,UI_DATA_CONFIRM);
        go(350,786,UI_DATA_CONFIRM);assert(find_label(screen,"最后确认"));
        if(i==3)shot(dir,"data-final",UI_DATA_CONFIRM);
        go(107,786,UI_DATA);
        assert(ui_access_state()->count==before&&ui_access_state()->review.state==DATA_REVIEW);
    }
    if(!apply){
        go(150,182,UI_DATA_CONFIRM);go(44,44,UI_DATA);
        puts("PASS all four data reviews, cancellation and back");
        return;
    }
    const int order[]={2,0,1,3};
    for(unsigned j=0;j<4;j++){
        int i=order[j];
        go(182,182+i*76,UI_DATA_CONFIRM);step();
        go(350,786,UI_DATA_CONFIRM);usleep(420000);go(350,786,UI_DATA_CONFIRM);step();
        assert(ui_access_state()->review.state==DATA_DONE&&find_label(screen,done[i]));
        if(i==3)shot(dir,"data-done",UI_DATA_CONFIRM);
        go(234,785,UI_DATA);
    }
    assert(ui_access_state()->count==0&&!ui_access_state()->directory.departments&&!ui_access_state()->directory.profiles);
    go(44,44,UI_MENU);assert(find_label(screen,"已登记 0 人"));
    puts("PASS four confirmed data actions, refreshed menu and empty directory");
}

static void history_check(const char *dir,const char *dbpath)
{
    sqlite3 *db=NULL;
    assert(!sqlite3_open(dbpath,&db));
    for(int i=0;i<7;i++)assert(!sqlite3_exec(db,
        "INSERT INTO attendance_events(employee_id,name,result,method,created_utc,time_valid,monotonic_ms)"
        " VALUES('001','小林','matched','face',1794312000,1,100)",NULL,NULL,NULL));
    assert(!sqlite3_exec(db,"INSERT INTO attendance_events(result,created_utc,time_valid,monotonic_ms)"
        " VALUES('unmatched',1794312100,1,120),('unmatched',0,0,5)",NULL,NULL,NULL));
    sqlite3_close(db);
    ui_show(UI_QUERY,0);shot(dir,"record",UI_QUERY);
    go(150,186,UI_HISTORY);shot(dir,"logs",UI_HISTORY);
    lv_obj_t *s=lv_screen_active();
    assert(find_label(s,"8")&&find_label(s,"7")&&find_label(s,"1 / 2"));
    tap(371,789);assert(find_label(s,"2 / 2"));
    tap(379,256);shot(dir,"filter",UI_HISTORY);
    tap(232,690);tap(232,690);tap(95,426);tap(381,784);
    assert(find_label(s,"工号  001")&&find_label(s,"7")&&!find_label(s,"未登记人员"));
    tap(383,256);tap(240,784);tap(381,784);
    assert(find_label(s,"9")&&find_label(s,"时间未校准"));
    go(42,42,UI_QUERY);go(220,258,UI_STATS);shot(dir,"count",UI_STATS);
    for(int i=0;i<10;i++){ui_show(UI_HISTORY,0);ui_show(UI_QUERY,0);}
    puts("PASS SQLite WAL history, filter, leading zeros, pagination, invalid clock and rapid return");
}

static int lcd_test,white_test,white_fail;
static int mock_backlight(int level){lcd_test=level;return 0;}
static int mock_white(int level)
{
    if(white_fail)return -1;
    assert(level>=0 && level<=10);
    white_test=level;
    ui_factory_lights(level!=0,1);
    return 0;
}
static void brightness_checks(const char *dir,const char *cfg)
{
    DisplayLight s=*ui_light_config(),saved;
    s.automatic=0;s.back_s=10;
    assert(!ui_light_commit(&s));
    ui_show(UI_FACTORY,0);ui_factory_lights(0,1);step();
    tap_factory("背光亮度测试");
    assert(ui_current_page()==UI_BACKLIGHT_TEST);
    tap(84,510);assert(lcd_test==1);
    tap(402,313);assert(lcd_test==2);
    tap(396,510);assert(lcd_test==255);
    tap(200,313);assert(lcd_test>1 && lcd_test<128);
    tap(240,774);assert(lcd_test==s.lcd);
    tap(240,510);assert(lcd_test==128);
    shot(dir,"backlight-test",UI_BACKLIGHT_TEST);
    go(46,45,UI_FACTORY);assert(lcd_test==s.lcd);
    tap_factory("补光亮度测试");
    assert(ui_current_page()==UI_WHITE_TEST && !white_test);
    tap(240,313);assert(white_test==5);
    for(int i=0;i<10;i++){
        tap(84+i%5*78,510+i/5*80);
        assert(white_test==i+1);
        if(i==5)shot(dir,"white-test",UI_WHITE_TEST);
    }
    tap(240,774);assert(!white_test);
    white_fail=1;tap(84,510);white_fail=0;
    assert(!white_test && find_label(lv_screen_active(),"亮度调节失败，请重试"));
    tap(402,313);assert(white_test==1);
    go(46,45,UI_FACTORY);assert(!white_test);
    assert(find_label(lv_screen_active(),"开启白光灯")&&find_label(lv_screen_active(),"关闭红外灯"));
    mock_white(10);tap_factory("补光亮度测试");
    tap(84,510);assert(white_test==1);
    go(46,45,UI_FACTORY);assert(white_test==10);
    tap_factory("补光亮度测试");tap(240,510);
    ui_idle_tick(ui_monotonic_ms()+10001);
    assert(ui_current_page()==UI_HOME && !white_test);
    ui_show(UI_FACTORY,0);step();tap_factory("背光亮度测试");
    tap(84,510);assert(lcd_test==1);
    go(432,45,UI_HOME);assert(lcd_test==s.lcd);
    assert(!light_load(cfg,&saved) && saved.lcd==s.lcd && saved.white==s.white && !saved.automatic);
    assert(!ui_light_config()->automatic && ui_light_config()->lcd==s.lcd);
    puts("PASS factory backlight/white levels, manual override, failure, back, home, timeout and saved settings");
    if(KY50_LCD_RST_K13) {
        ui_show(UI_SPEAKER,0);step();
        tap(240,797);assert(ui_take_action()==UI_ACTION_SPEAKER);
        ui_idle_tick(ui_monotonic_ms()+10001);
        assert(ui_current_page()==UI_HOME);
        ui_speaker_state(SPK_DONE);
        assert(!ui_take_action());
        puts("PASS speaker stress: management timeout ignores a late player completion");
    }
}
static void lighting_checks(const char *dir,const char *cfg)
{
    DisplayLight s=DISPLAY_LIGHT_DEFAULTS,t;
    assert(light_load(cfg,&t)==0 && t.lcd==150 && t.white==6 && t.sensitivity==115);
    t=(DisplayLight){3600,3600,120,255,1,10,255};
    assert(light_valid(&t));
    t.sleep_min=60;
    assert(!light_valid(&t) && light_save(cfg,&t)<0);
    t=(DisplayLight){1,1,1,1,0,1,1};
    assert(light_valid(&t));
    t.lcd=0;
    assert(!light_valid(&t));
    char path[256];
    snprintf(path,sizeof path,"%s/display-light",cfg);
    FILE *bad=fopen(path,"w");assert(bad);
    fputs("v1 0 60 10 200 0 2 50 trailing garbage\n",bad);
    assert(!fclose(bad));
    assert(light_load(cfg,&t)<0 && t.lcd==150 && t.automatic && t.white==6);
    LightMeter m={0};
    assert(!light_target(&m,&s,0,1,0,1));
    light_sample(&m,650,100);
    assert(!light_target(&m,&s,100,1,0,1));
    s.sensitivity=200;
    assert(light_target(&m,&s,100,1,0,1)==6);
    for(int i=300;i<=3100;i+=200){
        light_sample(&m,850,i);
        assert(light_target(&m,&s,i,0,0,1)==(i<3100?6:0));
    }
    s=(DisplayLight)DISPLAY_LIGHT_DEFAULTS;
    light_sample(&m,150,5000);
    assert(!light_target(&m,&s,5000,0,0,1));
    assert(light_target(&m,&s,5000,0,1,1)==6);
    assert(!light_target(&m,&s,5100,0,0,1));
    assert(!light_target(&m,&s,5100,1,0,0));
    assert(!light_target(&m,&s,6800,1,0,1));
    s.automatic=0;
    light_sample(&m,100,7000);
    assert(!light_target(&m,&s,7000,1,0,1));
    s=(DisplayLight)DISPLAY_LIGHT_DEFAULTS;
    /* A detection in daylight must not arm the lamp for a later empty scene. */
    light_sample(&m,660,9000);
    assert(!light_target(&m,&s,9000,1,0,1));
    light_sample(&m,100,10500);
    assert(!light_target(&m,&s,10500,0,0,1));
    assert(light_target(&m,&s,10500,1,0,1)==6);
    assert(light_target(&m,&s,10700,0,1,1)==6);
    assert(!light_target(&m,&s,10900,0,0,1));
    ui_show(UI_LIGHT,0);step();
    assert(!strcmp(lv_label_get_text(qy_node(10)),"永不"));
    assert(!strcmp(lv_label_get_text(qy_node(20)),"10 分钟"));
    tap(394,551);assert(!ui_light_config()->automatic);
    shot(dir,"light-off",UI_LIGHT);
    tap(260,624);assert(!find_label(lv_screen_active(),"取消"));
    tap(395,550);assert(ui_light_config()->automatic);
    tap(230,403);shot(dir,"light-lcd",UI_LIGHT);
    tap(400,489);assert(lcd_test==151);
    tap(126,578);assert(lcd_test==150);
    tap(245,627);tap(400,489);tap(342,578);
    assert(ui_light_config()->white==7);
    tap(245,704);tap(77,489);tap(342,578);
    assert(ui_light_config()->sensitivity==114);
    tap(215,334);shot(dir,"light-time",UI_LIGHT);
    tap(107,370);tap(342,686);
    assert(find_label(lv_screen_active(),"睡眠时间须晚于屏幕保护"));
    tap(144,682);
    tap(222,184);tap(240,370);tap(336,678);
    assert(!light_load(cfg,&t)&&t.back_s==2&&t.white==7&&t.sensitivity==114);
    tap(230,403);tap(400,489);assert(lcd_test==151);
    ui_idle_tick(ui_monotonic_ms()+2050);
    assert(ui_current_page()==UI_HOME && lcd_test==150);
    ui_show(UI_FACTORY,0);step();
    ui_idle_tick(ui_monotonic_ms()+2050);
    assert(ui_current_page()==UI_HOME);
    ui_idle_tick(ui_monotonic_ms()+60000);
    assert(ui_current_page()==UI_STANDBY&&!ui_light_asleep());
    ui_idle_tick(ui_monotonic_ms()+600000);
    assert(ui_light_asleep()&&!lcd_test);
    tap(396,780);assert(ui_current_page()==UI_HOME && !ui_light_asleep() && lcd_test==150);
    s.saver_s=0;s.sleep_min=1;
    assert(!ui_light_commit(&s));
    const int wake_enabled[]={KY50_ENABLE_FACE,KY50_ENABLE_PALM,KY50_BIOMETRICS,KY50_BIOMETRICS};
    for(int reason=UI_FACE_PRESENT;reason<=UI_IC_PRESENT;reason++){
        ui_idle_tick(ui_monotonic_ms()+60000);
        assert(ui_light_asleep());
        ui_activity(reason);
        assert(ui_light_asleep()==!wake_enabled[reason]);
        if(ui_light_asleep())tap(100,240);
        assert(ui_current_page()==UI_HOME && lcd_test==150);
    }
    s.sleep_min=0;
    assert(!ui_light_commit(&s));
    ui_idle_tick(ui_monotonic_ms()+9000000);
    assert(ui_current_page()==UI_HOME && !ui_light_asleep());
    s=(DisplayLight)DISPLAY_LIGHT_DEFAULTS;
    assert(!ui_light_commit(&s));
    brightness_checks(dir,cfg);
    assert(!ui_light_commit(&s));
    puts("PASS display timers, sleep/wake, LCD preview, white light controls and ambient hysteresis");
}

int main(int argc,char **argv)
{
    const char *dir=argc>1?argv[1]:"/tmp";
    settings_check();
    char temp[]="/tmp/ky50-v2-XXXXXX",dbpath[180];assert(mkdtemp(temp));
    ui_light_init(temp,mock_backlight,mock_white);
    assert(!access_open_modalities(temp,&test_backend,&ui_face_backend,&ui_finger_backend));
    business_active=1;
    assert(!ui_init());
    ui_update(1,1794312000,0);
    uint64_t start=ui_monotonic_ms();
    ui_boot_tick(start+620,0);shot(dir,"boot-motion",UI_BOOT);
    ui_boot_tick(start+2500,0);shot(dir,"boot",UI_BOOT);
    /* U-Boot starts with a complete sail and just the leading tip of the bar. */
    lv_obj_set_width(qy_node(6),6);shot(dir,"boot-early",UI_BOOT);
    ui_boot_tick(start+2500,0);ui_render();
    unsigned bytes=UI_WIDTH*UI_HEIGHT*sizeof(uint32_t);
    uint32_t *steady=malloc(bytes);assert(steady);memcpy(steady,ui_pixels(),bytes);
    ui_show(UI_BOOT,0);ui_resume_boot_frame();
    assert(!memcmp(steady,ui_pixels(),bytes));free(steady);
    start=ui_monotonic_ms();
    ui_boot_tick(start+3000,1);assert(ui_current_page()==UI_BOOT);
    ui_boot_tick(start+8010,1);assert(ui_current_page()==UI_HOME);
    ui_show(UI_BOOT,0);start=ui_monotonic_ms();
    ui_update(1,1794312000,1);
    ui_boot_tick(start+3100,0);assert(ui_current_page()==UI_BOOT);
    ui_boot_tick(start+8400,0);assert(ui_current_page()==UI_BOOT);
    assert(lv_obj_get_style_bg_opa(qy_node(6),0)==255);
    ui_boot_tick(start+9100,0);assert(ui_current_page()==UI_BOOT);
    assert(lv_obj_get_style_bg_opa(qy_node(6),0)==135);
    ui_boot_tick(start+9200,1);
    shot(dir,"home",UI_HOME);
    lv_obj_t *s=lv_screen_active();
    assert(find_label(s,"20:00:00")==qy_node(0));
    check_network(true,false);
    ui_update(1,1794312001,1);
    assert(find_label(s,"20:00:01")==qy_node(0));
    ui_update(0,1798732799,1);ui_render();
    assert(find_label(s,"23:59:59")==qy_node(0)&&find_label(s,"12月31日  星期四")==qy_node(1));
    assert(lv_obj_get_x(qy_node(0))+lv_obj_get_width(qy_node(0))<=lv_obj_get_x(qy_node(1)));
    assert(lv_obj_get_x(qy_node(1))+lv_obj_get_width(qy_node(1))<=lv_obj_get_x(find_label(s,"离线")));
    ui_update(1,1798732800,1);
    assert(find_label(s,"00:00:00")==qy_node(0)&&find_label(s,"1月1日  星期五")==qy_node(1));
    ui_update(0,1794312000,0);shot(dir,"no-camera",UI_HOME);check_network(false,false);
    assert((ui_pixels()[310*480+130]>>24)==255);
    ui_update(0,0,1);shot(dir,"offline",UI_HOME);assert(find_label(s,"--:--:--")==qy_node(0));
    /* Network changes must update within one clock tick, even while the other link stays up. */
    mock.phase=WLAN_DHCP;mock_changed=1;step();ui_update(-1,1794312000,1);
    shot(dir,"home-disconnected",UI_HOME);check_network(false,false);
    mock.phase=WLAN_ONLINE;mock_changed=1;step();ui_update(0,1794312000,1);
    shot(dir,"home-wifi",UI_HOME);check_network(false,true);
    ui_update(1,1794312000,1);
    shot(dir,"home-dual",UI_HOME);check_network(true,true);
    ui_show(UI_STANDBY,0);shot(dir,"standby",UI_STANDBY);check_network(true,true);
    assert(find_label(s,"20:00"));
    ui_update(0,1794312000,1);check_network(false,true);
    mock.phase=WLAN_RETRY;mock_changed=1;step();ui_update(0,1794312000,1);check_network(false,false);
    ui_update(1,1794312000,1);check_network(true,false);
    mock.phase=WLAN_IDLE;mock_changed=1;step();
    go(399,771,UI_HOME);
    check_network(true,false);
    puts("PASS independent Ethernet and Wi-Fi icons, offline status and wake");
    assert(find_label(s,"20:00:00")==qy_node(0));
    if(!KY50_ISP_TUNING)idle_check();
    if(!KY50_ISP_TUNING)lighting_checks(dir,temp);
    license_check(dir);clean_preview_check(dir);
    static AccessSnapshot result;
    result.matched=1;strcpy(result.recognition,"人脸识别成功  小林\n工号 001");
    v2_access(&result);shot(dir,"pass",UI_HOME);
    result.matched=-1;strcpy(result.recognition,"未识别到已注册用户");
    v2_access(&result);shot(dir,"fail",UI_HOME);
    v2_access(ui_access_state());
    go(75,775,UI_INPUT);shot(dir,"pin",UI_INPUT);
    tap(81,375);assert(find_label(s,"1"));tap(340,780);
    assert(find_label(s,"请输入数字密码"));tap(81,375);assert(find_label(s,"*"));
    go(44,44,UI_HOME);
    go(180,775,UI_QR);shot(dir,"qr",UI_QR);go(44,44,UI_HOME);
    go(290,775,UI_BELL);shot(dir,"bell",UI_BELL);assert(!ui_take_action());
    if(KY50_LCD_RST_K13) {
        tap(240,784);assert(ui_take_action()==UI_ACTION_HANGUP);
        ui_show(UI_HOME,0);step();
        go(290,775,UI_BELL);
        /* Before connection the bell uses a 34 px title and a 25 px button.
         * The active call uses a different set of labels and fonts. */
        ui_call_update((struct call_view){.state=CALL_NETWORK,.level=4});
        assert(find_label(s,"网络连接失败")==qy_node(7));
        assert(find_label(s,"返回首页")==qy_node(13));
        shot(dir,"bell-network",UI_BELL);
        for(int state=CALL_IDLE;state<=CALL_DISABLED;state++){
            if(state==CALL_ACTIVE||state==CALL_AUDIO)continue;
            ui_call_update((struct call_view){.state=state,.level=4});
            check_glyphs(s,lv_label_get_text(qy_node(7)));
        }
        ui_show(UI_HOME,0);step();
        go(290,775,UI_BELL);
        ui_call_update((struct call_view){.state=CALL_RINGING,.level=4});
        assert(find_label(s,"正在等待室内响应"));
        shot(dir,"bell-ringing",UI_BELL);
        ui_call_update((struct call_view){.state=CALL_ACTIVE,.level=4,.seconds=3});
        shot(dir,"call",UI_BELL);
        tap(95,695);assert(ui_take_action()==UI_ACTION_MUTE);
        ui_call_update((struct call_view){.state=CALL_AUDIO,.level=4,.seconds=4,.muted=1});
        assert(find_label(s,"语音通话中")&&find_label(s,"取消静音"));
        check_glyphs(s,"audio-muted");
        tap(410,696);assert(ui_take_action()==UI_ACTION_LOUDER);
        tap(220,784);assert(ui_take_action()==UI_ACTION_HANGUP);
        ui_call_update((struct call_view){.state=CALL_ENDED,.level=4});
        check_glyphs(s,"call-ended");
        puts("PASS V2 bell status glyphs, network failure, ringing, active video and muted audio");
        ui_show(UI_HOME,0);step();
    } else go(43,43,UI_HOME);
    grid_check(dir);
    go(133,355,UI_DOOR);shot(dir,"door",UI_DOOR);
    ui_pointer(210,713,1);
    for(int y=681;y>310;y-=32){ui_pointer(210,y,1);step();}
    ui_pointer(210,320,0);step();step();
    lv_area_t item;
    lv_obj_get_coords(find_label(lv_screen_active(),"外设接口"),&item);
    assert(item.y1>=90 && item.y2<854);
    go(200,(item.y1+item.y2)/2,UI_PORT);go(44,44,UI_DOOR);
    go(232,265,UI_DELAY);tap(394,239);tap(245,789);
    assert(ui_access_state()->app_parameters.relay_seconds==6);
    shot(dir,"delay",UI_DELAY);go(42,42,UI_DOOR);
    assert(find_label(s,"6 秒"));go(43,43,UI_MENU);
    go(247,175,UI_USERS);shot(dir,"users-empty",UI_USERS);
    new_person_check(dir);
    const char *names[]={"小林","周明轩","苏晴","张浩然","沈嘉怡","江一帆"};
    for(int i=0;i<6;i++){
        AccessCommand cmd={.type=ACCESS_CREATE};snprintf(cmd.employee_id,sizeof cmd.employee_id,"%04d",i+2);
        strcpy(cmd.name,names[i]);assert(!access_submit(&cmd));step();
    }
    ui_show(UI_USERS,0);shot(dir,"users",UI_USERS);
    people_layout_check(dir);
    tap(180,196);assert(find_label(s,"没有符合条件的人员"));
    tap(69,196);go(180,131,UI_USER_SEARCH);shot(dir,"search",UI_USER_SEARCH);
    tap_name_key("数字");tap_name_key("1");tap_name_key("确认");
    assert(ui_current_page()==UI_USERS && find_label(s,"工号 001") && !find_label(s,"小林"));
    tap(414,128);assert(find_label(s,"小林"));
    go(160,380,UI_USER_PROFILE);shot(dir,"form",UI_USER_PROFILE);
    profile_layout_check(dir);
    go(190,363,UI_PERIOD);shot(dir,"validity",UI_PERIOD);go(44,44,UI_USER_PROFILE);
    go(190,235,UI_EMPLOYEE_EDIT);go(44,44,UI_USER_PROFILE);
    go(190,297,UI_ROLE);shot(dir,"role",UI_ROLE);go(44,44,UI_USER_PROFILE);
    go(190,492,UI_GROUP_LIST);go(44,44,UI_USER_PROFILE);
    go(185,787,UI_CONFIRM);shot(dir,"remove-person",UI_CONFIRM);go(44,44,UI_USER_PROFILE);
    lv_obj_scroll_to_y(lv_obj_get_parent(find_label(s,"基本信息")),LV_COORD_MAX,LV_ANIM_OFF);step();shot(dir,"methods",UI_USER_PROFILE);
    go(182,506,UI_CARD_SET);shot(dir,"card-register",UI_CARD_SET);go(44,44,UI_USER_PROFILE);
    lv_obj_scroll_to_y(lv_obj_get_parent(find_label(s,"基本信息")),210,LV_ANIM_OFF);step();
    go(182,609,UI_PIN_SET);shot(dir,"pin-register",UI_PIN_SET);go(44,44,UI_USER_PROFILE);
    lv_obj_scroll_to_y(lv_obj_get_parent(find_label(s,"基本信息")),210,LV_ANIM_OFF);step();
    if(KY50_ENABLE_PALM){go(193,475,UI_PALM_ENROLL);go(44,44,UI_USER_PROFILE);}
    go(44,44,UI_USERS);go(344,42,UI_USERS_MANAGE);shot(dir,"manage",UI_USERS_MANAGE);
    go(44,44,UI_USERS);go(44,44,UI_MENU);shot(dir,"menu",UI_MENU);
    assert(find_label(s,"已登记 7 人"));
    snprintf(dbpath,sizeof dbpath,"%s/users.sqlite3",temp);
    history_check(dir,dbpath);
    ui_show(UI_NET,0);shot(dir,"net",UI_NET);eth_check(dir);wlan_check(dir);sip_check(dir);
    ui_show(UI_USB_TOOLS,0);shot(dir,"usb",UI_USB_TOOLS);
    go(200,394,UI_FEATURE);shot(dir,"upgrade",UI_FEATURE);go(42,42,UI_USB_TOOLS);
    static const struct {enum ui_page page;const char *name;} extra[]={
        {UI_ALARM,"alarm"},{UI_PORT,"port"},{UI_ATTENDANCE,"attendance"},{UI_SHIFT,"shift"},
        {UI_DEPARTMENT,"department"},{UI_RULES,"rules"},{UI_DOWNLOAD,"download"},{UI_UPLOAD,"upload"},
        {UI_LIGHT,"light"},{UI_TIME,"time"},{UI_SOUND,"sound"},{UI_INFO,"info"},{UI_DATA,"data"}};
    for(size_t i=0;i<sizeof extra/sizeof extra[0];i++){
        ui_show(extra[i].page,0);shot(dir,extra[i].name,extra[i].page);
        if(extra[i].page==UI_SHIFT)assert(find_label(s,"下午上班")&&find_label(s,"下午下班")&&!find_label(s,"13:30"));
        if(extra[i].page==UI_TIME)assert(find_label(s,"时间")&&find_label(s,"20:00:00"));
    }
    maintenance_check(dir,0);assert(ui_access_state()->count==7);
    ui_show(UI_HOME,0);
    const enum ui_page pages[]={UI_USERS,UI_DOOR,UI_ATTENDANCE,UI_QUERY,UI_DATA,UI_NET,UI_USB_TOOLS,UI_ADVANCED};
    for(int i=0;i<100;i++){
        int f=i%8;
        int point[][2]={{400,773},{!f||f==7?224:128+((f-1)%2)*224,!f?184:f==7?781:355+((f-1)/2)*149},{44,44},{44,44}};
        enum ui_page expected[]={UI_MENU,pages[f],UI_MENU,UI_HOME};
        for(int n=0;n<4;n++){
            lv_obj_update_layout(s);
            ui_pointer(point[n][0],point[n][1],1);ui_pointer(point[n][0],point[n][1],0);
            assert(ui_current_page()==expected[n]);
        }
    }
    ui_show(UI_MENU,0);
    ui_show(UI_DOOR,0);lv_obj_scroll_to_y(qy_node(5),400,LV_ANIM_OFF);step();
    shot(dir,"door-bottom",UI_DOOR);
    lv_obj_get_coords(find_label(s,"门禁时段"),&item);
    go(190,(item.y1+item.y2)/2,UI_GROUP_LIST);
    go(230,790,UI_GROUP_EDIT);go(200,421,UI_WEEK);
    tap(172,208);go(115,350,UI_NUMBER_EDIT);shot(dir,"slot-edit",UI_NUMBER_EDIT);
    const int overnight[]={2,2,0,0,0,6,0,0};
    for(int j=0;j<8;j++){int k=overnight[j]?overnight[j]-1:10;tap(90+k%3*148,390+k/3*96);}
    go(330,790,UI_WEEK);shot(dir,"week",UI_WEEK);assert(find_label(s,"22:00 - 次日 06:00"));
    tap(230,692);go(200,790,UI_GROUP_EDIT);go(200,300,UI_GROUP_TEXT);
    tap_name_key("中/英");tap_name_key("a");tap_name_key("确认");shot(dir,"group",UI_GROUP_EDIT);
    go(341,790,UI_GROUP_LIST);assert(ui_access_state()->directory.profiles==1);
    ui_show(UI_DEPARTMENT,0);step();go(200,790,UI_GROUP_EDIT);go(200,300,UI_GROUP_TEXT);
    tap_name_key("中/英");tap_name_key("b");tap_name_key("确认");go(341,790,UI_DEPARTMENT);
    assert(ui_access_state()->directory.departments==1);
    ui_show(UI_USERS,0);step();go(190,290,UI_USER_PROFILE);go(180,493,UI_GROUP_LIST);go(130,301,UI_USER_PROFILE);
    assert(ui_access_state()->users[0].department>0);
    lv_obj_scroll_to_y(lv_obj_get_parent(find_label(s,"基本信息")),210,LV_ANIM_OFF);step();
    go(182,544,UI_CARD_SET);user_ui_card("C:00010203");step();assert(ui_current_page()==UI_USER_PROFILE);
    /* A second, ordinary cardholder should still unlock during the banner. */
    const AppUser *visitor=&ui_access_state()->users[1];
    AccessCommand bind={.type=ACCESS_CARD,.local_id=visitor->local_id,.record_id=visitor->record_id,.secret="C:00040506"};
    access_context_set(CTX_BIND);assert(!access_submit(&bind));step();access_context_set(CTX_OFF);
    assert(ui_access_state()->event==ACCESS_EVENT_UPDATED);
    go(190,298,UI_ROLE);go(215,402,UI_USER_PROFILE);
    go(435,44,UI_HOME);
    lv_obj_t *home_clock=qy_node(0);
    uint64_t prompt_start=ui_monotonic_ms();
    go(400,773,UI_HOME);shot(dir,"admin",UI_HOME);
    ui_idle_tick(prompt_start+1999);
    assert(home_clock==qy_node(0)&&find_label(s,"请验证管理员"));
    ui_idle_tick(ui_monotonic_ms()+2000);step();
    assert(!find_label(s,"请验证管理员")&&home_clock==qy_node(0));
    user_ui_card("C:00010402");step();
    assert(ui_current_page()==UI_HOME&&find_label(s,"此卡未登记"));
    business_time+=2600;step();assert(!find_label(s,"请验证管理员"));
    business_time=ui_monotonic_ms()-1000;
    user_ui_card("C:00010203");step();shot(dir,"admin-pass",UI_HOME);
    char success_text[192];strcpy(success_text,ui_access_state()->recognition);
    assert(!strncmp(success_text,"验证通过  ",strlen("验证通过  ")));
    assert(home_clock==qy_node(0)&&find_label(s,success_text)&&ui_access_state()->success_sequence==1);
    assert(ui_access_state()->success_relay_seconds==6&&ui_access_state()->success_modality==CREDENTIAL_CARD);
    go(400,773,UI_MENU);go(435,44,UI_HOME);go(400,773,UI_HOME);
    assert(ui_access_state()->success_sequence==1); /* Entering and leaving the menu never pulses again. */
    assert(find_label(s,"请验证管理员"));
    business_time=ui_monotonic_ms()-500;
    user_ui_card("C:00040506");step();
    assert(ui_access_state()->success_sequence==2&&!find_label(s,"请验证管理员"));
    go(400,773,UI_HOME);assert(find_label(s,"请验证管理员"));
    ui_idle_tick(ui_monotonic_ms()+ADMIN_WINDOW_MS);step();
    assert(!find_label(s,"请验证管理员"));
    business_time=ui_monotonic_ms()-500;
    user_ui_card("C:00010203");step();
    assert(ui_access_state()->success_sequence==3&&!strcmp(success_text,ui_access_state()->recognition));
    go(400,773,UI_MENU);
    ui_show(UI_USERS,0);step();go(190,290,UI_USER_PROFILE);
    lv_obj_scroll_to_y(lv_obj_get_parent(find_label(s,"基本信息")),210,LV_ANIM_OFF);step();
    go(182,544,UI_WAY);shot(dir,"registered-way",UI_WAY);
    tap(240,453);assert(ui_current_page()==UI_WAY&&find_label(s,"请先登记其他方式或取消管理员权限"));
    go(44,44,UI_USER_PROFILE);
    lv_obj_scroll_to_y(lv_obj_get_parent(find_label(s,"基本信息")),210,LV_ANIM_OFF);step();
    go(182,609,UI_PIN_SET);
    for(int attempt=0;attempt<4;attempt++){
        for(int i=0;i<6;i++)tap(attempt==1?90:240,391);
        tap(340,780);
        if(attempt==1)assert(find_label(s,"两次密码不同，请重新输入"));
    }
    for(int i=0;ui_current_page()==UI_PIN_SET&&i<10;i++)step();
    assert(ui_current_page()==UI_USER_PROFILE&&ui_access_state()->users[0].registered==(CREDENTIAL_CARD|CREDENTIAL_PASSWORD));
    go(44,44,UI_USERS);shot(dir,"registered",UI_USERS);ui_show(UI_HOME,0);step();
    go(400,773,UI_HOME);assert(find_label(s,"请验证管理员"));
    ui_idle_tick(ui_monotonic_ms()+2000);step();assert(!find_label(s,"请验证管理员"));
    go(75,775,UI_INPUT);
    for(int i=0;i<3;i++)tap(240,680);
    tap(90,582);tap(340,780); /* Employee 0007 */
    for(int i=0;i<6;i++)tap(240,391);
    business_time=ui_monotonic_ms()-1000;tap(340,780);
    for(int i=0;ui_current_page()==UI_INPUT&&i<10;i++)step();
    assert(ui_current_page()==UI_HOME&&find_label(s,success_text)&&ui_access_state()->success_sequence==4);
    assert(ui_access_state()->success_relay_seconds==6&&ui_access_state()->success_modality==CREDENTIAL_PASSWORD);
    go(400,773,UI_MENU);
    assert(ui_access_state()->success_sequence==4);
    puts("PASS home prompt, rejected card, admin card/PIN unlock once, second tap, logout, timeout and direct entry after door match");
    ui_show(UI_USERS,0);step();go(190,290,UI_USER_PROFILE);
    go(185,787,UI_CONFIRM);go(345,785,UI_CONFIRM);shot(dir,"remove-last",UI_CONFIRM);
    go(345,785,UI_USERS);assert(ui_access_state()->count==6);
    ui_show(UI_HOME,0);step();go(400,773,UI_MENU);
    puts("PASS last admin protection, mismatched PIN, double entry, admin password login, last admin double delete and no-admin entry");
    ui_show(UI_DATA,0);step();maintenance_check(dir,1);
    ui_destroy();access_close();
    unlink(dbpath);
    snprintf(dbpath,sizeof dbpath,"%s/display-light",temp);unlink(dbpath);
    snprintf(dbpath,sizeof dbpath,"%s/app.conf",temp);unlink(dbpath);
    snprintf(dbpath,sizeof dbpath,"%s/avatars",temp);rmdir(dbpath);rmdir(temp);
    puts("PASS V2 navigation, 100 touch cycles, registration/search, policy, and handoff pages");
    return 0;
}

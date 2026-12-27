#include "ui_v2/screens.h"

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
        tap_factory(sub[i].key);shot(dir,sub[i].image,sub[i].page);go(46,45,UI_FACTORY);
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

int main(int argc,char **argv)
{
    const char *dir=argc>1?argv[1]:"/tmp";
    settings_check();
    char temp[]="/tmp/ky50-v2-XXXXXX",dbpath[180];assert(mkdtemp(temp));
    assert(!access_open_modalities(temp,&test_backend,&ui_face_backend,&ui_finger_backend));
    business_active=1;
    assert(!ui_init());
    ui_update(1,1794312000,0);
    uint64_t start=ui_monotonic_ms();
    ui_idle_tick(start+620);shot(dir,"boot-motion",UI_BOOT);
    ui_idle_tick(start+2500);shot(dir,"boot",UI_BOOT);
    /* U-Boot starts with a complete sail and just the leading tip of the bar. */
    lv_obj_set_width(qy_node(6),6);shot(dir,"boot-early",UI_BOOT);
    ui_idle_tick(start+2500);ui_render();
    unsigned bytes=UI_WIDTH*UI_HEIGHT*sizeof(uint32_t);
    uint32_t *steady=malloc(bytes);assert(steady);memcpy(steady,ui_pixels(),bytes);
    ui_show(UI_BOOT,0);ui_resume_boot_frame();
    assert(!memcmp(steady,ui_pixels(),bytes));free(steady);
    start=ui_monotonic_ms();
    ui_idle_tick(start+3000);assert(ui_current_page()==UI_BOOT);
    ui_update(1,1794312000,1);ui_idle_tick(start+3100);
    shot(dir,"home",UI_HOME);
    lv_obj_t *s=lv_screen_active();
    assert(find_label(s,"20:00")&&!lv_obj_is_hidden(qy_node(2)));
    ui_update(0,1794312000,0);shot(dir,"no-camera",UI_HOME);assert(find_label(s,"离线") && lv_obj_is_hidden(qy_node(2)));
    assert((ui_pixels()[310*480+130]>>24)==255);
    ui_update(0,0,1);shot(dir,"offline",UI_HOME);assert(find_label(s,"--:--"));
    mock.phase=WLAN_ONLINE;mock_changed=1;step();ui_update(0,1794312000,1);assert(!lv_obj_is_hidden(qy_node(2)));
    mock.phase=WLAN_IDLE;mock_changed=1;
    ui_update(1,1794312000,1);
    ui_show(UI_STANDBY,0);shot(dir,"standby",UI_STANDBY);
    go(399,771,UI_HOME);
    if(!KY50_ISP_TUNING)idle_check();
    license_check(dir);clean_preview_check(dir);
    static AccessSnapshot result;
    result.matched=1;strcpy(result.recognition,"人脸识别成功  小林\n工号 001");
    v2_access(&result);shot(dir,"pass",UI_HOME);
    result.matched=-1;strcpy(result.recognition,"未识别到已注册用户");
    v2_access(&result);shot(dir,"fail",UI_HOME);
    v2_access(ui_access_state());
    go(75,775,UI_INPUT);shot(dir,"pin",UI_INPUT);
    tap(81,375);assert(!strcmp(ui_input_text(),"1"));
    tap(82,763);assert(!*ui_input_text());
    for(int i=0;i<7;i++)tap(81,375);
    assert(!strcmp(ui_input_text(),"111111"));
    tap(376,767);assert(!*ui_input_text()&&find_label(s,"暂未开放"));
    tap(81,375);go(44,44,UI_HOME);assert(!*ui_input_text());
    go(180,775,UI_QR);shot(dir,"qr",UI_QR);go(44,44,UI_HOME);
    go(290,775,UI_BELL);shot(dir,"bell",UI_BELL);assert(!ui_take_action());
    if(KY50_LCD_RST_K13) {
        tap(240,784);assert(ui_take_action()==UI_ACTION_HANGUP);
        ui_show(UI_HOME,0);step();
        go(290,775,UI_BELL);
        ui_call_update((struct call_view){.state=CALL_RINGING,.level=4});
        assert(find_label(s,"正在等待室内响应"));
        ui_call_update((struct call_view){.state=CALL_ACTIVE,.level=4,.seconds=3});
        shot(dir,"call",UI_BELL);
        tap(95,695);assert(ui_take_action()==UI_ACTION_MUTE);
        tap(410,696);assert(ui_take_action()==UI_ACTION_LOUDER);
        tap(220,784);assert(ui_take_action()==UI_ACTION_HANGUP);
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
    go(245,793,UI_USER_ID);shot(dir,"employee",UI_USER_ID);
    tap(238,691);tap(238,691);tap(86,392);
    go(330,792,UI_USER_NAME);shot(dir,"name",UI_USER_NAME);
    tap_name_key("中/英");tap_name_key("a");tap_name_key("确认");
    assert(ui_current_page()==UI_USER_TYPES);
    go(41,44,UI_USERS);assert(find_label(s,"工号 001"));
    const char *names[]={"小林","周明轩","苏晴","张浩然","沈嘉怡","江一帆"};
    for(int i=0;i<6;i++){
        AccessCommand cmd={.type=ACCESS_CREATE};snprintf(cmd.employee_id,sizeof cmd.employee_id,"%04d",i+2);
        strcpy(cmd.name,names[i]);assert(!access_submit(&cmd));step();
    }
    ui_show(UI_USERS,0);shot(dir,"users",UI_USERS);
    tap(180,196);assert(find_label(s,"没有符合条件的人员"));
    tap(69,196);go(180,131,UI_USER_SEARCH);shot(dir,"search",UI_USER_SEARCH);
    tap_name_key("数字");tap_name_key("1");tap_name_key("确认");
    assert(ui_current_page()==UI_USERS && find_label(s,"工号 001") && !find_label(s,"小林"));
    tap(414,128);assert(find_label(s,"小林"));
    go(160,380,UI_USER_TYPES);shot(dir,"form",UI_USER_TYPES);
    if(KY50_ENABLE_PALM){go(193,540,UI_PALM_ENROLL);go(44,44,UI_USER_TYPES);}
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
    tap(199,189);assert(find_label(s,"暂未开放")&&ui_access_state()->count==7);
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
    ui_destroy();access_close();
    unlink(dbpath);
    snprintf(dbpath,sizeof dbpath,"%s/app.conf",temp);unlink(dbpath);
    snprintf(dbpath,sizeof dbpath,"%s/avatars",temp);rmdir(dbpath);rmdir(temp);
    puts("PASS V2 navigation, 100 touch cycles, registration/search, policy, and handoff pages");
    return 0;
}

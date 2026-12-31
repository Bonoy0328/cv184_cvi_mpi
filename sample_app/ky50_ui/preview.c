#include "ky50_features.h"
/* Real LVGL renderer + real input callbacks, headless host verification. */
#include "ui.h"
#include "factory_wifi.h"
#include "factory_ports.h"
#include <errno.h>
#include "eth_ui.h"
#include "sip_ui.h"
#include "sip_config.h"
#include "wlan.h"
#include "hand_overlay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <assert.h>
#include "settings.h"
#include <fcntl.h>
#include "user_ui.h"
#include "vendor/lvgl/src/widgets/buttonmatrix/lv_buttonmatrix_private.h"
static int business_active;
static uint64_t business_time=10000;
static void settings_check(void)
{
    char dir[]="/tmp/ky50-settings-XXXXXX",path[160],tmp[160];
    assert(mkdtemp(dir));enum camera_source source;
    assert(!settings_load(dir,&source)&&source==CAMERA_RGB);
    assert(!settings_save(dir,CAMERA_IR));
    snprintf(path,sizeof(path),"%s/display-source",dir);
    FILE *old=fopen(path,"rb");assert(old);
    assert(!settings_save(dir,CAMERA_DVP));
    char data[16]={0};assert(fread(data,1,15,old)==3&&!strcmp(data,"IR\n"));fclose(old);
    assert(!settings_load(dir,&source)&&source==CAMERA_DVP);
    snprintf(tmp,sizeof(tmp),"%s/display-source.tmp",dir);
    assert(!symlink(path,tmp));assert(settings_save(dir,CAMERA_RGB)<0);
    assert(!settings_load(dir,&source)&&source==CAMERA_DVP);
    FILE *f=fopen(path,"wb");assert(f);fputs("DV",f);fclose(f);
    assert(settings_load(dir,&source)<0&&source==CAMERA_RGB);
    struct playback_settings s;
    assert(!playback_load(dir,&s)&&!s.filter&&s.gain_percent==200&&s.peak_percent==100&&s.dnvqe);
    s.filter=1;
    assert(!playback_save(dir,&s)&&!playback_load(dir,&s)&&s.filter&&s.dnvqe);
    s=(struct playback_settings){0,400,77,120,8400,PLAY_FX_DEFAULTS,0};
    s.fx.eq=s.fx.compress=1;
    s.fx.band[4]=(struct playback_band){10000,-6,50};
    assert(!playback_save(dir,&s));
    assert(!playback_load(dir,&s)&&!s.filter&&s.gain_percent==400&&s.peak_percent==77&&s.low_hz==120&&s.high_hz==8400);
    assert(!s.dnvqe&&s.fx.eq&&s.fx.compress&&s.fx.band[4].hz==10000&&s.fx.band[4].db==-6&&s.fx.band[4].q10==50);
    s.fx.band[2].q10=0;
    assert(playback_save(dir,&s)<0 && !playback_load(dir,&s)&&s.fx.band[2].q10==10);
    s.high_hz=8401;
    assert(playback_save(dir,&s)<0 && !playback_load(dir,&s)&&s.high_hz==8400);
    char spk[160];snprintf(spk,sizeof(spk),"%s/speaker",dir);
    f=fopen(spk,"wb");assert(f);fputs("filter=1 gain=210 peak=90 low=100 high=4000\n",f);fclose(f);
    assert(!playback_load(dir,&s)&&s.filter&&s.dnvqe&&s.gain_percent==210&&!s.fx.eq&&!s.fx.compress&&s.fx.band[0].db==-4);
    f=fopen(spk,"wb");assert(f);fputs("filter=0 gain=294 peak=100 low=580 high=3900 fx=1,1,250:-4:10,500:-2:10,1000:0:10,2500:2:10,4000:2:10\n",f);fclose(f);
    assert(!playback_load(dir,&s)&&s.dnvqe&&s.gain_percent==294&&s.fx.eq&&s.fx.compress);
    s.dnvqe=2;assert(playback_save(dir,&s)<0);
    f=fopen(spk,"wb");assert(f);fputs("filter=1 gain=210 peak=90 low=100 high=4000 fx=1,0,100:6:5\n",f);fclose(f);
    assert(playback_load(dir,&s)<0&&s.gain_percent==200&&!s.fx.eq);
    f=fopen(spk,"wb");assert(f);fputs("filter=1 gain=800 peak=90 low=100 high=4000\n",f);fclose(f);
    assert(playback_load(dir,&s)<0&&s.gain_percent==200&&!s.filter&&s.dnvqe);
    unlink(spk);
    unlink(tmp);unlink(path);rmdir(dir);
}
static void step(void) { for(int i=0;i<4;i++) {if(business_active){access_poll(business_time+=20);ui_access_poll();}ui_process();usleep(18000);} }
static void tap(int x,int y) {ui_pointer(x,y,1);step();ui_pointer(x,y,0);step();}
#if KY50_UI_VERSION == 2
#include "vendor/lvgl/src/misc/lv_text_private.h"
static void check_glyphs(lv_obj_t *obj,const char *page)
{
    if(lv_obj_is_hidden(obj))return;
    if(lv_obj_check_type(obj,&lv_label_class)){
        const lv_font_t *font=lv_obj_get_style_text_font(obj,0);
        const char *text=lv_label_get_text(obj);
        for(uint32_t p=0;text[p];){
            uint32_t ch=lv_text_encoded_next(text,&p);
            if(ch<=32)continue;
            lv_font_glyph_dsc_t g={0};
            if(!lv_font_get_glyph_dsc(font,&g,ch,0)||g.is_placeholder||
               g.resolved_font->line_height!=font->line_height||g.resolved_font->base_line!=font->base_line){
                fprintf(stderr,"%s: missing or misaligned glyph U+%04X (line height %d)\n",page,ch,font->line_height);
                abort();
            }
            lv_font_glyph_release_draw_data(&g);
        }
    }
    for(unsigned i=0;i<lv_obj_get_child_count(obj);i++)check_glyphs(lv_obj_get_child(obj,i),page);
}
#endif
static void save(const char *dir,const char *name)
{
#if KY50_UI_VERSION == 2
    check_glyphs(lv_screen_active(),name);
#endif
    char path[512];snprintf(path,sizeof(path),"%s/%s.ppm",dir,name);
    FILE *f=fopen(path,"wb");assert(f);
    fprintf(f,"P6\n480 854\n255\n");
    /* Optional host-only RGB24 mock scene from the OEM design kit. */
    const char *scene_path=getenv("KY50_PREVIEW_RGB");
    FILE *scene=NULL;
    if(scene_path && (!strcmp(name,"pass") || !strcmp(name,"fail") || !strcmp(name,"home") ||
       !strcmp(name,"home-disconnected") || !strcmp(name,"home-wifi") || !strcmp(name,"home-dual") ||
       !strcmp(name,"call") || !strcmp(name,"offline") || !strncmp(name,"license-",8))) {
        scene=fopen(scene_path,"rb");
        assert(scene);
    }
    const uint32_t *p=ui_pixels();
    for(int y=0;y<854;y++)for(int x=0;x<480;x++) {
        unsigned v=p[y*480+x],a=v>>24;
        unsigned char b[3]={25+x/5,40+y/10,70+x/8};
        if(scene)assert(fread(b,1,3,scene)==3);
        for(int c=0;c<3;c++) b[c]=(((v>>(16-8*c))&255)*a+b[c]*(255-a)+127)/255;
        fwrite(b,1,3,f);
    }
    if(scene)fclose(scene);
    fclose(f);
}
static void speaker_check(const char *dir)
{
    int y=KY50_UI_VERSION==2?94:150, first=y+284;
    const struct playback_settings *s=ui_speaker_settings();
    assert(ui_current_page()==UI_SPEAKER && ui_speaker_level()==4);
    assert(!s->filter&&s->dnvqe&&!strcmp(ui_speaker_track(),"./spk/long.wav"));
    tap(345,y+132);assert(!s->dnvqe);
    tap(345,y+132);assert(s->dnvqe);
    static const char *const clips[]={
#define SPK_CLIP(file,label) "./spk/" file,
#include "assets/spk/tracks.def"
#undef SPK_CLIP
    };
    for(int i=0;i<18;i++) {
        tap(120,y+130);
        if(!i)save(dir,"speaker-tracks");
        int en=i>=13, j=en?i-13:i;
        tap(90+147*(j%3),y+147+399*en+70*(j/3));
        assert(!strcmp(ui_speaker_track(),clips[i]));
    }
    save(dir,"speaker-selected");
    tap(120,y+130);tap(44,KY50_UI_VERSION==2?44:94);
    assert(!strcmp(ui_speaker_track(),"./spk/en_146.wav"));
    puts("PASS DnVQE switch, all 18 prompt choices and back");
    for(int j=0;j<8;j++) {
        tap(47+j*55,y+65);
        assert(ui_speaker_level()==j+1 && ui_take_action()==UI_ACTION_NONE);
    }
    tap(70,first);tap(410,first+90);
    assert(!s->filter&&s->low_hz==580&&s->high_hz==3900);
    tap(390,y+193);assert(s->filter&&s->dnvqe);
    tap(70,first);tap(410,first+90);
    assert(s->low_hz==570 && s->high_hz==4000);
    tap(291,y+193);assert(!s->filter);
    tap(405,first);tap(150,first+90);
    assert(s->low_hz==570 && s->high_hz==4000);
    tap(410,first+180);tap(70,first+270);
    assert(s->gain_percent==201&&s->peak_percent==99);
    save(dir,"speaker-off");
    tap(390,y+193);assert(s->filter);
    tap(230,first);tap(299,first+90);
    assert(s->low_hz>=490&&s->low_hz<=530&&s->high_hz>8000);
    ui_pointer(160,first+180,1);step();ui_pointer(350,first+180,1);step();ui_pointer(350,first+180,0);step();
    assert(s->gain_percent>=390);
    tap(90,797);
    assert(!s->filter&&s->dnvqe&&s->gain_percent==200&&s->peak_percent==100&&s->low_hz==580&&s->high_hz==3900);
    tap(345,y+18);
    save(dir,"speaker-fx-off");
    tap(410,y+347);
    assert(!s->fx.eq&&s->fx.band[0].hz==250);
    tap(390,y+35);
    tap(390,y+105);
    assert(s->fx.eq&&s->fx.compress);
    save(dir,"speaker-fx");
    assert(!strcmp(ui_speaker_track(),"./spk/en_146.wav"));
    for(int j=0;j<PLAY_BANDS;j++){
        tap(64+j*88,y+220);
        int old=s->fx.band[j].hz;
        tap(410,y+347);tap(70,y+447);tap(410,y+547);
        assert(s->fx.band[j].hz==old+50&&s->fx.band[j].q10==11);
    }
    assert(s->fx.band[0].db==-5&&s->fx.band[4].db==1);
    tap(300,797);assert(ui_take_action()==UI_ACTION_SPEAKER);
    tap(294,y+35);tap(294,y+105);tap(70,y+447);tap(90,797);
    assert(s->fx.eq&&s->fx.compress&&s->fx.band[4].db==1);
    tap(300,797);assert(ui_take_action()==UI_ACTION_SPEAKER_STOP);
    ui_speaker_state(SPK_IDLE);step();
    tap(90,797);assert(s->fx.eq&&s->fx.compress&&s->fx.band[0].db==-4&&s->fx.band[4].hz==4000);
    tap(44,KY50_UI_VERSION==2?44:94);
    assert(ui_current_page()==UI_SPEAKER);
    tap(90,797);assert(!s->fx.eq&&!s->fx.compress);
    puts("PASS SDK EQ five bands, compressor, preset, playback lock and return");
    tap(389,797);assert(ui_take_action()==UI_ACTION_SPEAKER);
    tap(240,797);assert(ui_take_action()==UI_ACTION_NONE);
    tap(45,y+65);tap(390,y+193);tap(205,first+180);
    assert(ui_speaker_level()==8&&!s->filter&&s->gain_percent==200);
    tap(345,y+132);tap(120,y+130);
    assert(s->dnvqe&&!strcmp(ui_speaker_track(),"./spk/en_146.wav"));
    save(dir,"spk-playing");
    tap(389,797);assert(ui_take_action()==UI_ACTION_SPEAKER_STOP);
    ui_speaker_state(SPK_IDLE);step();
    tap(240,797);
    int count=1+sizeof(clips)/sizeof(clips[0]);
    for(int i=0;i<=2*count;i++) {
        int track=i%count;
        assert(ui_take_action()==UI_ACTION_SPEAKER);
        assert(!strcmp(ui_speaker_track(),track?clips[track-1]:"./spk/long.wav"));
        if(i==1) {
            tap(389,797);tap(45,y+65);tap(120,y+130);tap(345,y+132);tap(345,y+18);
            assert(ui_speaker_level()==8 && s->dnvqe && !strcmp(ui_speaker_track(),clips[0]));
            assert(ui_take_action()==UI_ACTION_NONE);
            save(dir,"speaker-stress");
        }
        if(i==count){step();save(dir,"speaker-stress-round");}
        if(i<2*count)ui_speaker_state(SPK_DONE);
    }
    tap(240,797);assert(ui_take_action()==UI_ACTION_SPEAKER_STOP);
    ui_speaker_state(SPK_IDLE);step();
    assert(!ui_take_action()&&!strcmp(ui_speaker_track(),"./spk/en_146.wav"));
    tap(240,797);assert(ui_take_action()==UI_ACTION_SPEAKER);
    ui_speaker_state(SPK_FAILED);step();save(dir,"speaker-stress-failed");
    assert(!ui_take_action());
    tap(240,797);assert(ui_take_action()==UI_ACTION_SPEAKER);
    ui_speaker_state(SPK_DONE);tap(240,797); /* stop in the gap before dispatch */
    assert(!ui_take_action()&&!strcmp(ui_speaker_track(),"./spk/en_146.wav"));
    tap(240,797);assert(ui_take_action()==UI_ACTION_SPEAKER);
    ui_speaker_state(SPK_DONE);tap(44,KY50_UI_VERSION==2?44:94);
    assert(ui_current_page()==UI_FACTORY&&!ui_take_action());
    ui_show(UI_SPEAKER,0);step();
    assert(!strcmp(ui_speaker_track(),"./spk/en_146.wav"));
    puts("PASS speaker stress: two complete rounds, lock, stop, failure, queued stop, back and selection");
    tap(120,y+130);tap(210,y+27);
    assert(!strcmp(ui_speaker_track(),"./spk/long.wav"));
    tap(389,797);assert(ui_take_action()==UI_ACTION_SPEAKER);
    ui_speaker_state(SPK_DONE);step();assert(!ui_take_action());
    tap(389,797);assert(ui_take_action()==UI_ACTION_SPEAKER);
    ui_speaker_state(SPK_FAILED);step();
    puts("PASS speaker filter, cutoffs, sliders, gain, ceiling, restore and playback lock");
}
static void idle_check(void)
{
    const int wake[]={KY50_ENABLE_FACE,KY50_ENABLE_PALM,KY50_BIOMETRICS,KY50_BIOMETRICS};
    for(int i=UI_FACE_PRESENT;i<=UI_IC_PRESENT;i++) {
        ui_show(UI_HOME,0);
        uint64_t start=ui_monotonic_ms();
        ui_idle_tick(start+59000);
        assert(ui_current_page()==UI_HOME);
        usleep(3000);
        ui_activity(i);
        ui_idle_tick(start+60000);
        assert(ui_current_page()==(wake[i]?UI_HOME:UI_STANDBY));
        ui_idle_tick(ui_monotonic_ms()+60000);
        assert(ui_current_page()==UI_STANDBY);
        ui_activity(i);
        assert(ui_current_page()==(wake[i]?UI_HOME:UI_STANDBY));
    }
    ui_show(UI_HOME,0);
    ui_pointer(240,420,1);
    ui_idle_tick(ui_monotonic_ms()+65000);
    assert(ui_current_page()==UI_HOME);
    ui_pointer(240,420,0);
    ui_idle_tick(ui_monotonic_ms()+60000);
    assert(ui_current_page()==UI_STANDBY);
    tap(390,790);
    assert(ui_current_page()==UI_HOME);
    puts("PASS home idle timer, held touch, consumed wake tap, raw face/hand and ID/IC gating");
}
#include "tools/user_ui_test.inc"
static lv_obj_t *find_label(lv_obj_t *obj,const char *text)
{
    if(lv_obj_check_type(obj,&lv_label_class)&&!strcmp(lv_label_get_text(obj),text)) return obj;
    for(unsigned i=0;i<lv_obj_get_child_count(obj);i++) {
        lv_obj_t *found=find_label(lv_obj_get_child(obj,i),text);
        if(found) return found;
    }
    return NULL;
}
/* Touch real button centres. An off-screen control or one hidden behind
 * another button must fail the same way it would on the 480 x 854 panel. */
static void tap_factory(const char *label)
{
    enum ui_page page=ui_current_page();
    assert(page==UI_FACTORY || page==UI_RTC_TEST || page==UI_WIEGAND_TEST ||
           page==UI_RS485 || page==UI_RS232 || page==UI_UART1 || page==UI_USB_HOST || page==UI_FEATURE);
    lv_obj_t *screen=lv_screen_active();
    lv_obj_update_layout(screen);
    lv_obj_t *text=find_label(screen,label);
    if(!text)fprintf(stderr,"Missing factory control: %s\n",label);
    assert(text);
    lv_obj_t *button=lv_obj_get_parent(text);
    lv_area_t rect;
    lv_obj_get_coords(button,&rect);
    assert(rect.x1>=0 && rect.x2<UI_WIDTH && rect.y1>=0 && rect.y2<UI_HEIGHT);
    if(page==UI_FACTORY)assert(lv_obj_get_height(text)<=24 && lv_obj_get_width(button)==144);
    else assert(lv_obj_get_height(text)<=32 && lv_obj_get_width(button)>=208);
    tap((rect.x1+rect.x2)/2,(rect.y1+rect.y2)/2);
}

/* Exercise the real LVGL controls without operating on the host's NIC. */
static EthConfig test_saved,test_live;
static int applied;
void eth_client_read(EthConfig *saved,EthConfig *live)
{
    if(saved)*saved=test_saved;
    *live=test_live;
}
int eth_client_start(EthConfig *cfg)
{
    assert(!eth_validate(cfg));
    test_saved=*cfg;
    if(!cfg->manual)test_live=(EthConfig){0};
    ++applied;return ETH_OK;
}
int eth_client_poll(void) {return ETH_OK;}

static void eth_type(const char *s)
{
    for(;*s;s++) {
        int i=*s=='.'?9:*s=='0'?10:*s-'1';
        tap(92+148*(i%3),538+62*(i/3));
    }
}
static struct wlan_status mock;
static int mock_changed;
void wlan_init(void) {}
void wlan_exit(void) {}
int wlan_poll(struct wlan_status *s)
{
    if(!mock_changed)return 0;
    *s=mock;mock_changed=0;return 1;
}
int wlan_send(const struct wlan_request *r)
{
    mock_changed=1;
    if(r->cmd==WLAN_SCAN) {
        mock.count=6;
        const char *ssids[]={"KY50-Lab","会议室 Wi-Fi","Guest Network","Studio 2.4G","A very long network name 1234567","Lobby"};
        for(int i=0;i<6;i++) {
            strcpy(mock.ap[i].name,ssids[i]);
            snprintf(mock.ap[i].hex,sizeof(mock.ap[i].hex),"%02x",i);
            mock.ap[i].security=i==2?WLAN_OPEN:i==3?WLAN_OTHER:WLAN_PSK;
            mock.ap[i].dbm=-41-i*10;
        }
    } else if(r->cmd==WLAN_JOIN || r->cmd==WLAN_REJOIN) {
        if(r->cmd==WLAN_JOIN) {
            if(r->ap.security==WLAN_PSK)assert(!strcmp(r->pass,"12345678"));
            mock.saved=r->ap;
        }
        mock.current=mock.saved;mock.phase=WLAN_ONLINE;
        strcpy(mock.ip,"192.168.31.95");
    } else {
        mock.phase=WLAN_IDLE;mock.ip[0]=0;
        if(r->cmd==WLAN_FORGET)mock.saved=(struct wlan_ap){0};
    }
    return 0;
}
static void wlan_check(const char *dir)
{
    lv_obj_t *s=lv_screen_active();
    assert(find_label(s,"Wi-Fi 连接"));tap(235,KY50_UI_VERSION==2?261:365);
    assert(ui_current_page()==UI_WLAN && find_label(s,"KY50-Lab"));save(dir,"wlan");
    tap(384,804);assert(find_label(s,"Lobby"));tap(90,804);
    tap(200,385);assert(find_label(s,"请输入密码"));
    for(int i=0;i<8;i++)tap(33+46*i,565);
    assert(find_label(s,"********") && !find_label(s,"12345678"));save(dir,"wlan-key");
    tap(393,356);assert(find_label(s,"12345678"));tap(393,356);
    tap(148,808);save(dir,"wlan-symbols");tap(148,808);
    tap(218,483);assert(find_label(s,"IP  192.168.31.95"));save(dir,"wlan-online");
    tap(278,241);assert(mock.phase==WLAN_IDLE && mock.saved.hex[0]);
    tap(278,241);assert(mock.phase==WLAN_ONLINE);
    tap(396,241);save(dir,"wlan-forget");tap(350,500);assert(!mock.saved.hex[0]);
    tap(222,550);assert(find_label(s,"确认连接此开放网络?"));tap(40,KY50_UI_VERSION==2?45:105);
    tap(40,KY50_UI_VERSION==2?45:105);assert(ui_current_page()==(KY50_UI_VERSION==2?UI_NET:UI_FEATURE));
    puts("PASS Wi-Fi paging, password masking, connect, disconnect, rejoin and forget");
}
static void sip_check(const char *dir)
{
    lv_obj_t *s=lv_screen_active();
    if(!KY50_LCD_RST_K13) {assert(!find_label(s,"可视对讲"));return;}
    char tmp[]="/tmp/ky50-sip-XXXXXX",path[100];
    assert(mkdtemp(tmp));sip_ui_set_directory(tmp);unsetenv("KY50_SIP_PEER");
    int y=KY50_UI_VERSION==2?337:492,back=KY50_UI_VERSION==2?45:100;
    assert(find_label(s,"可视对讲"));tap(212,y);
    assert(ui_current_page()==UI_INTERCOM_SETTINGS);
    assert(find_label(s,"192.168.31.57") && find_label(s,"5060") && find_label(s,"1001"));
    save(dir,"sip");
    eth_type("224.1.2.3");tap(230,806);assert(find_label(s,"请输入有效的 IP 地址"));
    eth_type("192.168.31.76");tap(210,310);eth_type("65536");tap(230,806);
    assert(find_label(s,"端口范围 1 - 65535"));eth_type("5070");
    tap(210,373);tap(411,373);tap(230,806);assert(find_label(s,"请输入数字分机号"));
    eth_type("0009");tap(400,430);tap(400,430);tap(320,180);
    tap(230,806);assert(find_label(s,"设置已保存"));save(dir,"sip-saved");
    struct sip_config cfg;
    assert(!sip_config_load(tmp,&cfg) && !cfg.enabled && cfg.volume==6);
    assert(!strcmp(cfg.ip,"192.168.31.76") && !strcmp(cfg.port,"5070") && !strcmp(cfg.extension,"0009"));
    tap(220,250);eth_type("1");tap(48,back);tap(212,y);
    assert(find_label(s,"192.168.31.76") && find_label(s,"0009"));
    tap(80,180);tap(190,430);tap(220,806);
    assert(!sip_config_load(tmp,&cfg) && cfg.enabled && cfg.volume==5);
    tap(48,back);assert(ui_current_page()==(KY50_UI_VERSION==2?UI_NET:UI_FEATURE));
    snprintf(path,sizeof(path),"%s/sip-peer",tmp);
    assert(!unlink(path) && !rmdir(tmp));sip_ui_set_directory("/tmp");
    puts("PASS SIP settings navigation, IPv4/port/extension validation, save, volume, toggle and discard");
}
static void eth_check(const char *dir)
{
    lv_obj_t *screen=lv_screen_active();
    test_live=(EthConfig){.value={"192.168.31.84","192.168.31.1","255.255.255.0"}};
    assert(find_label(screen,"ETH 设置"));save(dir,"communication");
    tap(220,KY50_UI_VERSION==2?186:230);assert(ui_current_page()==UI_ETH);
    assert(find_label(screen,"192.168.31.84") && find_label(screen,"192.168.31.1") && find_label(screen,"255.255.255.0"));
    save(dir,"eth-dhcp");
    tap(225,268);tap(415,268);tap(94,540);tap(230,806);
    assert(!applied && find_label(screen,"192.168.31.84"));
    strcpy(test_live.value[ETH_IP],"192.168.31.85");
    usleep(520000);step();assert(find_label(screen,"192.168.31.85"));
    tap(345,186);save(dir,"eth-static");
    eth_type("999");tap(230,806);assert(!applied && find_label(screen,"请输入有效的 IP 地址"));
    eth_type("192.168.31.90");tap(220,340);tap(418,340);eth_type("192.168.31.2");
    tap(220,420);eth_type("255.255.255.128");
    tap(230,806);assert(applied==1 && test_saved.manual);
    assert(!strcmp(test_saved.value[ETH_IP],"192.168.31.90"));
    assert(!strcmp(test_saved.value[ETH_GATEWAY],"192.168.31.2"));
    assert(!strcmp(test_saved.value[ETH_MASK],"255.255.255.128"));
    tap(52,KY50_UI_VERSION==2?45:100);assert(ui_current_page()==(KY50_UI_VERSION==2?UI_NET:UI_FEATURE));
    tap(220,KY50_UI_VERSION==2?186:230);assert(find_label(screen,"192.168.31.90"));
    tap(409,269);tap(52,KY50_UI_VERSION==2?45:100);tap(220,KY50_UI_VERSION==2?186:230);
    assert(find_label(screen,"192.168.31.90") && applied==1);
    tap(115,190);assert(!find_label(screen,"192.168.31.90"));
    tap(230,806);assert(applied==2 && !test_saved.manual);
    assert(find_label(screen,"等待 DHCP 分配地址"));
    assert(!find_label(screen,"192.168.31.85"));save(dir,"eth-wait");
    tap(52,KY50_UI_VERSION==2?45:100);assert(ui_current_page()==(KY50_UI_VERSION==2?UI_NET:UI_FEATURE));
    puts("PASS ETH read-only DHCP, lease refresh, manual entry, validation, save, cancel and return to DHCP");
}

static void license_check(const char *dir)
{
    ui_license_update(LICENSE_REQUIRED);step();
    assert(!!find_label(lv_screen_active(),"设备未授权")==!!KY50_DEVICE_LICENSE);
    assert(!!find_label(lv_screen_active(),"请求设备授权")==!!KY50_DEVICE_LICENSE);
    assert(ui_take_action()==UI_ACTION_NONE);
    if(!KY50_DEVICE_LICENSE) {
        tap(240,572);assert(ui_take_action()==UI_ACTION_NONE);
        puts("PASS licence controls absent with all biometric switches off");
        return;
    }
    save(dir,"license-required");
    ui_idle_tick(ui_monotonic_ms()+60000);
    if(KY50_ISP_TUNING)assert(ui_current_page()==UI_HOME);
    else {
        assert(ui_current_page()==UI_STANDBY);
        tap(240,572);assert(ui_current_page()==UI_HOME && ui_take_action()==UI_ACTION_NONE);
    }
    tap(240,572);assert(ui_take_action()==UI_ACTION_AUTHORIZE);
    ui_update(0,1794312000,1);
    ui_license_update(LICENSE_NO_NETWORK);step();save(dir,"license-network");
    assert(find_label(lv_screen_active(),"请连接网线或 Wi-Fi 后重试"));
    mock.phase=WLAN_ONLINE;mock_changed=1;step();ui_update(0,1794312000,1);
    tap(240,572);assert(ui_take_action()==UI_ACTION_AUTHORIZE);
    ui_license_update(LICENSE_REQUESTING);step();save(dir,"license-pending");
    tap(240,572);assert(ui_take_action()==UI_ACTION_NONE);
    ui_license_update(LICENSE_FAILED);step();
    assert(find_label(lv_screen_active(),"授权失败，点击重试"));
    tap(390,790);assert(ui_current_page()==UI_MENU);
    assert(!find_label(lv_screen_active(),"设备未授权"));
    tap(52,KY50_UI_VERSION==2?45:100);assert(ui_current_page()==UI_HOME);
    tap(240,572);assert(ui_take_action()==UI_ACTION_AUTHORIZE);
    ui_license_update(LICENSE_VERIFIED);step();save(dir,"license-verified");
    assert(find_label(lv_screen_active(),"设备已授权"));
    tap(240,572);assert(ui_take_action()==UI_ACTION_NONE);
    ui_license_update(LICENSE_HIDDEN);ui_show(UI_HOME,0);step();
    assert(!find_label(lv_screen_active(),"设备未授权"));
    mock.phase=WLAN_IDLE;mock_changed=1;step();ui_update(1,1794312000,1);
    puts("PASS licence prompt, no auto-submit, wake protection, network hint, Wi-Fi retry and duplicate suppression");
}
static void lights_check(const char *dir)
{
    ui_factory_lights(0,0);ui_factory_status("请选择测试项目");step();save(dir,"factory-lights-off");
    assert(find_label(lv_screen_active(),"开启白光灯"));
    assert(find_label(lv_screen_active(),"开启红外灯"));
    tap_factory("开启白光灯");assert(ui_take_action()==UI_ACTION_WHITE_LIGHT);
    /* The button must wait for the hardware result, not show optimistic ON. */
    assert(find_label(lv_screen_active(),"开启白光灯"));
    ui_factory_lights(1,0);
    assert(find_label(lv_screen_active(),"关闭白光灯"));
    assert(find_label(lv_screen_active(),"开启红外灯"));
    tap_factory("开启红外灯");assert(ui_take_action()==UI_ACTION_IR_LIGHT);
    ui_factory_lights(1,1);ui_factory_status("红外灯已开启");step();save(dir,"factory-lights-on");
    assert(find_label(lv_screen_active(),"关闭红外灯"));
    ui_show(UI_CAMERA_PREVIEW,0);ui_factory_lights(0,1);step();
    tap(45,35);assert(ui_current_page()==UI_FACTORY);
    assert(find_label(lv_screen_active(),"开启白光灯"));
    assert(find_label(lv_screen_active(),"关闭红外灯"));
    tap_factory("关闭红外灯");assert(ui_take_action()==UI_ACTION_IR_LIGHT);
    ui_factory_lights(0,0);
    ui_factory_lights(-1,-1);ui_factory_status("灯控设备不可用或操作失败");step();save(dir,"factory-lights-unavailable");
    assert(find_label(lv_screen_active(),"设备不可用"));
    tap_factory("开启白光灯");assert(ui_take_action()==UI_ACTION_WHITE_LIGHT);
    assert(find_label(lv_screen_active(),"设备不可用"));
    ui_factory_lights(0,0);
    puts("PASS factory light touch: independent actions, result-driven states, page return, unavailable retry");
}
static void rtsp_check(const char *dir)
{
    ui_show(UI_FACTORY,0);ui_factory_rtsp(0);step();
    assert(find_label(lv_screen_active(),"开启RTSP"));
    tap_factory("开启RTSP");assert(ui_take_action()==UI_ACTION_RTSP);
    assert(find_label(lv_screen_active(),"开启RTSP"));
    ui_factory_rtsp(1);step();tap_factory("正在开启");assert(ui_take_action()==UI_ACTION_NONE);
    ui_factory_rtsp(2);ui_factory_status("RTSP已开启：8554 /rgb /ir /dvp");step();save(dir,"factory-rtsp-on");
    assert(find_label(lv_screen_active(),"关闭RTSP"));
    ui_show(UI_CAMERA_PREVIEW,0);step();tap(45,35);
    assert(find_label(lv_screen_active(),"关闭RTSP"));
    tap_factory("关闭RTSP");assert(ui_take_action()==UI_ACTION_RTSP);
    ui_factory_rtsp(3);step();tap_factory("正在关闭");assert(ui_take_action()==UI_ACTION_NONE);
    ui_factory_rtsp(-1);step();tap_factory("开启RTSP");assert(ui_take_action()==UI_ACTION_RTSP);
    ui_factory_rtsp(0);step();save(dir,"factory-rtsp-off");
    puts("PASS RTSP touch: result-driven state, busy suppression, return, stop and failure retry");
}
static void clean_preview_check(const char *dir)
{
    ui_show(UI_HOME,0);ui_update(1,1794312000,1);step();ui_render();
    assert(lv_obj_get_child_count(lv_layer_top())==0);
    /* The kit's top shade extends to y=145. No detection strip or
     * other widgets may cover the transparent camera window. */
    for(int y=KY50_UI_VERSION==2?104:146;y<(KY50_UI_VERSION==2?709:657);y++)for(int x=0;x<480;x++)assert((ui_pixels()[y*480+x]>>24)==0);
    unsigned a=ui_pixels()[(KY50_UI_VERSION==2?52:100)*480+210]>>24;
    assert(a>0 && a<(KY50_UI_VERSION==2?255:100));
    save(dir,"home-no-hand-status");
    HandOverlay hand={.angles_valid=1,.pitch=-12.3f,.yaw=31.5f,.roll=-179.9f};
    uint32_t before[44*UI_WIDTH],visible[44*UI_WIDTH];
    const uint32_t *row=ui_pixels()+(KY50_UI_VERSION==2?573:694)*UI_WIDTH;
    memcpy(before,row,sizeof(before));
    ui_palm_angles(&hand);ui_render();
    const int angles=KY50_ENABLE_PALM&&KY50_SHOW_PALM_ANGLES;
    assert(!!find_label(lv_screen_active(),"Pitch")==angles);
    if(angles) {
        assert(memcmp(before,row,sizeof(before)));
        assert(find_label(lv_screen_active(),"-12.3°")&&find_label(lv_screen_active(),"31.5°"));
        assert(find_label(lv_screen_active(),"-179.9°"));
        memcpy(visible,row,sizeof(visible));
        save(dir,"home-palm-angles");
        hand.angles_valid=0;
        ui_palm_angles(&hand);ui_render();
        assert(memcmp(visible,row,sizeof(visible)));
        assert(find_label(lv_screen_active(),"--")&&!find_label(lv_screen_active(),"-179.9°"));
        save(dir,"home-palm-2d");
    } else assert(!memcmp(before,row,sizeof(before)));
    ui_palm_angles(NULL);ui_render();
    assert(!memcmp(before,row,sizeof(before)));
    ui_show(UI_CAMERA_PREVIEW,0);step();ui_render();
    for(int y=82;y<118;y++)for(int x=12;x<298;x++)assert((ui_pixels()[y*480+x]>>24)==0);
    save(dir,"camera-no-hand-status");
    hand.angles_valid=1;hand.roll=0;
    ui_palm_angles(&hand);ui_render();
    assert(!!(ui_pixels()[716*UI_WIDTH+240]>>24)==angles);
    ui_show(UI_HOME,0);ui_palm_angles(NULL);ui_render();
    assert(!memcmp(before,row,sizeof(before)));
    puts(angles?"PASS palm angles on home and camera, 2D fallback, disappearance and page change":
                "PASS palm angle overlay disabled, unchanged home and camera");
    puts("PASS removed detection/status overlays: clean home/preview pixels and empty top layer");
}
#if KY50_UI_VERSION == 2
#include "ui_v2/preview.inc"
#else
int main(int argc,char **argv)
{
    const char *dir=argc>1?argv[1]:"/tmp";char t[96];
    settings_check();
    assert(ui_time_text(0,t,sizeof(t))==0);
    assert(ui_time_text(1704124800,t,sizeof(t))==1);
    assert(!strcmp(t,"2024年01月02日 00:00:00"));
    char initial[]="/tmp/ky50-v1-initial-XXXXXX",item[128];
    assert(mkdtemp(initial)&&!access_open(initial,NULL));
    business_active=1;
    assert(ui_init()==0);ui_update(1,1794312000,0);
    uint64_t start=ui_monotonic_ms();
    ui_boot_tick(start+350,0);step();save(dir,"boot");
    assert(ui_current_page()==UI_BOOT);
    ui_boot_tick(start+3100,1);assert(ui_current_page()==UI_BOOT);
    ui_update(1,1794312000,1);ui_boot_tick(start+3110,1);step();
    assert(ui_current_page()==UI_HOME);
    lv_obj_t *clock=find_label(lv_screen_active(),"20:00:00");
    lv_obj_t *date=find_label(lv_screen_active(),"2026年11月10日  星期二");
    assert(clock && date);
    assert(lv_obj_get_height(clock)==lv_obj_get_style_text_font(clock,0)->line_height);
    assert(lv_obj_get_height(date)==lv_obj_get_style_text_font(date,0)->line_height);
    assert(lv_obj_get_height(clock)>lv_obj_get_height(date));
    assert(lv_obj_get_y(clock)+lv_obj_get_height(clock)/2==lv_obj_get_y(date)+lv_obj_get_height(date)/2);
    assert(lv_obj_get_x(clock)+lv_obj_get_width(clock)<lv_obj_get_x(date));
    assert(lv_obj_get_x(date)+lv_obj_get_width(date)<=384);
    save(dir,"home");
    ui_update(1,1798732799,1);step();
    assert(find_label(lv_screen_active(),"23:59:59")==clock);
    assert(find_label(lv_screen_active(),"2026年12月31日  星期四")==date);
    assert(lv_obj_get_height(clock)==lv_obj_get_style_text_font(clock,0)->line_height);
    assert(lv_obj_get_height(date)==lv_obj_get_style_text_font(date,0)->line_height);
    save(dir,"home-year-end");
    ui_update(1,1798732800,1);step();
    assert(find_label(lv_screen_active(),"00:00:00")==clock);
    assert(find_label(lv_screen_active(),"2027年01月01日  星期五")==date);
    ui_update(0,0,0);ui_show(UI_BOOT,0);
    ui_boot_tick(ui_monotonic_ms()+8010,1);step();assert(ui_current_page()==UI_HOME);
    assert(find_label(lv_screen_active(),"--:--:--"));
    assert(find_label(lv_screen_active(),"北京时间待校准"));
    ui_update(1,1794312000,1);
    puts("PASS camera-ready boot, camera timeout, single-line clock");
    license_check(dir);
    ui_idle_tick(ui_monotonic_ms()+60001);step();
    if(KY50_ISP_TUNING) {
        assert(ui_current_page()==UI_HOME);
        puts("PASS ISP tuning preview remains on after idle timeout");
    } else {
        assert(ui_current_page()==UI_STANDBY);
        save(dir,"standby");
        tap(390,790);assert(ui_current_page()==UI_HOME);
        idle_check();
    }
    tap(240,794);
    if(KY50_LCD_RST_K13) {
        assert(ui_current_page()==UI_BELL);
        ui_call_update((struct call_view){CALL_ACTIVE,75,0,4});step();
        assert(find_label(lv_screen_active(),"视频通话中"));save(dir,"bell");
        tap(91,702);assert(ui_take_action()==UI_ACTION_MUTE);
        tap(420,702);assert(ui_take_action()==UI_ACTION_LOUDER);
        tap(205,702);assert(ui_take_action()==UI_ACTION_QUIETER);
        tap(240,784);assert(ui_take_action()==UI_ACTION_HANGUP);
        ui_show(UI_HOME,0);step();
    } else {
        assert(ui_current_page()==UI_HOME);
        assert(find_label(lv_screen_active(),"门铃暂未实现"));save(dir,"bell");
    }
    assert((ui_pixels()[300*480+240]>>24)==0);
    assert((ui_pixels()[10*480+240]>>24)>0&&(ui_pixels()[10*480+240]>>24)<255);
    tap(390,790);assert(ui_current_page()==UI_MENU);ui_update(1,1794312000,1);step();save(dir,"menu");
    ui_idle_tick(ui_monotonic_ms()+65000);assert(ui_current_page()==UI_MENU);
    for(int i=0;i<8;i++) {
        tap(110+(i%2)*224,230+(i/2)*158);assert(ui_current_page()==(i==7?UI_ADVANCED:i==0?UI_USERS:UI_FEATURE));
        if(!i)save(dir,"feature");
        if(i==3) {
            save(dir,"usb-upgrade");
            tap_factory("开始升级");
            assert(!find_label(lv_screen_active(),"确认安装"));
            tap_factory("检测升级包");
            assert(find_label(lv_screen_active(),"签名和文件校验通过"));
            tap_factory("开始升级");step();save(dir,"usb-confirm");
            assert(find_label(lv_screen_active(),"确认安装"));
            assert(find_label(lv_screen_active(),"确认后开始写入，完成后自动重启"));
            tap_factory("取消");
            assert(find_label(lv_screen_active(),"已取消，设备未升级"));
        }
        if(i==7) {
            save(dir,"advanced");tap(240,230);assert(ui_current_page()==UI_FACTORY);
            ui_set_source("RGB");ui_factory_lights(0,0);step();save(dir,"factory");
            assert(!find_label(lv_screen_active(),"更多测试"));
            if(KY50_LCD_RST_K13) {
                const char *rows[]={"RGB显示","屏幕测试","开启白光灯","SPK测试",
                                    "IC刷卡测试","Wi-Fi测试","继电器测试","RS485测试",
                                    "USB Host测试","开门按键"};
                lv_obj_update_layout(lv_screen_active());
                const int top[]={188,253,318,383,448,513,578,643,708,778};
                _Static_assert(sizeof(rows)/sizeof(*rows)==sizeof(top)/sizeof(*top),"factory row count");
                for(unsigned r=0;r<sizeof(rows)/sizeof(*rows);r++) {
                    lv_obj_t *label=find_label(lv_screen_active(),rows[r]);
                    assert(label);
                    lv_area_t pos;
                    lv_obj_get_coords(lv_obj_get_parent(label),&pos);
                    assert(pos.y1==top[r]);
                }
            }
            tap_factory("防拆报警测试");assert(ui_current_page()==UI_TAMPER);
            assert(ui_take_action()==UI_ACTION_NONE);
            ui_tamper_update(TAMPER_PRESS,1);step();save(dir,"factory-tamper");
            assert(find_label(lv_screen_active(),"已松开"));
            ui_tamper_update(TAMPER_RELEASE,0);step();
            assert(find_label(lv_screen_active(),"已按下"));
            ui_tamper_update(TAMPER_PASSED,1);step();save(dir,"factory-tamper-pass");
            assert(find_label(lv_screen_active(),"防拆输入测试通过"));
            tap(240,770);assert(ui_take_action()==UI_ACTION_TAMPER_RESET);
            ui_tamper_update(TAMPER_BUSY,-1);step();
            assert(find_label(lv_screen_active(),"GPIOA14 已被占用"));
            tap(45,100);assert(ui_current_page()==UI_FACTORY);
            ui_tamper_update(TAMPER_FAILED,-1);
            static const char *const keys[]={NULL,"RGB显示","IR显示","DVP显示","继电器测试",
                "门铃测试",NULL,"开启白光灯","开启红外灯","SPK测试","MIC测试",
                "IC刷卡测试","ID刷卡测试","人脸双摄对齐"};
            for(int k=1;k<14;k++) {
                if(!keys[k] || (!KY50_LCD_RST_K13&&(k==9||k==10)) || (!KY50_ENABLE_FACE&&k==13))continue;
                tap_factory(keys[k]);
                enum ui_action a=ui_take_action();
                if(k<=3) assert(a==(enum ui_action)(UI_ACTION_RGB+k-1));
                else if(k==4) assert(a==UI_ACTION_RELAY);
                else if(k==5) {
                    assert(a==UI_ACTION_BELL && ui_current_page()==UI_FACTORY);
                    assert(find_label(lv_screen_active(),"门铃输出  J19  12 脚 BL+   14 脚 BL-"));
                    assert(find_label(lv_screen_active(),"输出 1 秒"));
                    ui_io_result(IO_BELL,"输出中");step();
                    assert(find_label(lv_screen_active(),"输出中"));
                    save(dir,"factory-bell");
                    ui_io_result(IO_BELL,"输出完成");step();
                    assert(find_label(lv_screen_active(),"输出完成"));
                }
                else if(k==7) assert(a==UI_ACTION_WHITE_LIGHT);
                else if(k==8) assert(a==UI_ACTION_IR_LIGHT);
                else if(k==9) {
                    assert(a==UI_ACTION_NONE);
                    if(KY50_LCD_RST_K13) {
                        assert(ui_current_page()==UI_SPEAKER && ui_speaker_level()==4);
                        save(dir,"spk");
                        speaker_check(dir);
                        tap(45,100);
                    }
                    assert(ui_current_page()==UI_FACTORY);
                }
                else if(k==10) {
                    assert(a==UI_ACTION_NONE);
                    if(KY50_LCD_RST_K13) {
                        assert(ui_current_page()==UI_MIC && ui_mic_level()==4);
                        save(dir,"mic");
                        tap(350,700);assert(ui_take_action()==UI_ACTION_NONE);
                        tap(128,700);assert(ui_take_action()==UI_ACTION_MIC_RECORD);
                        ui_mic_state(MIC_RECORDING,4100,6350);step();save(dir,"mic-recording");
                        tap(73,501);tap(350,700);
                        assert(ui_mic_level()==4 && ui_take_action()==UI_ACTION_NONE);
                        tap(128,700);assert(ui_take_action()==UI_ACTION_MIC_STOP);
                        ui_mic_state(MIC_READY,4200,0);step();
                        tap(73,581);assert(ui_mic_level()==5);
                        tap(350,700);assert(ui_take_action()==UI_ACTION_MIC_PLAY);
                        ui_mic_state(MIC_PLAYING,4200,0);step();
                        tap(128,700);assert(ui_take_action()==UI_ACTION_NONE);
                        tap(350,700);assert(ui_take_action()==UI_ACTION_MIC_STOP);
                        ui_mic_state(MIC_DONE,4200,0);step();
                        tap(128,700);assert(ui_take_action()==UI_ACTION_MIC_RECORD);
                        ui_mic_state(MIC_FAILED,0,0);step();
                        tap(350,700);assert(ui_take_action()==UI_ACTION_NONE);
                        tap(45,100);
                    }
                    assert(ui_current_page()==UI_FACTORY);
                }
                else if(k==11) assert(a==UI_ACTION_IC);
                else if(k==12) assert(a==UI_ACTION_ID);
                else if(k==13) assert(a==(KY50_ENABLE_FACE?UI_ACTION_FACE_IR_CALIBRATE:UI_ACTION_NONE));
                else assert(a==UI_ACTION_NONE);
            }
            if(KY50_LCD_RST_K13) {
                tap_factory("TTS测试");assert(ui_current_page()==UI_TTS);
                save(dir,"tts");
                tap(318,787);assert(ui_take_action()==UI_ACTION_NONE);
                tap_name_key("z");tap_name_key("h");tap_name_key("a");tap_name_key("n");tap_name_key("g");
                tap(318,787);assert(ui_take_action()==UI_ACTION_NONE);
                tap(95,310);tap_name_key("中/英");tap_name_key("大写");tap_name_key("A");
                tap_name_key("小写");tap_name_key("b");tap_name_key("空格");tap_name_key("数字");
                tap_name_key("0");tap_name_key("9");tap_name_key("1");tap_name_key("删除");
                assert(!strcmp(ui_tts_text(),"张Ab 09"));
                for(int j=1;j<=8;j++) {tap(96+(j-1)*50,661);assert(ui_tts_level()==j);}
                save(dir,"tts-mixed");
                tap(318,787);assert(ui_take_action()==UI_ACTION_TTS);
                tap_name_key("1");assert(!strcmp(ui_tts_text(),"张Ab 09"));
                ui_tts_state(TTS_PLAYING);step();tap(318,787);assert(ui_take_action()==UI_ACTION_TTS_STOP);
                ui_tts_state(TTS_IDLE);step();tap(88,787);assert(!*ui_tts_text());
                tap(42,98);assert(ui_current_page()==UI_FACTORY);
            }
            tap_factory("Wi-Fi测试");assert(ui_current_page()==UI_WIFI);
            struct wifi_report wifi={.state={.host=1,.loaded=1}};
            ui_wifi_update(&wifi);step();save(dir,"wifi");
            assert(find_label(lv_screen_active(),"已加载"));
            tap(125,780);assert(ui_take_action()==UI_ACTION_WIFI);
            wifi.phase=WIFI_RUNNING;ui_wifi_update(&wifi);step();
            tap(125,780);assert(ui_take_action()==UI_ACTION_NONE);
            wifi.phase=WIFI_FINISHED;wifi.rc=-ENODEV;wifi.attempt=1;
            ui_wifi_update(&wifi);step();save(dir,"wifi-absent");
            assert(find_label(lv_screen_active(),"未发现 SDIO 设备"));
            tap(342,780);assert(ui_take_action()==UI_ACTION_WIFI_REPEAT);
            wifi.phase=WIFI_RUNNING;wifi.repeat=1;wifi.attempt=12;
            ui_wifi_update(&wifi);step();save(dir,"wifi-repeat");
            tap(342,780);assert(ui_take_action()==UI_ACTION_WIFI_STOP);
            wifi.phase=WIFI_FINISHED;wifi.rc=-ECANCELED;ui_wifi_update(&wifi);step();
            assert(find_label(lv_screen_active(),"测试已停止"));
            wifi.state.present=1;wifi.state.vendor=0x024c;wifi.state.device=0xf179;
            wifi.rc=-ENXIO;ui_wifi_update(&wifi);step();
            assert(find_label(lv_screen_active(),"024C:F179"));
            assert(find_label(lv_screen_active(),"无线驱动未绑定"));
            wifi.state.bound=wifi.state.wlan=1;wifi.rc=0;ui_wifi_update(&wifi);step();
            assert(find_label(lv_screen_active(),"未发现热点"));
            wifi.scan=(struct wifi_result){.count=12,.dbm=-42,.ssid="KY50-TEST"};
            ui_wifi_update(&wifi);step();save(dir,"wifi-success");
            assert(find_label(lv_screen_active(),"KY50-TEST"));
            memset(wifi.scan.ssid,'W',32);ui_wifi_update(&wifi);step();save(dir,"wifi-long");
            tap(50,100);assert(ui_current_page()==UI_FACTORY);
            ui_wifi_update(&wifi); /* A late result must not touch the old screen. */
            tap_factory("Wi-Fi 扫描");assert(ui_take_action()==UI_ACTION_WIFI);
            ui_io_result(IO_WIFI,"12 AP  -42 dBm\nKY50-TEST");step();save(dir,"factory-scan");
            tap_factory("以太网测试");assert(ui_take_action()==UI_ACTION_ETH);
            ui_io_result(IO_ETH,"100M 全双工\n192.168.31.84");
            ui_io_result(IO_WG_LEVEL,"D0=1   D1=0");
            for(int j=0;j<3;j++)ui_io_result(IO_KEY+j,j?"高电平":"低电平");
            step();assert(find_label(lv_screen_active(),"100M 全双工\n192.168.31.84"));
            save(dir,"factory-io-results");
            ui_factory_status("开门按键已按下，继电器输出 60 秒");step();
            assert(find_label(lv_screen_active(),"开门按键已按下，继电器输出 60 秒"));
            tap(84,810);assert(ui_current_page()==UI_FACTORY && ui_take_action()==UI_ACTION_NONE);
            save(dir,"factory-key");
            const char *moved[]={"RTC 走时测试","校准系统时间","校准 RTC","韦根输入","韦根电平","WG26","WG34","发送 12345"};
            for(unsigned k=0;k<sizeof(moved)/sizeof(*moved);k++)
                assert(!find_label(lv_screen_active(),moved[k]));
            tap_factory("RTC测试");
            assert(ui_current_page()==UI_RTC_TEST && ui_take_action()==UI_ACTION_NONE);
            save(dir,"factory-rtc");
            tap_factory("RTC 走时测试");assert(ui_take_action()==UI_ACTION_RTC);
            tap_factory("校准系统时间");assert(ui_take_action()==UI_ACTION_TIME_SYNC);
            ui_io_result(IO_RTC,"系统校时成功  2026-12-22 23:59:59");
            step();save(dir,"factory-time-sync");
            tap_factory("校准 RTC");assert(ui_take_action()==UI_ACTION_RTC_SET);
            tap(42,96);assert(ui_current_page()==UI_FACTORY);
            ui_io_result(IO_RTC,"stale");
            assert(!find_label(lv_screen_active(),"stale"));
            tap_factory("韦根测试");
            assert(ui_current_page()==UI_WIEGAND_TEST && ui_take_action()==UI_ACTION_NONE);
            ui_io_result(IO_WG_LEVEL,"D0=1   D1=1");step();save(dir,"factory-wiegand");
            tap_factory("发送 12345");assert(ui_take_action()==UI_ACTION_WG26);
            tap_factory("WG34");assert(ui_take_action()==UI_ACTION_NONE);
            tap_factory("发送 12345");assert(ui_take_action()==UI_ACTION_WG34);
            ui_io_result(IO_TX,"WG34 已发 12345");
            tap_factory("韦根输入");assert(ui_take_action()==UI_ACTION_WG_RX);
            ui_io_result(IO_RX,"WG34 4294967295");
            ui_io_result(IO_WG_LEVEL,"D0=0   D1=1");step();
            assert(find_label(lv_screen_active(),"WG34 已发 12345"));
            assert(find_label(lv_screen_active(),"WG34 4294967295"));
            assert(find_label(lv_screen_active(),"D0=0   D1=1"));
            save(dir,"factory-wg34");
            tap(42,96);assert(ui_current_page()==UI_FACTORY);
            ui_io_result(IO_RX,"stale");
            assert(!find_label(lv_screen_active(),"stale"));
            tap(45,90);assert(ui_current_page()==UI_ADVANCED);
            ui_io_result(IO_ETH,"stale");
            tap(240,230);assert(ui_current_page()==UI_FACTORY);
            tap_factory("韦根测试");assert(ui_current_page()==UI_WIEGAND_TEST);
            tap_factory("发送 12345");assert(ui_take_action()==UI_ACTION_WG26);
            tap(42,96);assert(ui_current_page()==UI_FACTORY);
            puts("PASS factory grid, RTC and Wiegand pages, WG formats, live levels, results and return");
            const char *ports[]={"RS485测试","RS232测试","串口1测试(J6)"};
            enum ui_page serial_pages[]={UI_RS485,UI_RS232,UI_UART1};
            for(int k=0;k<3;k++) {
                tap_factory(ports[k]);
                assert(ui_current_page()==serial_pages[k] && ui_take_action()==UI_ACTION_NONE);
                struct serial_report serial={.baud=9600,.state=SER_READY};
                ui_serial_update(&serial);
                tap_factory("切换波特率");assert(ui_take_action()==UI_ACTION_BAUD);
                tap_factory("发送测试");assert(ui_take_action()==UI_ACTION_SERIAL_SEND);
                serial=(struct serial_report){.baud=115200,.state=SER_MATCH,.tx=15,.rx=15,
                    .sent="KY50-485-0012",.text="KY50-485-0012..",.hex="35 2D 30 30 31 32 0D 0A"};
                ui_serial_update(&serial);step();
                if(!k)save(dir,"factory-serial");
                assert(find_label(lv_screen_active(),"回环校验通过"));
                tap_factory("清空记录");assert(ui_take_action()==UI_ACTION_SERIAL_CLEAR);
                serial.state=SER_BUSY;ui_serial_update(&serial);
                tap_factory("发送测试");assert(ui_take_action()==UI_ACTION_NONE);
                tap(42,96);assert(ui_current_page()==UI_FACTORY);
                ui_serial_update(&serial);
            }
            tap_factory("USB Host测试");assert(ui_current_page()==UI_USB_HOST);
            struct usb_report disk={.count=1,.vid=0x1234,.pid=0xabcd,.type=8,.mib=15500,.state=USB_DISK_OK};
            ui_usb_update(&disk);step();save(dir,"factory-usb");
            assert(find_label(lv_screen_active(),"1234  /  ABCD"));
            tap_factory("重新检测");assert(ui_take_action()==UI_ACTION_USB_RESCAN);
            ui_usb_update(&(struct usb_report){.state=USB_EMPTY});
            assert(!find_label(lv_screen_active(),"1234  /  ABCD"));
            tap(42,96);assert(ui_current_page()==UI_FACTORY);
            ui_usb_update(&disk);
            puts("PASS factory UART and USB Host pages, status, button actions and return");
            assert(!!find_label(lv_screen_active(),"人脸双摄对齐")==KY50_ENABLE_FACE);
            if(KY50_ENABLE_FACE) {
                ui_show(UI_FACE_IR_CALIBRATE,0);
                FaceIrCalibrationStatus calibration={.state=FACE_IR_COLLECTING,.count=37};
                snprintf(calibration.message,sizeof(calibration.message),"正在采集，请保持常用距离并缓慢小幅移动");
                ui_face_ir_calibration_status(&calibration);step();save(dir,"face-ir-calibration");
                tap(42,35);assert(ui_current_page()==UI_FACTORY);
            }
            lights_check(dir);rtsp_check(dir);
            tap_factory("屏幕测试");assert(ui_current_page()==UI_SCREEN_TEST);
            const unsigned colors[]={0xffff0000,0xff00ff00,0xff0000ff,0xffffffff,0xff000000,0xff808080};
            for(unsigned c=0;c<6;c++) {
                ui_update(1,1794312000,1);ui_render();
                for(int p=0;p<UI_WIDTH*UI_HEIGHT;p++) assert(ui_pixels()[p]==colors[c]);
                tap(240,400);
            }
            assert(ui_current_page()==UI_FACTORY);tap(50,100);assert(ui_current_page()==UI_ADVANCED);
            tap(50,100);
        } else if(i==6) {eth_check(dir);wlan_check(dir);sip_check(dir);tap(52,100);}
        else if(i==0 || i==3)tap(52,100);else tap(240,522);
        assert(ui_current_page()==UI_MENU);
    }
    tap(52,100);assert(ui_current_page()==UI_HOME);
    tap(90,790);assert(ui_current_page()==UI_INPUT);
    tap(90,380);tap(240,380);tap(390,380);assert(find_label(lv_screen_active(),"123"));
    tap(90,682);assert(find_label(lv_screen_active(),"12"));save(dir,"keyboard");
    tap(390,682);assert(find_label(lv_screen_active(),"请输入工号"));
    for(int i=0;i<34;i++){ui_pointer(240,380,1);ui_pointer(240,380,0);}
    assert(find_label(lv_screen_active(),"22222222222222222222222222222222"));step();save(dir,"keyboard-full");
    for(int i=0;i<100;i++) {ui_show(UI_MENU,0);ui_show(UI_FEATURE,i%8);ui_show(UI_HOME,0);}
    ui_update(0,1794312000,0);step();save(dir,"disconnected");
    clean_preview_check(dir);
    access_close();business_active=0;
    snprintf(item,sizeof item,"%s/users.sqlite3",initial);unlink(item);
    snprintf(item,sizeof item,"%s/app.conf",initial);unlink(item);
    snprintf(item,sizeof item,"%s/avatars",initial);rmdir(item);rmdir(initial);
    if(KY50_ENABLE_FACE&&KY50_ENABLE_PALM&&KY50_ENABLE_FINGERPRINT) {
        business_check(dir);
    } else {
        char dbdir[]="/tmp/ky50-features-XXXXXX";
        assert(mkdtemp(dbdir));
        assert(!access_open_modalities(dbdir,KY50_ENABLE_PALM?&test_backend:NULL,
            KY50_ENABLE_FACE?&ui_face_backend:NULL,KY50_ENABLE_FINGERPRINT?&ui_finger_backend:NULL));
        business_active=1;
        AccessCommand create={.type=ACCESS_CREATE,.employee_id="123"};
        assert(!access_submit(&create));step();
        ui_show(UI_USER_TYPES,0);step();
        assert(!!find_label(lv_screen_active(),"人脸")==KY50_ENABLE_FACE);
        assert(!!find_label(lv_screen_active(),"掌静脉")==KY50_ENABLE_PALM);
        assert(!!find_label(lv_screen_active(),"指纹")==KY50_ENABLE_FINGERPRINT);
        assert(find_label(lv_screen_active(),"卡"));
        ui_show(UI_ADVANCED,0);step();
        assert(!!find_label(lv_screen_active(),"参数设置")==KY50_BIOMETRICS);
        access_close();business_active=0;
        puts("PASS selected enrollment methods and parameter menu");
    }
    ui_destroy();puts("PASS: alpha, UTC+8 midnight, 8 menu routes, real pointer callbacks, digits/delete/clear, 100 page cycles");return 0;
}

#endif

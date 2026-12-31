#include "access.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
static time_t clock_value;
static time_t test_clock(void){return clock_value;}
static AccessSnapshot snap;
static uint64_t ms=10000;
static UserStore view;
static AppUser u,v;
static int scalar(const char *sql)
{
    sqlite3_stmt *q=NULL;
    assert(!sqlite3_prepare_v2(view.db,sql,-1,&q,NULL));
    assert(sqlite3_step(q)==SQLITE_ROW);
    int result=sqlite3_column_int(q,0);sqlite3_finalize(q);return result;
}
static void send_cmd(enum access_context ctx,AccessCommand c)
{
    access_context_set(ctx);
    assert(!access_submit(&c));ms+=6000;
    access_poll(ms);access_snapshot(&snap,0);
    for(int i=0;snap.busy&&i<500;i++){usleep(5000);access_poll(++ms);access_snapshot(&snap,0);}
    assert(snap.ready&&!snap.busy);
}
static void pin(enum access_context ctx,AppUser user,const char *value)
{
    AccessCommand c={.type=ACCESS_PIN,.record_id=user.record_id,.local_id=user.local_id};
    strcpy(c.employee_id,user.employee_id);strcpy(c.secret,value);
    if(ctx==CTX_SET_PIN){
        c.type=ACCESS_PREPARE_PIN;c.pin_ticket=1;
        send_cmd(ctx,c);
        if(strlen(value)<6)return;
        memset(c.secret,0,sizeof c.secret);c.type=ACCESS_SAVE_PIN;
        assert(!access_submit(&c));
        unsigned event=snap.event_sequence;
        for(int i=0;event==snap.event_sequence&&i<1500;i++){usleep(5000);access_poll(++ms);access_snapshot(&snap,0);}
        assert(snap.event==ACCESS_EVENT_UPDATED&&snap.event_sequence!=event);
    }else send_cmd(ctx,c);
}
static void card(enum access_context ctx,AppUser user,const char *token)
{
    AccessCommand c={.type=ACCESS_CARD,.record_id=user.record_id,.local_id=user.local_id};
    strcpy(c.secret,token);send_cmd(ctx,c);
}
int main(void)
{
    char root[]="/tmp/ky-people-XXXXXX",path[200];assert(mkdtemp(root));
    snprintf(path,sizeof path,"%s/users.sqlite3",root);
    assert(!store_open(&view,path));
    assert(!store_create(&view,"001","A",&u)&&!store_create(&view,"1","B",&v));
    assert(!store_record_match(&view,&u,1,100));
    assert(!sqlite3_exec(view.db,"DROP TABLE people_slots; DROP TABLE people_groups; DROP TABLE removals; DROP INDEX card_unique; PRAGMA user_version=4;",NULL,NULL,NULL));
    store_close(&view);
    access_set_clock(test_clock);
    assert(!access_open(root,NULL));assert(!store_open(&view,path));assert(scalar("PRAGMA user_version")==5);
    assert(!store_edit(&view,&u,FIELD_NAME,"新姓名",0,0,0));
    assert(store_edit(&view,&u,FIELD_EMPLOYEE,"1",0,0,0));
    assert(!store_edit(&view,&u,FIELD_EMPLOYEE,"0001",0,0,0));assert(!store_get(&view,0,&u));
    assert(!strcmp(u.employee_id,"0001")&&scalar("SELECT count(*) FROM attendance_events WHERE name='A' AND employee_id='001'")==1);
    AccessGroup g={.name="夜班"};g.day[6][0]=(AccessSlot){1320,360};g.day[0][0]=(AccessSlot){360,420};
    assert(store_schedule_valid(&g));g.day[0][0].start--;assert(!store_schedule_valid(&g));g.day[0][0].start++;
    assert(!store_group(&view,1,&g,0));assert(store_group(&view,1,&g,0));
    g.id=scalar("SELECT id FROM people_groups");
    assert(!store_edit(&view,&u,FIELD_PROFILE,NULL,g.id,0,0));
    assert(store_group(&view,1,&g,1)==-2);
    strcpy(g.name,"晚班");assert(!store_group(&view,1,&g,0));
    assert(!store_get(&view,0,&u)&&u.profile==g.id);
    assert(!store_directory(&view,&snap.directory));
    assert(store_denial(&u,&snap.directory,0));
    int64_t monday=1704038400; /* 2024-01-01, Beijing */
    assert(!store_denial(&u,&snap.directory,monday));
    assert(!store_denial(&u,&snap.directory,monday-7200));
    assert(store_denial(&u,&snap.directory,monday-7201));
    assert(store_denial(&u,&snap.directory,monday+7*3600));
    u.valid_from=monday+60;u.valid_until=monday+120;
    assert(store_denial(&u,&snap.directory,monday)&&!store_denial(&u,&snap.directory,monday+60));
    assert(store_denial(&u,&snap.directory,monday+120));
    u.is_admin=1;assert(!store_denial(&u,&snap.directory,0));
    assert(!store_denial(&v,&snap.directory,0));
    assert(store_edit(&view,&v,FIELD_ADMIN,NULL,1,0,0));
    AccessGroup dept={.name="开发"};assert(!store_group(&view,0,&dept,0));
    dept.id=scalar("SELECT id FROM people_groups WHERE profile=0");
    assert(!store_edit(&view,&v,FIELD_DEPARTMENT,NULL,dept.id,0,0));
    assert(store_group(&view,0,&dept,1)==-2);
    pin(CTX_SET_PIN,v,"00123");assert(snap.event==ACCESS_EVENT_ERROR);
    const char *password="00012345678901234567890123456789";
    pin(CTX_SET_PIN,v,password);pin(CTX_SET_PIN,u,password);
    assert(scalar("SELECT count(DISTINCT credential_ref) FROM credentials WHERE kind='password' AND credential_ref LIKE '$argon2id$%'")==2);
    assert(scalar("SELECT count(*) FROM credentials WHERE credential_ref LIKE '%0001234567890%'")==0);
    pin(CTX_PIN,u,password);assert(snap.success_sequence==0&&strstr(snap.message,"校时"));
    clock_value=monday;
    pin(CTX_PIN,u,password);assert(snap.success_sequence==1&&!strcmp(snap.success_name,"新姓名"));
    for(int j=0;j<5;j++)pin(CTX_PIN,v,"123456");
    pin(CTX_PIN,v,password);assert(snap.success_sequence==1&&strstr(snap.message,"锁定"));
    ms+=60000;pin(CTX_PIN,v,password);assert(snap.success_sequence==2);
    card(CTX_BIND,v,"C:00000102");card(CTX_BIND,u,"C:00000102");assert(snap.event==ACCESS_EVENT_ERROR);
    card(CTX_DOOR,v,"C:00000102");assert(snap.success_sequence==3);
    card(CTX_BIND,v,"D:0000010203");card(CTX_DOOR,v,"C:00000102");assert(snap.success_sequence==3);
    card(CTX_DOOR,v,"D:0000010203");assert(snap.success_sequence==4);
    assert(!access_take_admin(ms)); /* A later promotion cannot retroactively grant access. */
    send_cmd(CTX_OFF,(AccessCommand){.type=ACCESS_EDIT,.local_id=1,.record_id=v.record_id,.field=FIELD_ADMIN,.value=1});
    assert(snap.event==ACCESS_EVENT_UPDATED&&!access_take_admin(ms));
    int events=scalar("SELECT count(*) FROM attendance_events");
    card(CTX_DOOR,v,"D:0000010203");
    assert(snap.success_sequence==5&&access_take_admin(ms+29999)&&!access_take_admin(ms+29999));
    pin(CTX_PIN,v,password);assert(snap.event==ACCESS_EVENT_OPEN);
    access_context_set(CTX_DOOR);
    assert(!access_take_admin(ms+30000));
    pin(CTX_PIN,u,password);assert(snap.event==ACCESS_EVENT_OPEN);
    assert(!access_take_admin(ms));
    assert(snap.success_sequence==7&&events+3==scalar("SELECT count(*) FROM attendance_events"));
    events+=3;
    AccessCommand cancelled={.type=ACCESS_PIN};
    strcpy(cancelled.employee_id,v.employee_id);strcpy(cancelled.secret,password);
    access_context_set(CTX_PIN);assert(!access_submit(&cancelled));
    access_poll(++ms);access_snapshot(&snap,0);assert(snap.busy);
    access_context_set(CTX_DOOR);
    for(int i=0;snap.busy&&i<1000;i++){usleep(5000);access_poll(++ms);access_snapshot(&snap,0);}
    assert(!snap.busy&&snap.success_sequence==7&&events==scalar("SELECT count(*) FROM attendance_events"));
    pin(CTX_PIN,v,password);access_context_set(CTX_DOOR);
    assert(snap.success_sequence==8&&access_take_admin(ms+29999));
    card(CTX_DOOR,v,"D:0000010203");assert(snap.success_sequence==9);
    pin(CTX_PIN,u,password);assert(snap.success_sequence==10&&!access_take_admin(ms));
    card(CTX_DOOR,v,"D:0000010203");assert(snap.success_sequence==11);
    assert(!access_take_admin(ms+30000));
    events=scalar("SELECT count(*) FROM attendance_events");
    puts("PASS administrator grant 29999/30000 ms, single use, ordinary users, card and PIN");
    assert(!store_get(&view,1,&v)&&!store_unbind(&view,&v,CREDENTIAL_CARD,0));
    assert(!store_get(&view,1,&v)&&store_unbind(&view,&v,CREDENTIAL_PASSWORD,0));
    access_close();assert(!access_open(root,NULL));
    pin(CTX_PIN,v,password);assert(snap.event==ACCESS_EVENT_OPEN&&snap.success_sequence==1);
    events++;
    AccessCommand del={.type=ACCESS_DELETE,.ids={1},.count=1};
    send_cmd(CTX_OFF,del);assert(snap.event==ACCESS_EVENT_ERROR);
    del.confirmed=1;send_cmd(CTX_OFF,del);assert(snap.event==ACCESS_EVENT_DELETED);
    assert(events==scalar("SELECT count(*) FROM attendance_events"));
    assert(!store_group(&view,0,&dept,1));
    access_close();store_close(&view);unlink(path);
    snprintf(path,sizeof path,"%s/app.conf",root);unlink(path);
    snprintf(path,sizeof path,"%s/avatars",root);rmdir(path);assert(!rmdir(root));
    puts("PASS v4 migration, editable identity, groups, overnight week, invalid RTC, validity boundaries, cards, PIN, throttling, admin gate and history");
}

/* Synthetic users and SDKs. No camera, credentials or production paths. */
#include "access.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static int slots[3],fail_finger;
#define MOCK(name,index) \
static int name##_ids(uint16_t *a,int n){assert(n>0);a[0]=7;return slots[index];} \
static int name##_exists(uint16_t id){return id==7&&slots[index];} \
static int name##_remove(uint16_t id){assert(id==7);if(index==2&&fail_finger)return -1;slots[index]=0;return 0;}
MOCK(palm,0)
MOCK(face,1)
MOCK(finger,2)
static int gate(int active){(void)active;return 0;}
static int clear_session(void){return 0;}
static const PalmBackend p={.ids=palm_ids,.exists=palm_exists,.remove=palm_remove};
static const FaceBackend f={.ids=face_ids,.exists=face_exists,.remove=face_remove};
static const FingerBackend fp={.ids=finger_ids,.exists=finger_exists,.remove=finger_remove,.set_enrolling=gate,.clear=clear_session};
static UserStore view;
static AccessSnapshot s;
static uint64_t ms;
static int scalar(const char *sql)
{
    sqlite3_stmt *q=NULL;assert(!sqlite3_prepare_v2(view.db,sql,-1,&q,NULL));
    assert(sqlite3_step(q)==SQLITE_ROW);int n=sqlite3_column_int(q,0);sqlite3_finalize(q);return n;
}
static void send_command(AccessCommand cmd)
{
    assert(!access_submit(&cmd));access_poll(ms+=30);access_snapshot(&s,0);
}
static AccessCommand review(enum data_action action)
{
    access_context_set(CTX_MAINTENANCE);
    send_command((AccessCommand){.type=ACCESS_DATA_QUERY,.action=action});
    assert(s.ready&&s.review.state==DATA_REVIEW&&s.review.action==action);
    return (AccessCommand){.type=ACCESS_DATA_APPLY,.action=action,.confirmed=1,.review_sequence=s.review.sequence};
}
static void seed(const char *dir)
{
    AppUser user;
    assert(!store_create(&view,"0801","测试",&user));
    for(unsigned k=1;k<=4;k*=2){
        assert(!store_prepare_enroll_kind(&view,user.local_id,k,7));
        assert(!store_finish_enroll_kind(&view,user.local_id,0,k));
    }
    assert(!store_secret(&view,&user,CREDENTIAL_CARD,"C:12349901"));
    assert(!store_secret(&view,&user,CREDENTIAL_PASSWORD,"synthetic"));
    assert(!store_get(&view,user.local_id,&user)&&user.registered==31);
    assert(!store_edit(&view,&user,FIELD_ADMIN,NULL,1,0,0));
    assert(!store_record_match(&view,&user,1,100));
    assert(!store_record_unknown(&view,120));
    slots[0]=slots[1]=slots[2]=1;
    char path[240];snprintf(path,sizeof path,"%s/avatars/demo",dir);
    assert(!symlink("../app.conf",path));
}
int main(void)
{
    char root[]="/tmp/ky-data-test-XXXXXX",path[256];assert(mkdtemp(root));
    snprintf(path,sizeof path,"%s/users.sqlite3",root);
    assert(!access_open_modalities(root,&p,&f,&fp));access_close();
    assert(!store_open(&view,path));
    AccessGroup g={.name="演示"};g.day[0][0]=(AccessSlot){420,480};
    assert(!store_group(&view,1,&g,0)&&!store_group(&view,0,&g,0));
    assert(!store_ir_target_save(&view,105));
    seed(root);
    assert(!access_open_modalities(root,&p,&f,&fp));
    AccessCommand cmd=review(DATA_USERS);
    assert(s.review.counts.users==1&&s.review.counts.admins==1&&s.review.counts.credentials==5);
    assert(s.review.templates==3&&s.review.avatars==1);
    cmd.confirmed=0;send_command(cmd);assert(s.review.state==DATA_FAILED);
    cmd=review(DATA_USERS);cmd.action=DATA_ALL;send_command(cmd);assert(s.review.state==DATA_FAILED);
    cmd=review(DATA_ALL);access_context_set(CTX_OFF);access_context_set(CTX_MAINTENANCE);
    send_command(cmd);assert(s.review.state==DATA_FAILED&&s.count==1);
    cmd=review(DATA_ALL);assert(!store_record_unknown(&view,121));
    send_command(cmd);assert(s.review.state==DATA_FAILED&&slots[0]&&slots[1]&&slots[2]);
    int audit=scalar("SELECT count(*) FROM audit_events");assert(audit>0);
    send_command(review(DATA_ADMINS));
    assert(s.review.state==DATA_DONE&&s.count==1&&!s.users[0].is_admin&&s.users[0].registered==31);
    assert(scalar("SELECT count(*) FROM audit_events")==audit);
    cmd=review(DATA_RECORDS);
    assert(!sqlite3_exec(view.db,"CREATE TRIGGER test_fail BEFORE DELETE ON audit_events BEGIN SELECT RAISE(ABORT,'test');END",NULL,NULL,NULL));
    send_command(cmd);assert(s.review.state==DATA_FAILED&&scalar("SELECT count(*) FROM attendance_events")==3);
    assert(!sqlite3_exec(view.db,"DROP TRIGGER test_fail",NULL,NULL,NULL));
    send_command(review(DATA_RECORDS));
    assert(s.review.state==DATA_DONE&&s.count==1&&s.users[0].registered==31);
    assert(!scalar("SELECT count(*) FROM attendance_events")&&!scalar("SELECT count(*) FROM audit_events"));
    assert(!store_record_match(&view,&s.users[0],1,123));
    assert(!store_edit(&view,&s.users[0],FIELD_NAME,"快照",0,0,0));
    send_command(review(DATA_USERS));
    assert(s.review.state==DATA_DONE&&!s.count&&!slots[0]&&!slots[1]&&!slots[2]);
    assert(!scalar("SELECT count(*) FROM credentials"));
    assert(scalar("SELECT count(*) FROM attendance_events WHERE employee_id='0801' AND user_id IS NULL")==1);
    assert(scalar("SELECT count(*) FROM audit_events WHERE user_id IS NULL")==1);
    assert(s.directory.departments==1&&s.directory.profiles==1);
    access_close();seed(root);
    assert(!access_open_modalities(root,&p,&f,NULL));
    access_context_set(CTX_MAINTENANCE);
    send_command((AccessCommand){.type=ACCESS_DATA_QUERY,.action=DATA_ALL});
    assert(s.review.state==DATA_FAILED&&slots[0]&&slots[1]&&slots[2]);
    access_close();assert(!access_open_modalities(root,&p,&f,&fp));
    fail_finger=1;send_command(review(DATA_ALL));
    assert(!s.ready&&s.review.state==DATA_FAILED&&!slots[0]&&!slots[1]&&slots[2]);
    assert(scalar("SELECT count(*) FROM users WHERE state='deleting'")==1);
    assert(scalar("SELECT count(*) FROM device_meta WHERE key='ui.purge.v1'")==1);
    access_close();fail_finger=0;
    assert(!access_open_modalities(root,&p,&f,&fp));access_snapshot(&s,0);
    assert(s.ready&&!s.count&&!slots[2]&&!s.directory.departments&&!s.directory.profiles);
    assert(!scalar("SELECT count(*) FROM attendance_events")&&!scalar("SELECT count(*) FROM audit_events"));
    assert(!scalar("SELECT count(*) FROM credentials")&&!scalar("SELECT count(*) FROM people_slots"));
    assert(!scalar("SELECT count(*) FROM device_meta WHERE key='ui.purge.v1'"));
    int target=0;assert(!store_ir_target_load(&view,&target)&&target==105);
    assert(!scalar("SELECT count(*) FROM pragma_foreign_key_check"));
    access_close();store_close(&view);
    unlink(path);snprintf(path,sizeof path,"%s/app.conf",root);assert(!unlink(path));
    snprintf(path,sizeof path,"%s/avatars",root);assert(!rmdir(path));assert(!rmdir(root));
    puts("PASS data maintenance: confirmation, stale review, SQL rollback, five credentials, three SDKs, retention and interrupted purge recovery");
    return 0;
}

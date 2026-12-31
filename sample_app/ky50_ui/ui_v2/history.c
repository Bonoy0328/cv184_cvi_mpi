/* Read-only paginated history. The reader owns its SQLite connection, never
 * receives LVGL pointers, and keeps at most one pending query and one result. */
#include "screens.h"
#include "ui_theme.h"
#include "access.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <limits.h>

enum { PAGE_SIZE=5, FILTER=100, PREV, NEXT, CLEAR, APPLY, CANCEL, ERASE=10, RESET=11 };
typedef struct {
    char field[3][APP_EMPLOYEE_BYTES]; /* employee, YYYYMMDD, YYYYMMDD */
    int64_t start,end;
    int page;
} Filter;
typedef struct {
    Filter filter;
    char path[PATH_MAX];
    unsigned sequence;
} Request;
typedef struct {
    char name[APP_NAME_BYTES],id[APP_EMPLOYEE_BYTES],stamp[32],method[24],reason[64];
    int ok;
} Entry;
typedef struct {
    unsigned sequence;
    int total,passed,count,error;
    Entry rows[PAGE_SIZE];
} Result;
static struct {
    pthread_mutex_t lock;
    pthread_cond_t ready;
    pthread_t thread;
    int started,stop,pending;
    Request query;
    Result reply;
} worker={.lock=PTHREAD_MUTEX_INITIALIZER,.ready=PTHREAD_COND_INITIALIZER};
static struct {
    lv_obj_t *root,*body,*editor,*values[3],*error;
    Filter filter,draft;
    int active,total;
    unsigned sequence;
} h;

#define WHERE_FILTER " FROM attendance_events WHERE (?1='' OR employee_id=?1)" \
    " AND (?2=0 OR (time_valid=1 AND created_utc>=?2 AND created_utc<?3))"
static const char *column(sqlite3_stmt *q,int n)
{
    const unsigned char *s=sqlite3_column_text(q,n);
    return s?(const char *)s:"";
}
static void read_page(const Request *request,Result *result)
{
    const Filter *f=&request->filter;
    sqlite3 *db=NULL;
    sqlite3_stmt *q=NULL;
    static const char *sql[]={
        "SELECT count(*),sum(result='matched')" WHERE_FILTER,
        "SELECT name,employee_id,created_utc,time_valid,method,result" WHERE_FILTER
        " ORDER BY id DESC LIMIT ?4 OFFSET ?5"};
    result->error=1;
    if(sqlite3_open_v2(request->path,&db,SQLITE_OPEN_READONLY|SQLITE_OPEN_FULLMUTEX,NULL)!=SQLITE_OK)goto done;
    sqlite3_busy_timeout(db,500);
    if(sqlite3_exec(db,"BEGIN",NULL,NULL,NULL)!=SQLITE_OK)goto done;
    for(int i=0;i<2;i++){
        if(sqlite3_prepare_v2(db,sql[i],-1,&q,NULL)!=SQLITE_OK)goto done;
        if(sqlite3_bind_text(q,1,f->field[0],-1,SQLITE_STATIC)||
           sqlite3_bind_int64(q,2,f->start)||sqlite3_bind_int64(q,3,f->end))goto done;
        if(!i){
            if(sqlite3_step(q)!=SQLITE_ROW)goto done;
            result->total=sqlite3_column_int(q,0);
            result->passed=sqlite3_column_int(q,1);
        }else{
            if(sqlite3_bind_int(q,4,PAGE_SIZE)||sqlite3_bind_int(q,5,f->page*PAGE_SIZE))goto done;
            int rc;
            while((rc=sqlite3_step(q))==SQLITE_ROW && result->count<PAGE_SIZE){
                Entry *r=&result->rows[result->count++];
                snprintf(r->name,sizeof r->name,"%s",column(q,0));
                snprintf(r->id,sizeof r->id,"%s",column(q,1));
                time_t local=sqlite3_column_int64(q,2)+8*3600;
                struct tm t;
                if(sqlite3_column_int(q,3) && gmtime_r(&local,&t))strftime(r->stamp,sizeof r->stamp,"%Y-%m-%d %H:%M:%S",&t);
                else strcpy(r->stamp,"时间未校准");
                const char *m=column(q,4);
                strcpy(r->method,!strcmp(m,"face")?"人脸":!strcmp(m,"palm")?"掌静脉":!strcmp(m,"fingerprint")?"指纹":!strcmp(m,"card")?"门禁卡":!strcmp(m,"password")?"密码":"其他");
                r->ok=!strcmp(column(q,5),"matched");
                const char *reason=column(q,5);
                snprintf(r->reason,sizeof r->reason,"%s",r->ok?"通过":!strcmp(reason,"unmatched")?"未通过":reason);
            }
            if(rc!=SQLITE_DONE)goto done;
        }
        sqlite3_finalize(q);q=NULL;
    }
    result->error=0;
done:
    sqlite3_finalize(q);
    sqlite3_close(db);
}
static void *reader(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&worker.lock);
    for(;;){
        while(!worker.pending && !worker.stop)pthread_cond_wait(&worker.ready,&worker.lock);
        if(worker.stop)break;
        Request r=worker.query;
        worker.pending=0;
        pthread_mutex_unlock(&worker.lock);
        Result result={.sequence=r.sequence};
        read_page(&r,&result);
        pthread_mutex_lock(&worker.lock);
        if(!worker.pending)worker.reply=result;
    }
    pthread_mutex_unlock(&worker.lock);
    return NULL;
}
void history_shutdown(void)
{
    if(!worker.started)return;
    pthread_mutex_lock(&worker.lock);
    worker.stop=1;pthread_cond_signal(&worker.ready);
    pthread_mutex_unlock(&worker.lock);
    pthread_join(worker.thread,NULL);
    worker.started=worker.stop=worker.pending=0;
}

static void query(void)
{
    lv_obj_clean(h.body);
    h.sequence=0;
    const char *dir=access_data_directory();
    if(!ui_access_state()->ready || !dir || !*dir || strlen(dir)+15>=PATH_MAX ||
       (!worker.started && pthread_create(&worker.thread,NULL,reader,NULL))){
        theme_text(h.body,"通行记录暂不可用",24,245,432,&ky_23,ERROR_FG);
        return;
    }
    worker.started=1;
    theme_text(h.body,"正在查询",24,245,432,&ky_23,MUTED);
    pthread_mutex_lock(&worker.lock);
    worker.query.filter=h.filter;
    snprintf(worker.query.path,sizeof worker.query.path,"%s/users.sqlite3",dir);
    h.sequence=++worker.query.sequence;
    worker.pending=1;
    pthread_cond_signal(&worker.ready);
    pthread_mutex_unlock(&worker.lock);
}
static void click(lv_event_t *e);
static lv_obj_t *key(lv_obj_t *p,int x,int y,int w,int height,const char *s,int id)
{
    lv_obj_t *b=theme_button(p,x,y,w,height,click,id);
    if(id==APPLY || id==FILTER)theme_primary(b);
    lv_obj_t *t=theme_text(b,s,0,0,w-4,&ky_23,TEXT);
    lv_obj_center(t);
    return b;
}
static void left(lv_obj_t *p,int x,int y,int w,const char *s,const lv_font_t *font,uint32_t color)
{
    lv_obj_t *t=theme_text(p,s,x,y,w,font,color);
    lv_obj_set_height(t,font->line_height);
    lv_label_set_long_mode(t,LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(t,LV_TEXT_ALIGN_LEFT,0);
}
void history_tick(void)
{
    if(!h.sequence)return;
    pthread_mutex_lock(&worker.lock);
    if(worker.reply.sequence!=h.sequence){pthread_mutex_unlock(&worker.lock);return;}
    Result r=worker.reply;
    pthread_mutex_unlock(&worker.lock);
    h.sequence=0;
    lv_obj_clean(h.body);
    h.total=r.total;
    char buf[128];
    lv_obj_t *stats=theme_box(h.body,22,18,436,106,CARD,255,20);
    const char *labels[]={"验证次数","通过","未通过"};
    int counts[]={r.total,r.passed,r.total-r.passed};
    for(int i=0;i<3;i++){
        snprintf(buf,sizeof buf,"%d",counts[i]);
        theme_text(stats,r.error?"--":buf,145*i,11,145,&ky_31,i==0?ACCENT:i==1?ONLINE:ERROR_FG);
        theme_text(stats,labels[i],145*i,62,145,&ky_18,MUTED);
    }
    if(h.filter.start)snprintf(buf,sizeof buf,"%s 至 %s",h.filter.field[1],h.filter.field[2]);
    else strcpy(buf,"全部日期（含未校时记录）");
    left(h.body,24,145,284,buf,&ky_18,MUTED);
    snprintf(buf,sizeof buf,"工号  %s",*h.filter.field[0]?h.filter.field[0]:"全部");
    left(h.body,24,177,284,buf,&ky_18,ACCENT);
    key(h.body,317,141,139,60,"筛选",FILTER);
    if(!r.count)theme_text(h.body,r.error?"读取失败，请重试":"暂无通行记录",20,365,440,&ky_23,MUTED);
    for(int i=0;i<r.count;i++){
        const Entry *v=&r.rows[i];
        lv_obj_t *row=theme_box(h.body,22,218+i*89,436,84,CARD,255,14);
        left(row,15,23-ky_23.line_height/2,177,*v->name?v->name:v->ok?"未设置姓名":"未登记人员",&ky_23,TEXT);
        left(row,200,23-ky_18.line_height/2,112,v->id,&ky_18,MUTED);
        left(row,15,60-ky_18.line_height/2,213,v->stamp,&ky_18,MUTED);
        left(row,234,60-ky_18.line_height/2,78,v->method,&ky_18,MUTED);
        lv_obj_t *status=theme_text(row,v->reason,320,0,104,&ky_18,v->ok?ONLINE:ERROR_FG);
        lv_obj_set_style_max_height(status,2*ky_18.line_height,0);
        lv_label_set_long_mode(status,LV_LABEL_LONG_MODE_DOTS);
        lv_obj_align(status,LV_ALIGN_RIGHT_MID,-12,0);
    }
    int page=h.filter.page;
    lv_obj_set_state(key(h.body,22,676,137,60,"上一页",PREV),LV_STATE_DISABLED,!page);
    lv_obj_set_state(key(h.body,321,676,137,60,"下一页",NEXT),LV_STATE_DISABLED,(page+1)*PAGE_SIZE>=r.total);
    snprintf(buf,sizeof buf,"%d / %d",page+1,r.total?(r.total+PAGE_SIZE-1)/PAGE_SIZE:1);
    theme_text(h.body,buf,160,690,160,&ky_23,TEXT);
}
/* Calendar values are Beijing local days. Reject mktime-style normalization. */
static int64_t midnight(const char *s)
{
    if(strlen(s)!=8)return -1;
    int n=atoi(s);
    if(n<20240101||n>20991231)return -1;
    struct tm t={.tm_year=n/10000-1900,.tm_mon=(n/100)%100-1,.tm_mday=n%100};
    time_t v=timegm(&t);
    if(v<0 || t.tm_mon+1!=(n/100)%100 || t.tm_mday!=n%100)return -1;
    return (int64_t)v-28800;
}
static void redraw(void)
{
    for(int i=0;i<3;i++){
        lv_label_set_text(h.values[i],*h.draft.field[i]?h.draft.field[i]:i?"年月日（8 位）":"全部人员");
        lv_obj_set_style_border_color(lv_obj_get_parent(h.values[i]),lv_color_hex(i==h.active?PRIMARY:LINE),0);
    }
}
static void editor(void)
{
    h.draft=h.filter;h.active=0;
    h.editor=theme_box(h.root,0,90,480,764,BG,255,0);
    lv_obj_set_clickable(h.editor,true);
    const char *labels[]={"工号","开始日期","结束日期"};
    for(int i=0;i<3;i++){
        left(h.editor,23,33+i*78,111,labels[i],&ky_23,TEXT);
        lv_obj_t *b=theme_button(h.editor,136,16+78*i,320,66,click,20+i);
        h.values[i]=theme_text(b,"",8,17,304,&ky_23,TEXT);
        lv_obj_set_height(h.values[i],ky_23.line_height);
        lv_label_set_long_mode(h.values[i],LV_LABEL_LONG_MODE_DOTS);
    }
    h.error=theme_text(h.editor,"日期留空可查询全部记录",15,259,450,&ky_18,MUTED);
    const char *keys[]={"1","2","3","4","5","6","7","8","9","清空","0","删除"};
    for(int i=0;i<12;i++)key(h.editor,23+147*(i%3),302+87*(i/3),139,76,keys[i],i<9?i+1:i==9?RESET:i==10?0:ERASE);
    key(h.editor,23,663,136,70,"取消",CANCEL);
    key(h.editor,170,663,136,70,"重置",CLEAR);
    key(h.editor,317,663,139,70,"查询",APPLY);
    redraw();
}
static void click(lv_event_t *e)
{
    int id=(int)(intptr_t)lv_event_get_user_data(e);
    if(id==FILTER){editor();return;}
    if(id==PREV||id==NEXT){h.filter.page+=id==NEXT?1:-1;query();return;}
    if(id==APPLY){
        if(*h.draft.field[1]||*h.draft.field[2]){
            int64_t a=midnight(h.draft.field[1]),b=midnight(h.draft.field[2]);
            if(a<0||b<a){lv_label_set_text(h.error,"请核对起止日期，格式为 YYYYMMDD");return;}
            h.draft.start=a;h.draft.end=b+86400;
        }else h.draft.start=h.draft.end=0;
        h.draft.page=0;h.filter=h.draft;
        query();
    }
    if(id==APPLY || id==CANCEL){lv_obj_delete(h.editor);h.editor=NULL;return;}
    char *field=h.draft.field[h.active];
    size_t n=strlen(field);
    if(id==CLEAR)memset(&h.draft,0,sizeof h.draft);
    else if(id>=20)h.active=id-20;
    else if(id==RESET)field[0]=0;
    else if(id==ERASE){if(n)field[n-1]=0;}
    else if(n<(h.active?8:APP_EMPLOYEE_BYTES-1)){field[n]='0'+id;field[n+1]=0;}
    redraw();
}
void history_open(lv_obj_t *root,time_t now)
{
    memset(&h,0,sizeof h);
    h.root=root;
    h.body=theme_box(root,0,90,480,764,BG,255,0);
    time_t local=now+28800;
    struct tm t;
    if(now>=1704067200 && gmtime_r(&local,&t)){
        strftime(h.filter.field[1],APP_EMPLOYEE_BYTES,"%Y%m%d",&t);
        strcpy(h.filter.field[2],h.filter.field[1]);
        h.filter.start=midnight(h.filter.field[1]);h.filter.end=h.filter.start+86400;
    }
    query();
}

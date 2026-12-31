/* Included by access_store.c. All operations run on the single SQLite owner. */
int store_record_denied(UserStore *s,const AppUser *u,float score,uint64_t ms,unsigned k,const char *why)
{
    return record(s,u,score,ms,k,why);
}
static void bind_text(sqlite3_stmt *q,int i,const char *v){sqlite3_bind_text(q,i,v,-1,SQLITE_TRANSIENT);}

int store_schedule_valid(const AccessGroup *g)
{
    /* Test the weekly ring, including a Sunday night carrying into Monday. */
    uint8_t occupied[7*1440]={0};
    for(int d=0;d<7;d++)for(int i=0;i<3;i++){
        AccessSlot s=g->day[d][i];
        if(!s.start&&!s.end)continue;
        if(s.start<0||s.start>=1440||s.end<0||s.end>1440||s.start==s.end)return 0;
        for(int t=s.start;t<s.end+(s.end<s.start?1440:0);t++)
            if(occupied[(1440*d+t)%10080]++)return 0;
    }
    return 1;
}
const char *store_denial(const AppUser *u,const AccessDirectory *dir,int64_t utc)
{
    if(!u->enabled||u->deleting)return "人员已停用";
    if(u->is_admin||(!u->profile&&!u->valid_from&&!u->valid_until))return NULL;
    if(utc<=0)return "时间无效，请先校时";
    if(u->valid_from&&utc<u->valid_from)return "有效期未开始";
    if(u->valid_until&&utc>=u->valid_until)return "有效期已过";
    if(!u->profile)return NULL;
    int day=((utc+28800)/86400+3)%7,minute=((utc+28800)/60)%1440;
    for(int j=0;j<dir->profiles;j++){
        const AccessGroup *g=&dir->profile[j];
        if(g->id!=u->profile)continue;
        for(int i=0;i<3;i++){
            AccessSlot a=g->day[day][i],b=g->day[(day+6)%7][i];
            if((minute>=a.start&&(a.end<a.start||minute<a.end))||(b.end<b.start&&minute<b.end))return NULL;
        }
        return "非通行时段";
    }
    return "门禁时段无效";
}
int store_directory(UserStore *s,AccessDirectory *a)
{
    sqlite3_stmt *q;
    a->departments=a->profiles=0;
    if(prepare(s,&q,"SELECT id,profile,name,(SELECT count(*) FROM users WHERE "
        "CASE g.profile WHEN 1 THEN access_profile ELSE department END=g.name) FROM people_groups g ORDER BY id"))return -1;
    int rc;
    while((rc=sqlite3_step(q))==SQLITE_ROW){
        int p=sqlite3_column_int(q,1),*n=p?&a->profiles:&a->departments;
        if(*n>=ACCESS_GROUPS)break;
        AccessGroup *g=&(p?a->profile:a->department)[(*n)++];
        memset(g,0,sizeof *g);g->id=sqlite3_column_int(q,0);g->members=sqlite3_column_int(q,3);
        app_utf8_copy(g->name,sizeof g->name,(const char*)sqlite3_column_text(q,2));
    }
    sqlite3_finalize(q);
    if(rc!=SQLITE_DONE||prepare(s,&q,"SELECT group_id,day,slot,start,end FROM people_slots"))return -1;
    while((rc=sqlite3_step(q))==SQLITE_ROW){
        int j,d=sqlite3_column_int(q,1),i=sqlite3_column_int(q,2);
        for(j=0;j<a->profiles;j++)if(a->profile[j].id==sqlite3_column_int(q,0))break;
        if(j>=a->profiles||d<0||d>=7||i<0||i>=3)break;
        a->profile[j].day[d][i]=(AccessSlot){sqlite3_column_int(q,3),sqlite3_column_int(q,4)};
    }
    sqlite3_finalize(q);
    for(int j=0;j<a->profiles;j++)if(!store_schedule_valid(&a->profile[j]))return -1;
    return rc==SQLITE_DONE?0:-1;
}
static int group_name(UserStore *s,int p,int id,char *name)
{
    sqlite3_stmt *q;
    if(!id){name[0]=0;return 0;}
    if(prepare(s,&q,"SELECT name FROM people_groups WHERE profile=? AND id=?"))return -1;
    sqlite3_bind_int(q,1,p);sqlite3_bind_int(q,2,id);
    int ok=sqlite3_step(q)==SQLITE_ROW;
    if(ok)app_utf8_copy(name,APP_NAME_BYTES,(const char*)sqlite3_column_text(q,0));
    sqlite3_finalize(q);
    return ok?0:-1;
}
int store_group(UserStore *s,int p,const AccessGroup *g,int deleting)
{
    int id=g->id;
    if((deleting&&!id)||(!deleting&&(!store_name_valid(g->name)||!g->name[strspn(g->name," ")]||
       !strcmp(g->name,p?"全天通行":"未分配")||(p&&!store_schedule_valid(g)))))return -1;
    if(exec(s,"BEGIN IMMEDIATE"))return -1;
    char old[APP_NAME_BYTES];sqlite3_stmt *q;
    if(group_name(s,p,id,old))goto fail;
    if(id){
        if(prepare(s,&q,p?"UPDATE users SET access_profile=? WHERE access_profile=?":
                           "UPDATE users SET department=? WHERE department=?"))goto fail;
        bind_text(q,1,g->name);bind_text(q,2,old);
        if(done(s,q))goto fail;
        if(deleting&&sqlite3_changes(s->db)){finish(s,-1);return -2;}
        if(prepare(s,&q,"DELETE FROM people_slots WHERE group_id=?"))goto fail;
        sqlite3_bind_int(q,1,id);
        if(done(s,q))goto fail;
    }
    if(prepare(s,&q,deleting?"DELETE FROM people_groups WHERE id=?2":
        id?"UPDATE people_groups SET name=?1 WHERE id=?2":"INSERT INTO people_groups(name,profile) SELECT ?1,?2 WHERE "
        "(SELECT count(*) FROM people_groups WHERE profile=?2)<" "100"))goto fail;
    bind_text(q,1,g->name);sqlite3_bind_int(q,2,id?id:p);
    if(done(s,q)||sqlite3_changes(s->db)!=1)goto fail;
    if(!id)id=(int)sqlite3_last_insert_rowid(s->db);
    if(p&&!deleting)for(int d=0;d<7;d++)for(int i=0;i<3;i++){
        AccessSlot t=g->day[d][i];if(!t.start&&!t.end)continue;
        if(prepare(s,&q,"INSERT INTO people_slots VALUES(?,?,?,?,?)"))goto fail;
        sqlite3_bind_int(q,1,id);sqlite3_bind_int(q,2,d);sqlite3_bind_int(q,3,i);
        sqlite3_bind_int(q,4,t.start);sqlite3_bind_int(q,5,t.end);
        if(done(s,q))goto fail;
    }
    return finish(s,0);
fail:
    return finish(s,-1);
}
int store_edit(UserStore *s,const AppUser *u,enum user_field field,const char *text,int value,int64_t from,int64_t until)
{
    static const char *const column[]={"name=?1","employee_id=?1","is_admin=?1",
        "valid_from_utc=?1,valid_until_utc=?2","access_profile=?1","department=?1"};
    char name[APP_NAME_BYTES],sql[256];
    if((unsigned)field>FIELD_DEPARTMENT||u->deleting||
       (field==FIELD_NAME&&!store_name_valid(text))||(field==FIELD_EMPLOYEE&&!store_employee_valid(text))||
       (field==FIELD_ADMIN&&value&&(!u->registered||!u->enabled))||
       (field==FIELD_PERIOD&&(from||until)&&(from<=0||from>=until))||
       (field>=FIELD_PROFILE&&group_name(s,field==FIELD_PROFILE,value,name)))return -1;
    snprintf(sql,sizeof sql,"UPDATE users SET %s,updated_utc=?3 WHERE id=?4 AND state='active'",column[field]);
    sqlite3_stmt *q;
    if(exec(s,"BEGIN IMMEDIATE"))return -1;
    if(prepare(s,&q,sql))return finish(s,-1);
    if(field==FIELD_ADMIN)sqlite3_bind_int(q,1,value);
    else if(field==FIELD_PERIOD){
        if(from){sqlite3_bind_int64(q,1,from);sqlite3_bind_int64(q,2,until);}
    }else bind_text(q,1,field>=FIELD_PROFILE?name:text);
    sqlite3_bind_int64(q,3,time(NULL));sqlite3_bind_int64(q,4,u->record_id);
    return finish(s,done(s,q)||sqlite3_changes(s->db)!=1||audit(s,u->local_id,"edit",column[field]));
}
int store_secret(UserStore *s,const AppUser *u,unsigned k,const char *ref)
{
    if((k!=CREDENTIAL_CARD&&k!=CREDENTIAL_PASSWORD)||!*ref||u->deleting||exec(s,"BEGIN IMMEDIATE"))return -1;
    sqlite3_stmt *q;
    if(prepare(s,&q,"UPDATE credentials SET credential_ref=?,state=2,registered_utc=?2,updated_utc=?2 "
        "WHERE user_id=?3 AND kind=?4"))return finish(s,-1);
    bind_text(q,1,ref);sqlite3_bind_int64(q,2,time(NULL));sqlite3_bind_int64(q,3,u->record_id);bind_text(q,4,modality_name(k));
    return finish(s,done(s,q)||sqlite3_changes(s->db)!=1||audit(s,u->local_id,"register",modality_name(k)));
}
int store_lookup(UserStore *s,unsigned kind,const char *key,AppUser *u,char verifier[128])
{
    sqlite3_stmt *q;
    if(kind!=CREDENTIAL_CARD&&kind!=CREDENTIAL_PASSWORD)return -1;
    const char *sql=kind==CREDENTIAL_CARD?
        "SELECT u.local_id,c.credential_ref FROM users u JOIN credentials c ON u.id=c.user_id "
        "WHERE c.state=2 AND c.kind=?1 AND c.credential_ref<>'' AND c.credential_ref=?2":
        "SELECT u.local_id,c.credential_ref FROM users u JOIN credentials c ON u.id=c.user_id "
        "WHERE c.state=2 AND c.kind=?1 AND c.credential_ref<>'' AND u.employee_id=?2";
    if(prepare(s,&q,sql))return -1;
    bind_text(q,1,modality_name(kind));bind_text(q,2,key);
    int id=-1;
    if(sqlite3_step(q)==SQLITE_ROW){
        id=sqlite3_column_int(q,0);
        if(verifier)app_utf8_copy(verifier,128,(const char*)sqlite3_column_text(q,1));
    }
    sqlite3_finalize(q);
    return id<0?-1:store_get(s,id,u);
}
int store_unbind(UserStore *s,const AppUser *u,unsigned k,int pending)
{
    if(!(u->registered&k)||(u->is_admin&&u->registered==k)||exec(s,"BEGIN IMMEDIATE"))return -1;
    sqlite3_stmt *q;
    if(prepare(s,&q,pending?"INSERT OR IGNORE INTO removals VALUES(?,?)":
        "DELETE FROM removals WHERE user_id=? AND modality=?"))return finish(s,-1);
    sqlite3_bind_int64(q,1,u->record_id);sqlite3_bind_int(q,2,k);
    if(done(s,q))return finish(s,-1);
    if(pending)return finish(s,0);
    if(prepare(s,&q,"UPDATE credentials SET credential_ref='',state=0,registered_utc=NULL,template_uuid=NULL,"
       "hand_side=NULL,updated_utc=? WHERE user_id=? AND kind=?"))return finish(s,-1);
    sqlite3_bind_int64(q,1,time(NULL));sqlite3_bind_int64(q,2,u->record_id);bind_text(q,3,modality_name(k));
    return finish(s,done(s,q)||sqlite3_changes(s->db)!=1||audit(s,u->local_id,"remove",modality_name(k)));
}
int store_removal(UserStore *s,AppUser *u,unsigned *k)
{
    sqlite3_stmt *q;
    if(prepare(s,&q,"SELECT local_id,modality FROM removals JOIN users ON id=user_id LIMIT 1"))return -1;
    int rc=sqlite3_step(q),id=-1;
    if(rc==SQLITE_ROW){id=sqlite3_column_int(q,0);*k=sqlite3_column_int(q,1);}
    sqlite3_finalize(q);
    return rc==SQLITE_DONE?0:id<0||store_get(s,id,u)?-1:1;
}
int store_replaced(UserStore *s,const AppUser *u,unsigned k,int side)
{
    sqlite3_stmt *q;
    if(exec(s,"BEGIN IMMEDIATE"))return -1;
    if(prepare(s,&q,"UPDATE credentials SET updated_utc=?1,registered_utc=?1,hand_side=?2 WHERE "
        "user_id=?3 AND kind=?4 AND state=2"))return finish(s,-1);
    sqlite3_bind_int64(q,1,time(NULL));if(side>=0)sqlite3_bind_int(q,2,side);
    sqlite3_bind_int64(q,3,u->record_id);bind_text(q,4,modality_name(k));
    return finish(s,done(s,q)||sqlite3_changes(s->db)!=1||audit(s,u->local_id,"replace",modality_name(k)));
}

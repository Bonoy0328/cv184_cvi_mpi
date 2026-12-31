/* Runs only on the access owner thread, after the biometric workers drain. */
static unsigned database_mask(void)
{
    return (palm?CREDENTIAL_PALM:0)|(face?CREDENTIAL_FACE:0)|(finger?CREDENTIAL_FINGER:0);
}
static int maintenance_templates(unsigned mask,int erase)
{
    if(mask&~database_mask())return -1;
    int total=0;
    for(unsigned k=1;k<=CREDENTIAL_FINGER;k<<=1){
        if(!(mask&k))continue;
        int (*list)(uint16_t*,int)=k==CREDENTIAL_FACE?face->ids:k==CREDENTIAL_PALM?palm->ids:finger->ids;
        uint16_t ids[APP_TEMPLATE_SLOTS];
        int n=list(ids,APP_TEMPLATE_SLOTS);
        if(n<0||n>APP_TEMPLATE_SLOTS)return -1;
        total+=n;
        for(int i=0;i<n;i++){
            if(ids[i]>=APP_TEMPLATE_SLOTS)return -1;
            if(erase&&delete_template_kind(k,ids[i]))return -1;
        }
        if(erase&&list(ids,APP_TEMPLATE_SLOTS)!=0)return -1;
    }
    return total;
}

/* Only the private flat avatars directory belongs to the user store. Never
 * follow an avatar_path from SQLite or a symlink into device configuration. */
static int maintenance_avatars(int erase)
{
    char path[448];snprintf(path,sizeof path,"%s/avatars",data_directory);
    int fd=open(path,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if(fd<0)return -1;
    DIR *dir=fdopendir(fd);
    if(!dir){close(fd);return -1;}
    int n=0;
    for(;;){
        errno=0;
        struct dirent *entry=readdir(dir);
        if(!entry){if(errno)n=-1;break;}
        const char *name=entry->d_name;
        if(!strcmp(name,".")||!strcmp(name,".."))continue;
        struct stat st;
        if(fstatat(fd,name,&st,AT_SYMLINK_NOFOLLOW)||(!S_ISREG(st.st_mode)&&!S_ISLNK(st.st_mode))||
           (erase&&unlinkat(fd,name,0))){n=-1;break;}
        ++n;
    }
    if(erase&&fsync(fd))n=-1;
    closedir(dir);
    return n;
}
static int finish_purge(enum data_action action,unsigned mask)
{
    if(maintenance_templates(mask,1)<0||maintenance_avatars(1)<0||maintenance_avatars(0)!=0)return -1;
    return store_data_finish(&store,action,mask);
}
static int resume_purge(void)
{
    enum data_action action;unsigned mask;
    int rc=store_data_pending(&store,&action,&mask);
    if(rc!=1)return rc;
    printf("ACCESS resuming confirmed data purge action=%d\n",action);
    return finish_purge(action,mask);
}
static void data_command(const AccessCommand *c)
{
    DataReview *r=&work.review;
    int query=c->type==ACCESS_DATA_QUERY;
    int purge=c->action==DATA_USERS||c->action==DATA_ALL;
    unsigned mask=database_mask();
    const char *error=NULL;
    if(c->epoch!=observed_auth_epoch||current_context()!=CTX_MAINTENANCE)return;
    if(query){r->epoch=c->epoch;r->action=c->action;}
    if(!work.ready||work.registering||work.busy)error="人员库不可用或正在处理";
    else if(c->action<DATA_RECORDS||c->action>DATA_ALL)error="操作无效";
    else if(query){
        r->templates=r->avatars=0;
        if(store_data_counts(&store,&r->counts))error="读取数据失败，请重试";
        else if(purge&&((r->counts.modalities&~mask)||
                (r->templates=maintenance_templates(mask,0))<0))error="模板库不可用，请检查算法";
        else if(purge&&(r->avatars=maintenance_avatars(0))<0)error="无法读取头像目录";
    }else if(!c->confirmed||r->state!=DATA_REVIEW||r->sequence!=c->review_sequence||
             r->action!=c->action||r->epoch!=c->epoch)error="请重新选择操作并确认";
    else {
        work.busy=1;publish();
        if(purge&&(maintenance_templates(mask,0)!=r->templates||maintenance_avatars(0)!=r->avatars))
            error="数据已变化，请重新确认";
        else if(store_data_begin(&store,c->action,mask,&r->counts))
            error="未执行，请检查存储后重新确认";
        else if(purge&&finish_purge(c->action,mask)){
            /* The committed intent owns the old slots until recovery. */
            work.ready=work.palm_ready=work.face_ready=work.finger_ready=0;
            error="删除未完成，请重启继续处理";
        }else{
            if(purge){
                work.orphan_count=0;
                memset(work.users,0,sizeof work.users);
                memset(limits,0,sizeof limits);
                sodium_memzero(&prepared,sizeof prepared);
                memset(&enrolling,0,sizeof enrolling);
                memset(work.success_name,0,sizeof work.success_name);
                work.matched=0;work.recognition[0]=0;
            }
            if(purge||c->action==DATA_ADMINS){
                pthread_mutex_lock(&lock);admin_record=0;pthread_mutex_unlock(&lock);
            }
            if(c->action==DATA_RECORDS||c->action==DATA_ALL)store_checkpoint(&store,1);
            refresh();
            if(!work.ready)error="操作后读取失败，请重启检查";
        }
        work.busy=0;
    }
    r->sequence++;
    r->state=error?DATA_FAILED:query?DATA_REVIEW:DATA_DONE;
    snprintf(r->message,sizeof r->message,"%s",error?error:"");
    if(!query)printf("ACCESS maintenance action=%d result=%s\n",c->action,error?"failed":"done");
    publish();
}

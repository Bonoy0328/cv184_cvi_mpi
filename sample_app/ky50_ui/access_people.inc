/* All database access, including the final authorization decision, stays on
 * the access owner thread. The PIN worker only sees its private inputs. */
static enum access_context current_context(void)
{
    pthread_mutex_lock(&lock);
    enum access_context c=(!async_enabled||auth_epoch==observed_auth_epoch)?context:CTX_OFF;
    pthread_mutex_unlock(&lock);
    return c;
}
static int swap_begin(unsigned k,int uuid)
{
    if(!swap_templates||swap_templates(k,SWAP_BEGIN))return -1;
    if(!delete_template_kind(k,uuid))return 0;
    if(swap_templates(k,SWAP_ABORT))work.ready=0;
    return -1;
}
static int finish_biometric(unsigned k,int side)
{
    int valid=template_complete(k,enrolling_template_uuid)==1;
    if(!replacing)return !valid||store_finish_enroll_kind(&store,enrolling.local_id,side,k);
    replacing=0;
    if(!valid||swap_templates(k,SWAP_COMMIT)){
        if(swap_templates(k,SWAP_ABORT)){work.ready=0;return -1;}
        return -2; /* The original template and index are active again. */
    }
    /* Same user and template ID. The atomic file swap is the commit.
     * A later metadata/audit write failure cannot invalidate the binding. */
    if(store_replaced(&store,&enrolling,k,side))
        fprintf(stderr,"ACCESS replacement committed but audit update failed\n");
    return 0;
}
static void access_reject(const char *msg,uint64_t ms)
{
    ++work.recognition_sequence;work.matched=-1;last_event=ms;
    app_utf8_copy(work.recognition,sizeof work.recognition,msg);
    if(current_context()==CTX_DOOR)publish();
    else event(ACCESS_EVENT_ERROR,0,msg);
}
/* A successful verification always uses the same feedback and door path,
 * regardless of whether the user tapped Management first. */
static void match_feedback(const AppUser *u,unsigned k,uint64_t ms,int record_error)
{
    ++work.recognition_sequence;work.matched=1;last_event=ms;
    if(k==CREDENTIAL_CARD||k==CREDENTIAL_PASSWORD)
        snprintf(work.recognition,sizeof work.recognition,"%s  %s",
            record_error?"已开门，记录保存失败":"验证通过",*u->name?u->name:u->employee_id);
    else if(record_error)
        snprintf(work.recognition,sizeof work.recognition,"识别成功，记录保存失败");
    else
        snprintf(work.recognition,sizeof work.recognition,"%s识别成功  %s\n工号 %s",
            k==CREDENTIAL_FACE?"人脸":k==CREDENTIAL_FINGER?"指纹":"",
            *u->name?u->name:"未设置姓名",u->employee_id);
}
static int allow_match(const AppUser *u,unsigned k,float score,uint64_t ms)
{
    enum access_context ctx=current_context();
    if(!work.ready||!(u->registered&k))return 0;
    if(ctx!=CTX_PIN&&ctx!=CTX_DOOR)return 0;
    const char *why=store_denial(u,&work.directory,access_clock?access_clock():0);
    if(!why)return 1;
    store_record_denied(&store,u,score,ms,k,why);
    access_reject(why,ms);
    return 0;
}
static void door_credential(const AppUser *u,unsigned k,uint64_t ms)
{
    if(!allow_match(u,k,1,ms))return;
    if(success_cooldown_remaining(ms)){access_reject("刚刚已开门，请稍后重试",ms);return;}
    int rc=store_record_match_kind(&store,u,1,ms,k);
    match_feedback(u,k,ms,rc);
    recognized(k,ms,u);
    if(k==CREDENTIAL_PASSWORD)event(ACCESS_EVENT_OPEN,u->local_id,"密码验证通过");
}
static struct pin_job {
    AppUser user;
    unsigned epoch,ticket;
    uint64_t start_us;
    enum access_context expected;
    int setup,ok;
    char digits[33],verifier[crypto_pwhash_STRBYTES];
} pin;
/* The UI sends SAVE only after its second entry matches. A digest can
 * only be committed for the same edit, screen generation and user. */
static struct {
    int64_t record;
    unsigned epoch,ticket;
    char verifier[crypto_pwhash_STRBYTES];
} prepared;
static struct pin_limit {int64_t record;unsigned failures;uint64_t until;} limits[APP_MAX_USERS];
static atomic_int pin_done;
static int pin_active;
static pthread_t pin_thread;
static void *pin_hash(void *unused)
{
    (void)unused;
#ifdef ARCH_CV184X
    /* Linux per-thread nice. Keep normal (non-RT) scheduling. */
    if(setpriority(PRIO_PROCESS,0,-4))perror("PIN worker nice");
#endif
    size_t len=strlen(pin.digits);
    if(sodium_init()>=0){
        /* Budget for a single CV184X core while the live camera is running.
         * Verification reads the salt and parameters from each encoded hash. */
        if(pin.setup)pin.ok=!crypto_pwhash_str_alg(pin.verifier,pin.digits,len,2,4*1024*1024,crypto_pwhash_ALG_ARGON2ID13);
        else pin.ok=!crypto_pwhash_str_verify(pin.verifier,pin.digits,len);
    }
    sodium_memzero(pin.digits,sizeof pin.digits);
    printf("PIN %s elapsed_ms=%llu\n",pin.setup?"prepare":"verify",
        (unsigned long long)((access_us()-pin.start_us)/1000));
    atomic_store(&pin_done,1);
    return NULL;
}
static void pin_shutdown(void)
{
    if(pin_active)pthread_join(pin_thread,NULL);
    pin_active=0;
    sodium_memzero(&pin,sizeof pin);
}
static void pin_poll(uint64_t ms)
{
    if(!atomic_load(&pin_done))return;
    pthread_join(pin_thread,NULL);pin_active=work.busy=0;
    struct pin_limit *l=&limits[pin.user.local_id];
    if(!pin.setup&&!pin.ok&&++l->failures>=5){l->until=ms+60000;l->failures=0;}
    if(pin.epoch!=observed_auth_epoch||current_context()!=pin.expected)publish();
    else if(pin.setup){
        if(pin.ok){
            prepared.record=pin.user.record_id;
            prepared.epoch=pin.epoch;
            prepared.ticket=pin.ticket;
            memcpy(prepared.verifier,pin.verifier,sizeof pin.verifier);
        }
        publish();
    }else if(pin.ok){
        *l=(struct pin_limit){0};door_credential(&pin.user,CREDENTIAL_PASSWORD,ms);
    }else access_reject(ms<l->until?"错误五次，请等 60 秒":"工号或密码错误",ms);
    sodium_memzero(&pin,sizeof pin);
}
static void start_pin(const AccessCommand *c,enum access_context ctx,uint64_t ms)
{
    if(ctx!=CTX_PIN&&ctx!=CTX_SET_PIN)return;
    if(!store_employee_valid(c->secret)||strlen(c->secret)<6){access_reject("请输入 6 至 32 位数字",ms);return;}
    pin.setup=c->type==ACCESS_PREPARE_PIN;
    if(pin.setup!=(ctx==CTX_SET_PIN))return;
    pin.start_us=access_us();pin.ticket=c->pin_ticket;pin.expected=ctx;
    if(pin.setup)sodium_memzero(&prepared,sizeof prepared);
    if(pin.setup?(store_get(&store,c->local_id,&pin.user)||pin.user.record_id!=c->record_id):
       store_lookup(&store,CREDENTIAL_PASSWORD,c->employee_id,&pin.user,pin.verifier)){
        pin_shutdown();access_reject("工号或密码错误",ms);return;
    }
    struct pin_limit *l=&limits[pin.user.local_id];
    if(l->record!=pin.user.record_id)*l=(struct pin_limit){.record=pin.user.record_id};
    if(!pin.setup&&ms<l->until){pin_shutdown();access_reject("密码已锁定，请稍后重试",ms);return;}
    memcpy(pin.digits,c->secret,sizeof pin.digits);
    pin.epoch=c->epoch;atomic_store(&pin_done,0);
    if(pthread_create(&pin_thread,NULL,pin_hash,NULL)){pin_shutdown();access_reject("密码服务繁忙",ms);return;}
    pin_active=1;work.busy=!pin.setup;publish();
}
/* The frame, result and polling paths can each observe navigation first. */
static void sync_context(unsigned epoch)
{
    if(epoch==observed_auth_epoch)return;
    if(async_enabled)bio_worker_cancel(0);
    sodium_memzero(&prepared,sizeof prepared);
    observed_auth_epoch=epoch;
    candidate_count=face_candidates=finger_candidates=0;
    unmatched_since=face_unmatched=finger_unmatched=0;
    latched=success_hold;face_latched=face_held;finger_latched=finger_held;
}
static void people_command(const AccessCommand *c,uint64_t ms)
{
    enum access_context ctx=current_context();
    if(work.registering||c->epoch!=observed_auth_epoch)return;
    AppUser u;
    if(c->type==ACCESS_PIN||c->type==ACCESS_PREPARE_PIN){start_pin(c,ctx,ms);return;}
    if(c->type==ACCESS_GROUP){
        int rc=store_group(&store,c->value,&c->group,c->remove);
        event(rc?ACCESS_EVENT_ERROR:ACCESS_EVENT_DIRECTORY,0,rc==-2?"仍有人员使用，无法删除":rc?"请检查名称、时段或容量":"已保存");
        return;
    }
    if(c->type==ACCESS_CARD&&ctx!=CTX_BIND){
        if(ctx!=CTX_DOOR)return;
        if(!store_lookup(&store,CREDENTIAL_CARD,c->secret,&u,NULL))door_credential(&u,CREDENTIAL_CARD,ms);
        else access_reject("此卡未登记",ms);
        return;
    }
    const char *err=NULL;
    if(store_get(&store,c->local_id,&u)||u.record_id!=c->record_id||u.deleting)err="人员状态已改变";
    else if(c->type==ACCESS_SAVE_PIN){
        uint64_t start=access_us();
        if(ctx!=CTX_SET_PIN||prepared.epoch!=c->epoch||prepared.record!=u.record_id||
           !c->pin_ticket||prepared.ticket!=c->pin_ticket||
           store_secret(&store,&u,CREDENTIAL_PASSWORD,prepared.verifier))err="密码保存失败";
        else limits[u.local_id]=(struct pin_limit){0};
        sodium_memzero(&prepared,sizeof prepared);
        printf("PIN save elapsed_ms=%llu\n",(unsigned long long)((access_us()-start)/1000));
    }
    else if(c->type==ACCESS_CARD){
        if(store_secret(&store,&u,CREDENTIAL_CARD,c->secret))err="卡已绑定或保存失败";
    }else if(c->type==ACCESS_EDIT){
        if(c->field==FIELD_ADMIN){
            int others=0;
            for(int i=0;i<work.count;i++)if(work.users[i].record_id!=u.record_id&&work.users[i].is_admin)others++;
            if(!u.registered&&c->value)err="请先登记一种验证方式";
            if(u.is_admin&&!others&&!c->value&&!c->confirmed)err="请再次确认取消最后一位管理员";
        }
        if(!err&&store_edit(&store,&u,c->field,c->name,c->value,c->from,c->until))
            err=c->field==FIELD_EMPLOYEE?"工号已存在或格式不正确":"保存失败，请检查输入";
    }else if(c->type==ACCESS_REMOVE){
        unsigned k=c->modality;
        if(!k||(k&(k-1))||!(u.registered&k))err="此方式未登记";
        else if(u.is_admin&&u.registered==k)err="请先登记其他方式或取消管理员权限";
        else if(k<=CREDENTIAL_FINGER&&template_exists(k,user_uuid(&u,k))<0)err="模板库不可用";
        else if((k<=CREDENTIAL_FINGER&&(store_unbind(&store,&u,k,1)||delete_template_kind(k,user_uuid(&u,k))))||
                store_unbind(&store,&u,k,0)){
            if(k<=CREDENTIAL_FINGER)work.ready=0;
            err="删除未完成，请重启检查";
        }
    }else err="无效操作";
    event(err?ACCESS_EVENT_ERROR:ACCESS_EVENT_UPDATED,c->local_id,err?err:"已保存");
}

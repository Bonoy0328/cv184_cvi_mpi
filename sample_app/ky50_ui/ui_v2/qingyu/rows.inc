/* Optional data-bound rows for the two rolling lists. Included by gate.c. */
bool gate_refresh(void){
    if(gate_current()<GATE_MENU || gate_current()>=GATE_PAGE_COUNT)return false;
    draw_page(u.page);
    return true;
}
bool gate_users(const qy_user_t *r,size_t n,lv_event_cb_t cb){
    if(gate_current()!=GATE_USERS || n>8 || (!r && n))return false;
    Obj *p=u.v.items[17];
    if(lv_obj_get_child_count(p))return false;
    static const uint32_t bg[]={0xffe8eef8,0xffdaf2f0,0xffecebfa};
    static const uint32_t fg[]={0xff1956b9,0xff006961,0xff5149ab};
    static const unsigned icon[]={23,24,26,27};
    for(size_t i=0;i<n;i++){
        if(!r[i].initial || !r[i].name || !r[i].id_label)return false;
    }
    for(size_t i=0;i<n;i++){
        int y=(int)i*98;
        Obj *hit=box(p,24,y,432,98,0,0);
        if(cb){
            lv_obj_set_clickable(hit,true);
            lv_obj_set_style_bg_color(hit,lv_color_hex(0xe8eef8),LV_STATE_PRESSED);
            lv_obj_set_style_bg_opa(hit,LV_OPA_COVER,LV_STATE_PRESSED);
            lv_obj_add_event_cb(hit,cb,LV_EVENT_CLICKED,r[i].ref);
        }
        box(p,24,y+97,432,1,0,0xffdee8f6);
        box(p,24,y+19,59,59,30,bg[i%3]);
        label(p,32,y+33,44,30,23,fg[i%3],r[i].initial,false);
        label(p,88,y+18,89,29,23,0xff102844,r[i].name,false);
        if(r[i].admin){
            box(p,177,y+19,73,30,18,0xffe8eef8);
            label(p,178,y+23,71,21,17,0xff1956b9,"管理员",false);
        }
        label(p,88,y+55,104,23,17,0xff4a627e,r[i].id_label,false);
        unsigned pair[2],m=0;
        for(unsigned j=0;j<4 && m<2;j++){
            if(r[i].icons&(1u<<j))pair[m++]=icon[j];
        }
        for(unsigned j=0;j<m;j++)pic(p,393-36*(int)(m-1-j),y+36,pair[j]);
        pic(p,434,y+38,25);
    }
    return true;
}
bool gate_logs(const qy_log_t *r,size_t n){
    if(gate_current()!=GATE_LOGS || n>6 || (!r && n))return false;
    Obj *p=u.v.items[5];
    if(lv_obj_get_child_count(p)!=11)return false;
    if(!n)return true;
    for(size_t i=0;i<n;i++){
        if(!r[i].initial || !r[i].name || !r[i].method_direction || !r[i].time)return false;
    }
    Obj *card=box(p,24,219,432,2+88*(int)n,20,0xffffffff);
    lv_obj_set_style_border_width(card,1,0);
    lv_obj_set_style_border_color(card,lv_color_hex(0xdee8f6),0);
    lv_obj_set_style_border_opa(card,LV_OPA_COVER,0);
    for(size_t i=0;i<n;i++){
        int y=219+88*(int)i;
        if(i)box(p,25,y+1,430,1,0,0x1f102942);
        box(p,41,y+21,48,48,24,0xffe8eef8);
        label(p,43,y+29,44,30,23,0xff1956b9,r[i].initial,false);
        label(p,93,y+16,86,28,21,0xff102844,r[i].name,false);
        label(p,93,y+51,136,21,17,0xff4a627e,r[i].method_direction,false);
        label(p,377,y+17,72,25,19,0xff102844,r[i].time,false);
        label(p,378,y+50,71,21,17,r[i].passed?0xff05705c:0xffab2e22,
              r[i].passed?"已通过":"未通过",false);
    }
    return true;
}

/* SPDX-License-Identifier: GPL-3.0-or-later
 * The planner reserves every destination and following growth gap only
 * in RAM. Gaps remain available to the native allocator on disk. */
static int room(const Volume *v,const uint8_t *bits,unsigned first,unsigned count)
{
    if(first>v->length||count>v->length-first)return 0;
    for(unsigned i=0;i<count;i++)if(!free_at(bits,first+i))return 0;
    return 1;
}
static int add_move(Volume *v,Plan *p,Map *m,uint8_t *bits,const Node *node,unsigned policy)
{
    if(node->type!=IFS_FS_ENTRY_FILE)return IFS_FS_UNSUPPORTED;
    if(!node->bytes)return IFS_FS_OK;
    if(p->count==MAX_BLOCK/40)return IFS_FS_NO_SPACE;
    int rc=mapped(v,node,m);if(rc)return rc;
    if(!m->count||m->chains||!simple_fe(v,node))return IFS_FS_UNSUPPORTED;
    unsigned count=blocks_for(v,node->bytes),gap=policy?(count+9)/10:0;
    unsigned dest=m->run[0].position;
    int move=m->count!=1||!room(v,bits,dest+count,gap);
    if(move){
        unsigned run=0;dest=0;
        for(unsigned i=v->root+2;i<v->length;i++){
            if(!free_at(bits,i))run=0;
            else if(++run==count+gap){dest=i+1-run;break;}
        }
        if(!dest)return IFS_FS_NO_SPACE;
        for(unsigned i=0;i<m->count;i++){
            if(m->run[i].hole)return IFS_FS_UNSUPPORTED;
            for(unsigned k=0;k<blocks_for(v,m->run[i].length);k++)free_bit(bits,m->run[i].position+k,1);
        }
    }
    for(unsigned k=0;k<count+gap;k++)free_bit(bits,dest+k,0);
    p->moves[p->count++]=(Move){node->id,dest,count,gap,(unsigned)move,node->bytes};
    return IFS_FS_OK;
}
static int plan_impl(void *handle,const char *path,uint32_t policy,void **out)
{
    if(!out)return IFS_FS_INVALID;
    *out=NULL;
    if(!path||(policy!=0&&policy!=10))return IFS_FS_INVALID;
    /* Analysis computes a plan without writing. Execution requires
     * a new plan on an exclusive writer mount. */
    Volume *v=mounted(handle);if(!v)return IFS_FS_INVALID;
    if(v->open||v->plan||cancel(v))return IFS_FS_BUSY;
    int rc=0;
    if(generation==UINTPTR_MAX)return IFS_FS_BUSY;
    rc=audit(v,0);if(rc)return rc;
    Entry e;rc=resolve(v,path,&e);if(rc)return rc;
    Plan *p=v->host.allocate(v->host.context,sizeof(*p));
    Map *m=v->host.allocate(v->host.context,sizeof(*m));
    uint8_t *bits=scratch(v);
    if(!p||!m||!bits)rc=IFS_FS_NO_MEMORY;
    if(!rc){
        zero(p,sizeof(*p));p->token=++generation;
        if(e.node.type==IFS_FS_ENTRY_FILE)rc=add_move(v,p,m,bits,&e.node,policy);
        else for(unsigned i=0;!rc;i++){
            Entry file;rc=child(v,&e.node,NULL,0,i,&file);
            if(rc==IFS_FS_END){rc=IFS_FS_OK;break;}
            if(!rc)rc=add_move(v,p,m,bits,&file.node,policy);
        }
    }
    drop(v,m);drop(v,bits);
    if(rc)drop(v,p);
    else{v->plan=p;*out=(void *)p->token;}
    return rc;
}
WRAP(plan_moves,(void *h,const char *s,uint32_t p,void **out),plan_impl(h,s,p,out))
static Plan *current(Volume *v,void *token)
{
    Plan *p=v?v->plan:NULL;
    return p&&p->token==(uintptr_t)token?p:NULL;
}
static int verify_impl(void *h,void *token)
{
    Volume *v=mounted(h);Plan *p=current(v,token);
    if(!p||p->done!=p->count)return IFS_FS_INVALID;
    int rc=audit(v,0);if(rc)return rc;
    for(unsigned i=0;i<p->count;i++){
        const Move *r=p->moves+i;
        Node f;rc=inode(v,r->id,&f);if(rc)return rc;
        if(f.bytes!=r->bytes||f.length!=8||le32(f.raw+176)!=f.bytes||
           le32(f.raw+180)!=r->start||!room(v,v->bits,r->start+r->count,r->gap))
            return IFS_FS_CORRUPT;
    }
    return IFS_FS_OK;
}
WRAP(verify_moves,(void *h,void *token),verify_impl(h,token))
static int execute_impl(void *h,void *token,uint64_t *moved)
{
    if(!moved)return IFS_FS_INVALID;
    *moved=0;
    Volume *v=mounted(h);Plan *p=current(v,token);
    if(!p)return IFS_FS_INVALID;
    if(!exclusive(&v->host))return IFS_FS_ACCESS;
    if(v->open)return IFS_FS_BUSY;
    int rc=audit(v,0);if(rc)return rc;
    for(;p->done<p->count;p->done++){
        const Move *r=p->moves+p->done;
        if(!r->move)continue;
        if(cancel(v))return IFS_FS_BUSY;
        if(!room(v,v->bits,r->start,r->count+r->gap))return IFS_FS_BUSY;
        Node f;rc=inode(v,r->id,&f);if(rc)return rc;
        if(f.bytes!=r->bytes)return IFS_FS_BUSY;
        rc=replace(v,&f,0,NULL,0,r->start);if(rc)return rc;
        *moved+=f.bytes;
    }
    return verify_impl(h,token);
}
WRAP(execute_moves,(void *h,void *t,uint64_t *m),execute_impl(h,t,m))
static void release_moves(void *handle,void *token)
{
    if(!enter())return;
    Volume *v=mounted(handle);Plan *p=current(v,token);
    if(p){v->plan=NULL;drop(v,p);}
    (void)leave(IFS_FS_OK);
}

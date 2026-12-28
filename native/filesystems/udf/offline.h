/* SPDX-License-Identifier: GPL-3.0-or-later
 * Mutations require a closed, fully inventoried 1.02 overwritable volume.
 * During explicit repair the file entries, not the stale free bitmap, are
 * authoritative. Other layouts remain accessible through the reader. */
typedef struct {uint32_t id,start,count,gap;unsigned move;uint64_t bytes;} Move;
typedef struct {uintptr_t token;unsigned count,done;Move moves[MAX_BLOCK/40];} Plan;
static void drop(Volume *v,void *p){if(p)v->host.release(v->host.context,p);}
static int free_at(const uint8_t *m,uint32_t n){return (m[24+n/8]>>(n%8))&1;}
static int claim(uint8_t *m,unsigned n)
{
    if(!free_at(m,n))return IFS_FS_CORRUPT;
    free_bit(m,n,0);return IFS_FS_OK;
}
static unsigned blocks_for(const Volume *v,uint64_t n){return (unsigned)((n+v->block-1)/v->block);}
static int geometry(Volume *v)
{
    if((v->block!=2048&&v->block!=4096)||v->host.volume_bytes<(UINT64_C(8)<<20)||
       v->host.volume_bytes>(UINT64_C(16)<<30)||v->start!=USTART||
       v->length!=v->blocks-520||v->partition||v->revision!=UREV||v->root!=map_size(v)+1||
       v->host.volume_bytes!=(uint64_t)v->blocks*v->block)return IFS_FS_UNSUPPORTED;
    unsigned anchor[3]={256,v->blocks-257,v->blocks-1};
    uint8_t raw[MAX_BLOCK],other[MAX_BLOCK];
    for(unsigned i=0;i<3;i++){
        int rc=absblock(v,anchor[i],raw);if(rc)return rc;
        if(!tag(raw,v->block,2,anchor[i],512)||le32(raw+16)!=16*v->block||le32(raw+20)!=UMAIN||
           le32(raw+24)!=16*v->block||le32(raw+28)!=v->blocks-160)return IFS_FS_CORRUPT;
    }
    for(unsigned i=0;i<6;i++){
        static const unsigned ids[]={1,6,5,7,4,8};
        unsigned a=UMAIN+i,b=v->blocks-160+i;
        int rc=absblock(v,a,raw);if(!rc)rc=absblock(v,b,other);if(rc)return rc;
        if(!tag(raw,v->block,ids[i],a,16)||!tag(other,v->block,ids[i],b,16))return IFS_FS_UNSUPPORTED;
        if(i==1&&(le32(raw+252)!=v->root-1||le32(raw+432)!=4*v->block||
                  le32(raw+436)!=ULVID||raw[242]||!same(raw+16,other+16,430)))return IFS_FS_UNSUPPORTED;
        if(i==2&&(le32(raw+184)!=4||le32(raw+64)!=map_size(v)*v->block||le32(raw+68)||
                  le32(raw+56)||le32(raw+72)||le32(raw+80)||le32(raw+88)||
                  !same(raw+16,other+16,496)))return IFS_FS_UNSUPPORTED;
    }
    int rc=absblock(v,ULVID+1,raw);if(rc)return rc;
    if(!tag(raw,v->block,8,ULVID+1,16))return IFS_FS_UNSUPPORTED;
    rc=absblock(v,ULVID,v->lvid);if(rc)return rc;
    if(!tag(v->lvid,v->block,9,ULVID,134)||le32(v->lvid+76)!=46||le32(v->lvid+124)!=1||
       le32(v->lvid+28)>1||le16(v->lvid+130)>UREV||le64(v->lvid+40)<16)return IFS_FS_UNSUPPORTED;
    return IFS_FS_OK;
}
static int simple_fe(const Volume *v,const Node *f)
{
    const uint8_t *p=f->raw;
    return le16(p)==261&&f->offset==176&&!le16(p+34)&&le16(p+48)==1&&
           !le32(p+112)&&le32(p+108)&&le64(p+64)==blocks_for(v,f->bytes)&&
           f->bytes<UINT64_C(0x40000000);
}
static int census(Volume *v,uint8_t *bits,uint32_t *free_count,uint32_t *files,uint64_t *next)
{
    int rc=geometry(v);if(rc)return rc;
    Node root;rc=inode(v,v->root,&root);if(rc)return rc;
    if(!simple_fe(v,&root)||root.type!=IFS_FS_ENTRY_DIRECTORY||root.length!=8||
       root.bytes<40||root.bytes>v->block||le32(root.raw+176)!=root.bytes||
       le32(root.raw+180)<=v->root||le32(root.raw+180)>=v->length)return IFS_FS_UNSUPPORTED;
    unsigned directory=le32(root.raw+180);
    uint8_t d[MAX_BLOCK];rc=partblock(v,directory,d);if(rc)return rc;
    if(!tag(d,40,257,directory,40)||d[18]!=10||d[19]||le32(d+24)!=v->root)return IFS_FS_CORRUPT;
    empty_map(v,bits);free_bit(bits,v->root+1,1);free_bit(bits,directory,0);
    *free_count=v->length-v->root-2;*files=0;*next=le64(v->lvid+40);
    Map *map=v->host.allocate(v->host.context,sizeof(*map));if(!map)return IFS_FS_NO_MEMORY;
    unsigned offsets[MAX_BLOCK/40];uint64_t ids[MAX_BLOCK/40];
    for(unsigned pos=40;pos<root.bytes;){
        if(cancel(v)){rc=IFS_FS_BUSY;break;}
        if(root.bytes-pos<40||*files>=MAX_BLOCK/40){rc=IFS_FS_CORRUPT;break;}
        uint8_t *fid=d+pos;unsigned n=fid[19],size=(38+n+3)&~3u;
        if(fid[18]||!n||le16(fid+36)||fid[38]!=8){rc=IFS_FS_UNSUPPORTED;break;}
        if(size>root.bytes-pos||!tag(fid,size,257,directory,size)||
           le16(fid+16)!=1||le32(fid+20)!=v->block||le16(fid+28)||n<2){rc=IFS_FS_CORRUPT;break;}
        for(unsigned k=1;k<n;k++)if(fid[38+k]<32||fid[38+k]>126||fid[38+k]=='/'||fid[38+k]==92)
            rc=IFS_FS_UNSUPPORTED;
        if(rc)break;
        unsigned id=le32(fid+24);
        if(id>=v->length||(rc=claim(bits,id))){rc=IFS_FS_CORRUPT;break;}
        Node f;rc=inode(v,id,&f);if(rc)break;
        if(!simple_fe(v,&f)||f.type!=IFS_FS_ENTRY_FILE){rc=IFS_FS_UNSUPPORTED;break;}
        uint64_t uid=le64(f.raw+160);
        if(uid<16||uid>=UINT32_MAX||le32(fid+32)!=uid){rc=IFS_FS_CORRUPT;break;}
        if(*next<=uid)*next=uid+1;
        for(unsigned k=0;k<*files;k++){
            uint8_t *prev=d+offsets[k];
            if(uid==ids[k]||(prev[19]==n&&same(prev+38,fid+38,n)))rc=IFS_FS_CORRUPT;
        }
        if(rc)break;
        offsets[*files]=pos;ids[*files]=uid;(*files)++;(*free_count)--;
        rc=mapped(v,&f,map);if(rc)break;
        if(map->chains||map->bytes!=f.bytes){rc=IFS_FS_UNSUPPORTED;break;}
        for(unsigned i=0;!rc&&i<map->count;i++){
            const Run *r=map->run+i;
            if(r->hole){rc=IFS_FS_UNSUPPORTED;break;}
            for(unsigned k=0;k<blocks_for(v,r->length);k++){
                rc=claim(bits,r->position+k);if(rc)break;
                (*free_count)--;
            }
        }
        if(rc)break;
        pos+=size;
    }
    drop(v,map);return rc;
}
static int close_integrity(Volume *v,const uint8_t *bits,unsigned free_count,unsigned files,uint64_t next)
{
    int rc=store(v,v->start,bits,map_size(v));if(!rc)rc=barrier(v);if(rc)return rc;
    uint8_t q[MAX_BLOCK];copy(q,v->lvid,v->block);stamp(v,q+16);p32(q+28,1);p64(q+40,next);
    p32(q+80,free_count);p32(q+120,files);finish_tag(q,9,ULVID,134);
    rc=store(v,ULVID,q,1);if(!rc)rc=barrier(v);if(rc)return rc;
    copy(v->lvid,q,v->block);v->free_blocks=free_count;v->open=0;
    return IFS_FS_OK;
}
static int audit(Volume *v,int repair)
{
    if(v->open&&!repair)return IFS_FS_BUSY;
    if((v->block!=2048&&v->block!=4096)||v->blocks>8388608)return IFS_FS_UNSUPPORTED;
    unsigned bytes=map_size(v)*v->block,free_count=0,files=0;uint64_t next=0;
    uint8_t *bits=v->host.allocate(v->host.context,bytes);
    if(!bits)return IFS_FS_NO_MEMORY;
    int rc=census(v,bits,&free_count,&files,&next);
    if(!rc&&v->open){
        if(!repair||!exclusive(&v->host)||le32(v->lvid+28)!=0)rc=IFS_FS_ACCESS;
        else rc=close_integrity(v,bits,free_count,files,next);
    }else if(!rc){
        if(le32(v->lvid+28)!=1||le32(v->lvid+80)!=free_count||le32(v->lvid+120)!=files||
           le64(v->lvid+40)!=next)rc=IFS_FS_CORRUPT;
        for(unsigned i=0;!rc&&i<map_size(v);i++){
            uint8_t p[MAX_BLOCK];rc=partblock(v,i,p);if(rc)break;
            if(!i&&!tag(p,v->block,264,0,24)){rc=IFS_FS_CORRUPT;break;}
            unsigned skip=i?0:16;
            if(!same(p+skip,bits+i*v->block+skip,v->block-skip))rc=IFS_FS_CORRUPT;
        }
    }
    if(rc)drop(v,bits);
    else{drop(v,v->bits);v->bits=bits;}
    return rc;
}
static int check_impl(void *h,uint32_t flags,uint64_t *errors)
{
    Volume *v=mounted(h);if(!v||!errors||flags)return IFS_FS_INVALID;
    *errors=0;int rc=audit(v,0);if(rc==IFS_FS_CORRUPT)*errors=1;
    return rc;
}
WRAP(check_fs,(void *h,uint32_t f,uint64_t *e),check_impl(h,f,e))
static int recover_impl(void *h,uint32_t flags,uint64_t *repaired)
{
    Volume *v=mounted(h);if(!v||!repaired||flags)return IFS_FS_INVALID;
    *repaired=0;if(!exclusive(&v->host))return IFS_FS_ACCESS;
    if(v->plan)return IFS_FS_BUSY;
    unsigned open=v->open;int rc=audit(v,1);
    if(!rc&&open)*repaired=1;
    return rc;
}
WRAP(recover,(void *h,uint32_t f,uint64_t *e),recover_impl(h,f,e))
static int sync_impl(void *h)
{
    Volume *v=mounted(h);if(!v)return IFS_FS_INVALID;
    if(!exclusive(&v->host))return IFS_FS_ACCESS;
    return v->open?IFS_FS_BUSY:barrier(v);
}
WRAP(sync_fs,(void *h),sync_impl(h))
static int ranges(void *h,uint64_t cursor,IfsFsAllocationRangeV2 *out,uint32_t cap,uint32_t *written)
{
    if(!written)return IFS_FS_INVALID;
    *written=0;if(!out||!cap||!enter())return !out||!cap?IFS_FS_INVALID:IFS_FS_BUSY;
    Volume *v=mounted(h);if(!v)return leave(IFS_FS_INVALID);
    if(cursor>v->host.volume_bytes)return leave(IFS_FS_INVALID);
    if(cursor==v->host.volume_bytes)return leave(IFS_FS_END);
    if(v->open)return leave(IFS_FS_BUSY);
    if(!v->bits){int rc=audit(v,0);if(rc)return leave(rc);}
    for(unsigned i=0;cursor<v->host.volume_bytes&&i<65536;i++){
        unsigned block=(unsigned)(cursor/v->block);
        unsigned state=(block<v->start||block>=v->start+v->length)?IFS_FS_SPACE_RESERVED:
          free_at(v->bits,block-v->start)?IFS_FS_SPACE_FREE:IFS_FS_SPACE_ALLOCATED;
        uint64_t end=(uint64_t)(block+1)*v->block;
        if(*written&&out[*written-1].state==state)out[*written-1].length+=end-cursor;
        else{
            if(*written==cap)break;
            out[(*written)++]=(IfsFsAllocationRangeV2){cursor,end-cursor,state,0};
        }
        cursor=end;
    }
    return leave(IFS_FS_OK);
}
static const IfsFsAllocationOpsV2 allocation={
    .header={2,sizeof(allocation),IFS_FS_GROUP_ALLOCATION,0,IFS_FS_ALLOCATION_MAP},.map=ranges};
static int extents(void *h,const char *path,uint64_t first,IfsFsExtentV2 *out,uint32_t cap,uint32_t *written)
{
    if(!written)return IFS_FS_INVALID;
    *written=0;
    if(!path||!out||!cap)return IFS_FS_INVALID;
    if(!enter())return IFS_FS_BUSY;
    Volume *v=mounted(h);if(!v||v->open)return leave(v?IFS_FS_BUSY:IFS_FS_INVALID);
    Entry e;int rc=resolve(v,path,&e);if(rc)return leave(rc);
    if(e.node.type!=IFS_FS_ENTRY_FILE||e.node.ad==3)return leave(IFS_FS_UNSUPPORTED);
    Map *m=v->host.allocate(v->host.context,sizeof(*m));if(!m)return leave(IFS_FS_NO_MEMORY);
    rc=mapped(v,&e.node,m);
    for(unsigned i=0;!rc&&i<m->count;i++)if(m->run[i].hole)rc=IFS_FS_UNSUPPORTED;
    for(unsigned i=0;!rc&&i<m->count&&*written<cap;i++)if(i>=first&&m->run[i].logical<e.node.bytes){
        Run *r=&m->run[i];uint64_t n=e.node.bytes-r->logical;if(n>r->length)n=r->length;
        out[(*written)++]=(IfsFsExtentV2){.logical_offset=r->logical,
            .physical_offset=(uint64_t)(v->start+r->position)*v->block,.length=n};
    }
    drop(v,m);return leave(!rc&&!*written?IFS_FS_END:rc);
}

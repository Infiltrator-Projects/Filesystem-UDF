/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copy-on-write ordinary files. During each update a standard open LVID
 * warns readers that the free-space bitmap may need reconstruction.
 * A new extent never reuses a block referenced by the old file entry. */
static int writable(Volume *v)
{
    if(!v)return IFS_FS_INVALID;
    if(!exclusive(&v->host))return IFS_FS_ACCESS;
    if(v->open||v->plan||!v->bits)return IFS_FS_BUSY;
    return cancel(v)?IFS_FS_BUSY:IFS_FS_OK;
}
static uint8_t *scratch(Volume *v)
{
    unsigned bytes=map_size(v)*UB;
    uint8_t *p=v->host.allocate(v->host.context,bytes);
    if(p)copy(p,v->bits,bytes);
    return p;
}
static int begin_update(Volume *v)
{
    if(cancel(v))return IFS_FS_BUSY;
    uint8_t q[UB];copy(q,v->lvid,UB);
    p32(q+28,0);stamp(v,q+16);finish_tag(q,9,ULVID,134);
    v->open=1;
    int rc=store(v,ULVID,q,1);
    if(!rc)rc=barrier(v);
    return rc;
}
static int publish(Volume *v,const uint8_t *bits,const uint8_t *fe,unsigned free_blocks,
                   unsigned files,uint64_t next)
{
    int rc=store(v,v->start+le32(fe+12),fe,1);
    if(!rc)rc=barrier(v);
    if(!rc)rc=close_integrity(v,bits,free_blocks,files,next);
    if(!rc)copy(v->bits,bits,map_size(v)*UB);
    return rc;
}
static int create_impl(void *handle,const char *path,uint32_t type)
{
    Volume *v=mounted(handle);int rc=writable(v);if(rc)return rc;
    if(type!=IFS_FS_ENTRY_FILE)return IFS_FS_UNSUPPORTED;
    if(!path||path[0]!='/'||!path[1])return IFS_FS_INVALID;
    unsigned chars=0;
    while(path[1+chars]){
        uint8_t c=(uint8_t)path[1+chars];
        if(chars==254||c<32||c>126||c=='/'||c==92)return IFS_FS_UNSUPPORTED;
        chars++;
    }
    Entry e;rc=resolve(v,path,&e);if(!rc)return IFS_FS_EXISTS;
    if(rc!=IFS_FS_NOT_FOUND)return rc;
    Node root;rc=inode(v,v->root,&root);if(rc)return rc;
    unsigned bytes=(39+chars+3)&~3u;
    uint64_t next=le64(v->lvid+40);
    if(root.bytes>UB-bytes||!v->free_blocks||next>=UINT32_MAX)return IFS_FS_NO_SPACE;
    unsigned id=v->root+2;
    while(id<v->length&&!free_at(v->bits,id))id++;
    if(id==v->length)return IFS_FS_NO_SPACE;
    uint8_t data[UB],file[UB];rc=partblock(v,v->root+1,data);if(rc)return rc;
    new_fe(v,file,id,0,next);
    uint8_t *fid=data+root.bytes;
    zero(fid,bytes);p16(fid+16,1);fid[19]=chars+1;addr(fid+20,id,UB);p32(fid+32,(uint32_t)next);
    fid[38]=8;copy(fid+39,path+1,chars);finish_tag(fid,257,v->root+1,bytes);
    root.bytes+=bytes;p64(root.raw+56,root.bytes);p32(root.raw+176,(uint32_t)root.bytes);
    stamp(v,root.raw+84);copy(root.raw+96,root.raw+84,12);
    finish_tag(root.raw,261,v->root,184);
    uint8_t *bits=scratch(v);if(!bits)return IFS_FS_NO_MEMORY;
    free_bit(bits,id,0);
    rc=begin_update(v);
    if(!rc)rc=store(v,v->start+id,file,1);
    if(!rc)rc=store(v,v->start+v->root+1,data,1);
    if(!rc)rc=barrier(v);
    if(!rc)rc=publish(v,bits,root.raw,v->free_blocks-1,le32(v->lvid+120)+1,next+1);
    drop(v,bits);return rc;
}
WRAP(create_file,(void *h,const char *p,uint32_t t),create_impl(h,p,t))
static int append(uint8_t *fe,unsigned *used,unsigned block,unsigned bytes)
{
    if(*used>176){
        uint8_t *last=fe+*used-8;
        if(!(le32(last)%UB)&&le32(last+4)+le32(last)/UB==block){
            p32(last,le32(last)+bytes);return IFS_FS_OK;
        }
    }
    if(*used>UB-8)return IFS_FS_NO_SPACE;
    addr(fe+*used,block,bytes);*used+=8;return IFS_FS_OK;
}
/* dest==0 is a range write. A nonzero dest is a disjoint, contiguous
 * destination chosen by the immutable relocation plan. */
static int rewrite(Volume *v,const Node *f,uint64_t at,const uint8_t *data,uint32_t n,
                   uint32_t dest,Map *m,uint8_t *bits)
{
    int rc=mapped(v,f,m);if(rc)return rc;
    if(m->chains||m->bytes!=f->bytes||!simple_fe(f))return IFS_FS_UNSUPPORTED;
    uint64_t size=f->bytes>at+n?f->bytes:at+n;
    if(size>=UINT64_C(0x40000000))return IFS_FS_UNSUPPORTED;
    uint32_t count=blocks_for(size),before=blocks_for(f->bytes);
    if(count-before>v->free_blocks)return IFS_FS_NO_SPACE;
    uint8_t fe[UB],buf[UB];copy(fe,f->raw,176);zero(fe+176,UB-176);
    unsigned used=176,search=v->root+2,run=0;
    for(unsigned i=0;i<count;i++){
        if(cancel(v))return IFS_FS_BUSY;
        uint64_t lo=(uint64_t)i*UB,hi=lo+UB;
        uint32_t len=size-lo<UB?(uint32_t)(size-lo):UB;
        uint32_t old=0;
        if(i<before){
            while(run<m->count&&m->run[run].logical+m->run[run].length<=lo)run++;
            if(run==m->count||m->run[run].hole||lo<m->run[run].logical)return IFS_FS_CORRUPT;
            old=m->run[run].position+(unsigned)((lo-m->run[run].logical)/UB);
        }
        uint32_t block=old;
        if(dest||!old||(lo<at+n&&hi>at)||(f->bytes>lo&&f->bytes<hi&&size>f->bytes)){
            if(dest){
                if(dest>=v->length||i>=v->length-dest)return IFS_FS_CORRUPT;
                block=dest+i;
            }else{
                while(search<v->length&&!free_at(v->bits,search))search++;
                if(search==v->length)return IFS_FS_NO_SPACE;
                block=search++;
            }
            if(!free_at(v->bits,block)||!free_at(bits,block))return IFS_FS_CORRUPT;
            if(old){
                rc=partblock(v,old,buf);if(rc)return rc;
                if(f->bytes<hi)zero(buf+(size_t)(f->bytes-lo),(size_t)(hi-f->bytes));
                free_bit(bits,old,1);
            }else zero(buf,UB);
            if(n&&lo<at+n&&hi>at){
                uint64_t a=lo>at?lo:at,b=hi<at+n?hi:at+n;
                copy(buf+(size_t)(a-lo),data+(size_t)(a-at),(size_t)(b-a));
            }
            rc=store(v,v->start+block,buf,1);if(rc)return rc;
            free_bit(bits,block,0);
        }
        rc=append(fe,&used,block,len);if(rc)return rc;
    }
    p64(fe+56,size);p64(fe+64,count);p32(fe+172,used-176);
    if(!dest){stamp(v,fe+84);copy(fe+96,fe+84,12);}
    finish_tag(fe,261,f->id,used);
    /* The old descriptor and allocation remain live until the disjoint
     * data has been read back and made durable. */
    rc=barrier(v);if(!rc)rc=begin_update(v);if(rc)return rc;
    return publish(v,bits,fe,v->free_blocks-(count-before),le32(v->lvid+120),le64(v->lvid+40));
}
static int replace(Volume *v,const Node *f,uint64_t at,const uint8_t *data,unsigned n,unsigned dest)
{
    Map *m=v->host.allocate(v->host.context,sizeof(*m));uint8_t *bits=scratch(v);
    int rc=m&&bits?rewrite(v,f,at,data,n,dest,m,bits):IFS_FS_NO_MEMORY;
    drop(v,bits);drop(v,m);return rc;
}
static int write_impl(void *handle,const char *path,uint64_t at,const void *src,uint32_t n)
{
    Volume *v=mounted(handle);int rc=writable(v);if(rc)return rc;
    if((n&&!src)||at>v->host.volume_bytes||n>v->host.volume_bytes-at)return IFS_FS_INVALID;
    Entry e;rc=resolve(v,path,&e);if(rc)return rc;
    if(e.node.type!=IFS_FS_ENTRY_FILE)return IFS_FS_INVALID;
    return n?replace(v,&e.node,at,src,n,0):IFS_FS_OK;
}
WRAP(write_file,(void *h,const char *p,uint64_t at,const void *s,uint32_t n),write_impl(h,p,at,s,n))

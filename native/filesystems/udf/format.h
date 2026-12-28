/* SPDX-License-Identifier: GPL-3.0-or-later
 * ECMA-167 Part 3 volume structures, Part 4 file structures.
 * Overwritable UDF 1.02, physical partition, short allocation descriptors.
 * All addressing is relative to the supplied volume. */
enum { USTART=257, UMAIN=96, ULVID=128, UREV=0x102, VRS_OFFSET=32768 };
/* The recognition area starts at byte 32768 on both media types. The
 * anchor and the physical partition use logical block numbers. */
static unsigned vrs_start(const Volume *v){return VRS_OFFSET/v->block;}
static void p16(uint8_t *p,uint32_t x){p[0]=(uint8_t)x;p[1]=(uint8_t)(x>>8);}
static void p32(uint8_t *p,uint32_t x){p16(p,x);p16(p+2,x>>16);}
static void p64(uint8_t *p,uint64_t x){p32(p,(uint32_t)x);p32(p+4,x>>32);}
static void finish_tag(uint8_t *p,unsigned id,uint32_t lba,unsigned bytes)
{
    p16(p,id);p16(p+2,2);p16(p+4,0);p16(p+6,1);
    p16(p+8,crc16(p+16,bytes-16));p16(p+10,bytes-16);p32(p+12,lba);
    unsigned sum=0;
    for(unsigned i=0;i<16;i++)sum+=p[i];
    p[4]=(uint8_t)sum;
}
static int exclusive(const IfsFsHostRuntimeV2 *h)
{
    return !(h->capabilities&IFS_FS_HOST_READ_ONLY)&&
        (h->capabilities&IFS_FS_HOST_EXCLUSIVE)&&(h->capabilities&IFS_FS_HOST_DURABLE)&&
        h->write_at&&h->flush;
}
static int barrier(const Volume *v)
{return v->host.flush(v->host.context)?IFS_FS_IO_ERROR:IFS_FS_OK;}
static int store(const Volume *v,uint32_t lba,const uint8_t *p,uint32_t blocks)
{
    if(!blocks||lba>=v->blocks||blocks>v->blocks-lba||blocks>UINT32_MAX/v->block)return IFS_FS_INVALID;
    int rc=ifs_fs_host_write_bytes_v2(&v->host,(uint64_t)lba*v->block,p,blocks*v->block);
    uint8_t check[MAX_BLOCK];
    for(unsigned i=0;!rc&&i<blocks;i++){
        rc=absblock(v,lba+i,check);
        if(!rc&&!same(p+(size_t)i*v->block,check,v->block))rc=IFS_FS_IO_ERROR;
    }
    return rc;
}
static void cs(uint8_t *p){copy(p+1,"OSTA Compressed Unicode",23);}
static void dstring(uint8_t *p,unsigned cap,const char *s,unsigned len)
{if(len){p[0]=8;copy(p+1,s,len);p[cap-1]=(uint8_t)(len+1);}}
static void domain_id(uint8_t *p){copy(p+1,"*OSTA UDF Compliant",19);p16(p+24,UREV);}
static void impl_id(uint8_t *p){copy(p+1,"*InfiltratorOS",14);}
static void addr(uint8_t *p,uint32_t block,uint32_t len){p32(p,len);p32(p+4,block);}
static void stamp(const Volume *v,uint8_t *p)
{
    zero(p,12);
    if(!v->host.realtime_ns)return;
    uint64_t now=v->host.realtime_ns(v->host.context);
    if(!now)return;
    unsigned t=(unsigned)((now/1000000000u)%86400u);
    unsigned days=(unsigned)(now/UINT64_C(86400000000000)),year=1970,month=0;
    static const uint8_t md[]={31,28,31,30,31,30,31,31,30,31,30,31};
    for(;;year++){
        unsigned leap=year%4==0&&(year%100!=0||year%400==0);
        if(days>=365+leap){days-=365+leap;continue;}
        while(days>=(unsigned)md[month]+(month==1&&leap)){days-=md[month]+(month==1&&leap);month++;}
        break;
    }
    p16(p,0x1000);p16(p+2,year);p[4]=month+1;p[5]=days+1;
    p[6]=t/3600;p[7]=(t/60)%60;p[8]=t%60;
    p[9]=(now/10000000u)%100;p[10]=(now/100000u)%100;p[11]=(now/1000u)%100;
}
static unsigned map_size(const Volume *v){return ((v->length+7u)/8u+24u+v->block-1)/v->block;}
static void free_bit(uint8_t *m,unsigned n,int free)
{uint8_t b=(uint8_t)(1u<<(n%8));if(free)m[24+n/8]|=b;else m[24+n/8]&=(uint8_t)~b;}
static void empty_map(const Volume *v,uint8_t *m)
{
    zero(m,map_size(v)*v->block);p32(m+16,v->length);p32(m+20,(v->length+7)/8);
    for(unsigned i=map_size(v)+3;i<v->length;i++)free_bit(m,i,1);
    finish_tag(m,264,0,24);
}
static void new_fe(const Volume *v,uint8_t *p,unsigned id,unsigned directory,uint64_t uid)
{
    zero(p,v->block);p16(p+20,4);p16(p+24,1);p[27]=directory?4:5;
    p32(p+44,directory?0x3ca5:0x3884);p16(p+48,1);
    stamp(v,p+72);copy(p+84,p+72,12);copy(p+96,p+72,12);
    p32(p+108,1);impl_id(p+128);p64(p+160,uid);
    if(directory){p64(p+56,40);p64(p+64,1);p32(p+172,8);addr(p+176,id+1,40);}
    finish_tag(p,261,id,directory?184:176);
}
static int vds(const Volume *v,unsigned base,const char *set)
{
    uint8_t p[MAX_BLOCK];
    for(unsigned i=0;i<16;i++){
        unsigned id=0,n=512;
        zero(p,v->block);
        if(i<5)p32(p+16,i+1);
        switch(i){
        case 0:
            id=1;dstring(p+24,32,v->label,v->label_bytes);
            p16(p+56,1);p16(p+58,1);p16(p+60,2);p16(p+62,3);p32(p+64,1);p32(p+68,1);
            dstring(p+72,128,set,29);cs(p+200);cs(p+264);impl_id(p+344);stamp(v,p+376);
            impl_id(p+388);p16(p+488,1);break;
        case 1:
            id=6;n=446;cs(p+20);dstring(p+84,128,v->label,v->label_bytes);
            p32(p+212,v->block);domain_id(p+216);addr(p+248,v->root-1,v->block);
            p32(p+264,6);p32(p+268,1);impl_id(p+272);addr(p+432,ULVID,4*v->block);
            p[440]=1;p[441]=6;p16(p+442,1);break;
        case 2:
            id=5;p16(p+20,1);copy(p+25,"+NSR02",6);addr(p+64,0,map_size(v)*v->block);
            p32(p+184,4);p32(p+188,v->start);p32(p+192,v->length);impl_id(p+196);break;
        case 3:
            id=7;n=72;p32(p+20,6);addr(p+24,vrs_start(v)+4,(UMAIN-vrs_start(v)-4)*v->block);addr(p+32,112,16*v->block);
            addr(p+40,132,124*v->block);addr(p+48,v->blocks-263,6*v->block);
            addr(p+56,v->blocks-256,96*v->block);addr(p+64,v->blocks-144,143*v->block);break;
        case 4:
            id=4;copy(p+21,"*UDF LV Info",12);p16(p+44,UREV);cs(p+52);
            dstring(p+116,128,v->label,v->label_bytes);impl_id(p+352);break;
        case 5:id=8;break;
        }
        if(id)finish_tag(p,id,base+i,n);
        int rc=store(v,base+i,p,1);if(rc)return rc;
    }
    return IFS_FS_OK;
}
static int profile(IfsFsFormatProfileV2 *p)
{
    if(!p||p->structure_bytes<sizeof(*p))return IFS_FS_INVALID;
    *p=(IfsFsFormatProfileV2){.structure_bytes=sizeof(*p),.format_variant=UREV,.probe_variant=UREV,
        .flags=IFS_FS_FORMAT_ACCEPTS_LABEL|IFS_FS_FORMAT_REQUIRE_CHECK,.exact_block_bytes=0,
        .minimum_bytes=UINT64_C(8)<<20,.recommended_bytes=UINT64_C(2048)<<20,
        .maximum_bytes=UINT64_C(16)<<30,.layout=IFS_FS_LAYOUT_MULTI_EXTENT};
    return IFS_FS_OK;
}
static const IfsFsFormatProfileOpsV2 format_ops={
    .header={2,sizeof(format_ops),IFS_FS_GROUP_FORMAT_PROFILE,0,IFS_FS_FORMAT_PROFILE_DEFAULT},
    .get_default=profile};
static int format_impl(const IfsFsHostRuntimeV2 *h,uint32_t variant,const char *name,uint32_t flags)
{
    if(!ifs_fs_host_v2_valid(h))return IFS_FS_INVALID;
    if(!exclusive(h))return IFS_FS_ACCESS;
    const uint32_t block=h->logical_sector_bytes>2048u?4096u:2048u;
    if(variant!=UREV||flags||h->volume_bytes%block||h->volume_bytes<(UINT64_C(8)<<20)||
       h->volume_bytes>(UINT64_C(16)<<30)||h->logical_sector_bytes>4096)return IFS_FS_UNSUPPORTED;
    for(unsigned i=0;i<SLOTS;i++)if(slots[i].token)return IFS_FS_BUSY;
    Volume v={0};copy(&v.host,h,h->structure_bytes<sizeof(v.host)?h->structure_bytes:sizeof(v.host));
    if(!v.host.random_bytes)return IFS_FS_UNSUPPORTED;
    if(name)while(name[v.label_bytes]){
        uint8_t c=(uint8_t)name[v.label_bytes];
        if(c<32||c>126||v.label_bytes>=30)return IFS_FS_INVALID;
        v.label[v.label_bytes++]=(char)c;
    }
    char set[30]="0000000000000000InfiltratorOS";uint8_t uuid[8];
    if(v.host.random_bytes(v.host.context,uuid,sizeof(uuid)))return IFS_FS_IO_ERROR;
    for(unsigned i=0;i<16;i++)set[i]="0123456789abcdef"[(uuid[i/2]>>(i%2?0:4))&15];
    v.block=block;v.blocks=h->volume_bytes/block;v.start=USTART;v.length=v.blocks-520;
    unsigned maps=map_size(&v);v.root=maps+1;v.free_blocks=v.length-maps-3;
    uint8_t *m=h->allocate(h->context,maps*block);if(!m)return IFS_FS_NO_MEMORY;
    empty_map(&v,m);
    uint8_t p[MAX_BLOCK]={0};unsigned anchors[]={v.blocks-1,v.blocks-257,256};
    int rc=cancel(&v)?IFS_FS_BUSY:IFS_FS_OK;
    for(unsigned i=0;!rc&&i<3;i++)rc=store(&v,anchors[i],p,1);
    if(!rc)rc=barrier(&v);
    if(!rc)rc=store(&v,v.start,m,maps);
    h->release(h->context,m);if(rc)return rc;
    for(unsigned i=0;i<4;i++){
        zero(p,block);
        if(i<3){copy(p+1,i==0?"BEA01":i==1?"NSR02":"TEA01",5);p[6]=1;}
        rc=store(&v,vrs_start(&v)+i,p,1);if(rc)return rc;
    }
    rc=vds(&v,UMAIN,set);if(!rc)rc=vds(&v,v.blocks-160,set);if(rc)return rc;
    zero(p,block);stamp(&v,p+16);p32(p+28,1);p64(p+40,16);p32(p+72,1);p32(p+76,46);
    p32(p+80,v.free_blocks);p32(p+84,v.length);impl_id(p+88);p32(p+124,1);
    p16(p+128,UREV);p16(p+130,UREV);p16(p+132,UREV);finish_tag(p,9,ULVID,134);
    rc=store(&v,ULVID,p,1);if(rc)return rc;
    zero(p,block);finish_tag(p,8,ULVID+1,512);rc=store(&v,ULVID+1,p,1);if(rc)return rc;
    zero(p,block);stamp(&v,p+16);p16(p+28,3);p16(p+30,3);p32(p+32,1);p32(p+36,1);
    cs(p+48);dstring(p+112,128,v.label,v.label_bytes);cs(p+240);dstring(p+304,32,"InfiltratorOS",13);
    addr(p+400,v.root,block);domain_id(p+416);finish_tag(p,256,maps,512);
    rc=store(&v,v.start+maps,p,1);if(rc)return rc;
    new_fe(&v,p,v.root,1,0);rc=store(&v,v.start+v.root,p,1);if(rc)return rc;
    zero(p,block);p16(p+16,1);p[18]=10;addr(p+20,v.root,block);finish_tag(p,257,v.root+1,40);
    rc=store(&v,v.start+v.root+1,p,1);if(rc)return rc;
    rc=barrier(&v);if(rc)return rc;
    for(unsigned i=0;i<3;i++){
        zero(p,block);addr(p+16,UMAIN,16*block);addr(p+24,v.blocks-160,16*block);
        finish_tag(p,2,anchors[i],512);rc=store(&v,anchors[i],p,1);if(rc)return rc;
    }
    rc=barrier(&v);if(rc)return rc;
    Volume back;rc=discover(h,&back);if(rc)return rc;
    return back.root==v.root&&back.free_blocks==v.free_blocks&&back.label_bytes==v.label_bytes&&
        same(back.label,v.label,v.label_bytes)?IFS_FS_OK:IFS_FS_CORRUPT;
}
WRAP(format,(const IfsFsHostRuntimeV2 *h,uint32_t mode,const char *s,uint32_t flags),format_impl(h,mode,s,flags))

/* SPDX-License-Identifier: GPL-3.0-or-later
 * All writes go to a disposable in-memory disk. An optional independent
 * 128 MiB mkudffs image is copied into the buffer without modifying it. */
#define _POSIX_C_SOURCE 200809L
#include <infiltratr/filesystem_module_v2.h>
#include <assert.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t *media;
static unsigned size,cut,flushes,writes,allocs;
static int read_at(void *ctx,uint64_t offset,void *out,uint32_t bytes)
{
    (void)ctx;assert(offset<=size&&bytes<=size-offset&&bytes<=4096&&!(bytes%512)&&!(offset%512));
    memcpy(out,media+offset,bytes);return 0;
}
static int write_at(void *ctx,uint64_t offset,const void *src,uint32_t bytes)
{
    (void)ctx;assert(offset<=size&&bytes<=size-offset&&bytes<=4096&&!(bytes%512)&&!(offset%512));
    memcpy(media+offset,src,bytes);writes++;return 0;
}
static int flush(void *ctx){(void)ctx;return ++flushes==cut?-1:0;}
static int random_bytes(void *ctx,void *p,uint32_t n)
{(void)ctx;memset(p,0x67,n);return 0;}
static void *allocate(void *ctx,size_t n){(void)ctx;void *p=malloc(n);assert(p);allocs++;return p;}
static void release(void *ctx,void *p){(void)ctx;assert(allocs&&p);allocs--;free(p);}
int main(int argc,char **argv)
{
    assert(argc==2||argc==3);size=argc==3?128u<<20:8u<<20;
    media=calloc(1,size);assert(media);
    void *lib=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);assert(lib);
    IfsFsModuleApiEntryV2 entry;*(void **)(&entry)=dlsym(lib,IFS_FS_COMMON_EXPORT_V2);assert(entry);
    const IfsFsModuleApiV2 *a=entry();assert(ifs_fs_api_v2_valid(a,"udf"));
    const IfsFsCoreOpsV2 *c=(const void *)ifs_fs_group_v2(a,IFS_FS_GROUP_CORE);
    const IfsFsVolumeOpsV2 *v=(const void *)ifs_fs_group_v2(a,IFS_FS_GROUP_VOLUME);
    const IfsFsDefragOpsV2 *d=(const void *)ifs_fs_group_v2(a,IFS_FS_GROUP_DEFRAG);
    assert(c&&v&&d&&(d->header.capabilities&IFS_FS_DEFRAG_ALL)==IFS_FS_DEFRAG_ALL);
    IfsFsHostRuntimeV2 h={.abi_version=2,.structure_bytes=sizeof(h),
       .capabilities=IFS_FS_HOST_EXCLUSIVE|IFS_FS_HOST_DURABLE,.volume_bytes=size,
       .logical_sector_bytes=512,.physical_sector_bytes=4096,.maximum_transfer_bytes=4096,
       .read_at=read_at,.write_at=write_at,.allocate=allocate,.release=release,.flush=flush,.random_bytes=random_bytes};
    if(argc==3){
        FILE *in=fopen(argv[2],"rb");assert(in&&fread(media,1,size,in)==size&&fgetc(in)==EOF);
        fclose(in);
    }else{
        assert(v->format(&h,0x201,"Disk",0)==IFS_FS_UNSUPPORTED&&!writes);
        assert(v->format(&h,0x102,"Disk",0)==0);
    }
    void *s=NULL,*other=NULL;IfsFsVolumeInfoV2 info={.structure_bytes=sizeof(info)};
    assert(c->mount(&h,&s,&info)==0&&info.block_bytes==2048);
    assert(c->mount(&h,&other,&info)==IFS_FS_BUSY&&!other);
    assert(c->create(s,"/a",IFS_FS_ENTRY_FILE)==0);
    assert(c->create(s,"/a",IFS_FS_ENTRY_FILE)==IFS_FS_EXISTS);
    assert(c->create(s,"/b",IFS_FS_ENTRY_FILE)==0);
    uint8_t data[9999]={0},back[9999];for(unsigned i=0;i<sizeof(data);i++)data[i]=(uint8_t)(i%227);
    assert(c->write(s,"/a",0,data,4096)==0);
    assert(c->write(s,"/b",0,data,4096)==0);
    assert(c->write(s,"/a",4096,data+4096,sizeof(data)-4096)==0);
    assert(c->write(s,"/a",2047,"OK",2)==0);memcpy(data+2047,"OK",2);
    uint64_t errors=42;assert(v->check(s,0,&errors)==0&&!errors);
    uint8_t *saved=malloc(size);assert(saved);memcpy(saved,media,size);
    assert(c->unmount(s)==0&&!allocs);
    for(unsigned policy=0;policy<=10;policy+=10)for(cut=1;cut<=5;cut++){
        memcpy(media,saved,size);flushes=0;
        assert(c->mount(&h,&s,&info)==0);
        void *plan=NULL;uint64_t moved=0;
        assert(d->plan(s,"/",policy,&plan)==0&&plan);
        assert(c->write(s,"/a",0,"x",1)==IFS_FS_BUSY);
        assert(d->execute(s,plan,&moved)==IFS_FS_IO_ERROR&&flushes==cut);
        d->release_plan(s,plan);assert(c->unmount(s)==0&&!allocs);
        assert(c->mount(&h,&s,&info)==0);
        uint64_t count=7;
        assert(d->recover(s,0,&count)==0&&count==(cut>=2&&cut<=4));
        assert(d->recover(s,0,&count)==0&&count==0);
        assert(c->read(s,"/a",0,back,sizeof(back))==0&&!memcmp(data,back,sizeof(back)));
        assert(c->read(s,"/b",0,back,4096)==0&&back[2047]==(uint8_t)(2047%227));
        assert(v->check(s,0,&errors)==0&&!errors);
        assert(c->unmount(s)==0&&!allocs);
    }
    cut=0;memcpy(media,saved,size);free(saved);
    assert(c->mount(&h,&s,&info)==0);
    void *plan=NULL;uint64_t moved=0;
    assert(d->plan(s,"/",10,&plan)==0&&plan);
    assert(d->execute(s,plan,&moved)==0&&moved>=sizeof(data)&&d->verify(s,plan)==0);
    d->release_plan(s,plan);assert(c->unmount(s)==0&&!allocs);
    unsigned w=writes;media[257u*2048+24]^=1;
    assert(c->mount(&h,&s,&info)==IFS_FS_CORRUPT&&writes==w&&!allocs);
    media[257u*2048+24]^=1;media[(size/2048-1)*2048+16]^=2;
    assert(c->mount(&h,&s,&info)!=0&&writes==w&&!allocs);
    free(media);dlclose(lib);
    puts("UDF native COW, unaligned update, ten flush failures, replay, refusal of corrupt media PASS");
    return 0;
}

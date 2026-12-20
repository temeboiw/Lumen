/* Host structural tests for the NTFS $I30 B-tree primitives. */
#include "../kernel/ntfs.c"
#include <stdio.h>
#include <stdlib.h>

static void test_require(int ok,const char*what){if(!ok){fprintf(stderr,"NTFS index test failed: %s\n",what);exit(1);}}
static void test_put64(uint8_t*p,uint64_t v){for(int i=0;i<8;i++)p[i]=(uint8_t)(v>>(i*8));}
static void make_entry(uint8_t*out,uint64_t ref,const char*name){
    uint8_t key[68];memset(key,0,sizeof key);test_put64(key,5);key[64]=1;key[65]=1;ix_put16(key+66,(uint16_t)(uint8_t)name[0]);
    memset(out,0,88);test_put64(out,ref);ix_put16(out+8,88);ix_put16(out+10,sizeof key);memcpy(out+16,key,sizeof key);
}
int main(void){
    for(uint32_t i=0;i<65536;i++)ntfs_ix_upcase[i]=(uint16_t)i;
    for(uint32_t c='a';c<='z';c++)ntfs_ix_upcase[c]=(uint16_t)(c-'a'+'A');
    ntfs_ix_count=0;
    uint8_t e[88];make_entry(e,30,"z");test_require(ix_add_raw(e,88,68)==0,"insert z");
    make_entry(e,10,"a");test_require(ix_add_raw(e,88,68)==0,"insert a");
    make_entry(e,20,"m");test_require(ix_add_raw(e,88,68)==0,"insert m");
    ix_sort_entries();
    test_require(ntfs_ix_entries[0].bytes[16+66]=='a',"case-folded sort first");
    test_require(ntfs_ix_entries[1].bytes[16+66]=='m',"sort middle");
    test_require(ntfs_ix_entries[2].bytes[16+66]=='z',"sort last");
    test_require(ix_same_filename(ntfs_ix_entries[0].bytes+16,ntfs_ix_entries[0].bytes+16),"same filename");
    uint8_t upper[68];memset(upper,0,sizeof upper);upper[64]=1;upper[65]=1;ix_put16(upper+66,'A');
    test_require(ix_same_filename(ntfs_ix_entries[0].bytes+16,upper),"case-insensitive duplicate detection");
    ntfs_ix_node_t children[3]={{.vcn=11,.max_entry=0},{.vcn=22,.max_entry=1},{.vcn=33,.max_entry=2}};
    uint8_t parent[1024];uint32_t used=ix_make_internal_entries(children,3,parent,sizeof parent);
    test_require(used>0,"build internal B-tree separators");
    test_require(le16(parent+8)>=24&&le16(parent+12)==1,"internal entry flags");
    test_require(le64(parent+le16(parent+8)-8)==11,"left child VCN");
    test_require(ix_group_size(4,0)==2&&ix_group_size(4,2)==2,"balanced four-child grouping");
    test_require(ix_group_size(7,0)==3&&ix_group_size(7,3)==2&&ix_group_size(7,5)==2,"balanced seven-child grouping");
    uint8_t key[68];memset(key,0,sizeof key);key[64]=1;key[65]=1;ix_put16(key+66,'q');
    test_require(ix_apply_mutation(99,key,sizeof key,0)==0,"apply index insertion");
    test_require(ix_apply_mutation(100,key,sizeof key,0)<0,"reject case-insensitive duplicate");
    test_require(ix_apply_mutation(99,key,sizeof key,1)==0,"apply index deletion");
    uint64_t clusters[4]={200,201,100,101},lcn=0;uint8_t runs[64];uint32_t run_length=0;
    test_require(ix_encode_runlist(clusters,4,runs,sizeof runs,&run_length)==0,"encode fragmented mapping pairs");
    test_require(run_vcn_lcn_ex(runs,(uint16_t)run_length,0,&lcn)==0&&lcn==200,"decode first run");
    test_require(run_vcn_lcn_ex(runs,(uint16_t)run_length,1,&lcn)==0&&lcn==201,"decode contiguous cluster");
    test_require(run_vcn_lcn_ex(runs,(uint16_t)run_length,2,&lcn)==0&&lcn==100,"decode negative run delta");
    test_require(run_vcn_lcn_ex(runs,(uint16_t)run_length,3,&lcn)==0&&lcn==101,"decode final cluster");
    test_require(ntfs_runlist_contains_lcn(runs,(uint16_t)run_length,100)&&!ntfs_runlist_contains_lcn(runs,(uint16_t)run_length,102),"metadata run coverage");
    uint8_t attr[128]={0},reencoded[64];ix_put16(attr+32,72);memcpy(attr+72,runs,run_length);uint16_t run_count=0;uint64_t cluster_count=0;
    test_require(ix_parse_allocation_runs(attr,72+run_length,&run_count,&cluster_count)==0&&run_count==2&&cluster_count==4,"parse allocation mapping pairs");
    uint32_t encoded_length=0;test_require(ix_encode_allocation_runs(run_count,reencoded,sizeof reencoded,&encoded_length)==0,"re-encode allocation mapping pairs");
    test_require(run_vcn_lcn_ex(reencoded,(uint16_t)encoded_length,2,&lcn)==0&&lcn==100,"round-trip fragmented runlist");
    uint8_t record[128]={0};ix_put32(record+24,84);ix_put32(record+28,sizeof record);ix_put32(record+48,0x30);ix_put32(record+52,32);ix_put32(record+80,0xFFFFFFFFu);
    uint32_t record_used=84;test_require(ix_resize_attr(record,&record_used,48,40)==0&&record_used==92&&le32(record+88)==0xFFFFFFFFu,"grow MFT attribute safely");
    test_require(ix_resize_attr(record,&record_used,48,32)==0&&record_used==84&&le32(record+80)==0xFFFFFFFFu,"shrink MFT attribute safely");
    puts("NTFS INDEX B-TREE STRUCTURAL TEST PASS");
    return 0;
}

/* Compile test_rs3.c with -DRS3_ARCADE. Run the actual RS3 state machine
 * over private cache copies, or on synthetic NOR for CI. */
int main(int argc,char **argv)
{
    assert(argc==2 || argc==4 || argc==6);
    assert(mmap((void*)0x08000000,1<<20,PROT_READ|PROT_WRITE,
           MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED_NOREPLACE,-1,0)==(void*)0x08000000);
    fwl_buf=work;
    memset(flash,255,sizeof flash);
    if(argc>=4) {
        load(argv[2],flash,FWL_SLOT_SPAN,NULL);
        load(argv[3],flash+FWL_SLOT_SPAN,FWL_SLOT_SPAN,NULL);
    }
    if(argc==6) {
        /* Exchange real manager packets with the Python host over pipes. */
        assert(!strcmp(argv[5],"--pipe"));
        load(argv[4],(void*)0x08000000,1<<20,NULL);
        assert(inventory());
        for(;;) {
            uint32_t words[264];
            unsigned used=0;
            int c;
            while((c=getchar())!='\n') {
                if(c==EOF) return 0;
                int a=nibble(c),b=nibble(getchar());
                assert(a>=0 && b>=0 && used<sizeof words);
                ((uint8_t*)words)[used++]=(a<<4)|b;
            }
            if(setjmp(reset)) {
                assert(reboot(0)==2 && current.generation && peers(&current,0));
                arcade_armed=false;
            } else packet(words,used);
        }
    }
    memcpy(saved,flash,sizeof flash);
    load(argv[1],images[0],RS_SIZE_0,size);
    uint32_t ids[4];
    assert(arcade_inventory(ids) && ids[0]==crc32(0,flash,FWL_SLOT_SPAN));
    assert(ids[1]==crc32(0,flash+FWL_SLOT_SPAN,FWL_SLOT_SPAN));
    assert(inventory() && !latest && trial_paths(1)==1);
    memcpy(announced,images[0]+512,128);
    assert(!begin(1,1,0,announced) && !memcmp(saved,flash,sizeof flash));
    arcade_armed=true;
    assert(!begin(1,2,0,announced));
    announced[0].magic=0x3352534f;
    assert(!begin(1,1,0,announced));
    assert(!memcmp(saved,flash,sizeof flash));
    upload(1,1);
    assert(reboot(3)==3 && !current.generation && candidate.phase==RESTORING);
    upload(1,2);
    assert(reboot(0)==2 && current.slot==0 && peers(&current,0));
    arcade_armed=false;
    unsigned good=current.generation;
    for(int i=1;i<=6;i++) {
        modify(0);
        upload(1,10+i);
        cut=i<=3?i:0;
        assert(reboot(i<=3?0:i-3)==2 && current.generation==good);
        assert(peers(&current,0) && candidate.phase==REJECTED_SET);
        modify(0);
    }
    /* Leave a damaged inactive cache, then a torn first journal write. */
    memcpy(announced,images[0]+512,128);
    assert(begin(18,1,latest,announced));
    last_length=0;
    assert(!chunk(18,0,512,images[0],512));
    assert(chunk(18,0,0,images[0],512));
    assert(!verify(18));
    receiving=false;
    assert(inventory() && current.generation==good && peers(&current,0));
    journal copy=current;
    copy.seq=0;
    copy.slot=1;
    tear=1;
    assert(!record_phase(&copy,STAGED_SET));
    assert(inventory() && current.generation==good && peers(&current,0));
    /* Grow a real executable to the last legal word. Exercise both caches,
     * including the write beyond the former 120 KiB USB ceiling. */
    rs_header *h=(void*)(images[0]+512);
    memset(images[0]+size[0],0xa5,RS_SIZE_0-size[0]);
    unsigned original=size[0];
    h->size=size[0]=RS_SIZE_0;
    h->crc=crc32(crc32(0,images[0],512),images[0]+640,h->size-640);
    h->check=crc32(0,(const void*)h,120);
    assert(header_ok(0,h));
    upload(1,19);
    assert(reboot(0)==2 && current.slot==1 && peers(&current,0));
    load(argv[1],images[0],RS_SIZE_0,size);
    assert(size[0]==original);
    upload(1,20);
    assert(reboot(0)==2 && current.slot==0 && peers(&current,0));
    assert(!memcmp(saved,flash,FWL_SLOT_SPAN));
    assert(!memcmp(saved+sizeof flash-65536,flash+sizeof flash-65536,65536));
    assert(!RS3_ALLOWED(RS_BASE_0,RS_BASE_0+RS_SIZE_0,636,FWL_SLOT_A+8192));
    assert(!RS3_ALLOWED(RS_BASE_0,RS_BASE_0+RS_SIZE_0,636,ARC_SLOT(1)));
    puts("ARC3 provisioning, rollback, trial failures, torn journal, 436 KiB, protected regions OK");
    return 0;
}

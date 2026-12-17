/* PS2 memory-card image reader (FAT, directories), following the public-domain mymc format documentation by Ross Ridge.
 *
 * Accepted: PCSX2 file cards of 8, 16, 32 and 64 MiB, written as plain 512-byte pages or as raw 528-byte pages (512 data bytes and
 * 16 spare bytes of page ECC). The spare bytes are NOT authoritative. Cards carry them in several forms: the IOP's mcman writes the
 * Sony ECC (McDataChecksum, identical to mymc's and to ecc_calc below), PCSX2's own plain-image conversion writes its CalculateECC,
 * which differs from Sony's in bit 7 of the second byte for about half of all chunks, and other tools leave the bytes zero or erased.
 * The first version of this importer accepted only the Sony form and refused any other with "Memory-card page ECC mismatch" (issue
 * 53); which form the reporter's cards had is unknown. Corruption is instead found by what the importer reads: the superblock
 * geometry, the FAT chains, the directory entries, every file's size against its chain, and then the game's own summary and record
 * checksums (save_import.c). Page ECC is only counted, and only after one of those checks failed, so the refusal can say that the
 * card's ECC bytes were wrong as well. */
#include "p4pc/save_import.h"
#include "p4pc/game_profile.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CLUSTER 1024u
#define MAX_CLUSTERS 65536u /* the largest card PCSX2 creates: 64 MiB */
static uint32_t rd(const unsigned char *p) { return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
static int err(char *e,size_t cap,const char *s) { if(cap) snprintf(e,cap,"%s",s); return -1; }
static unsigned parity(unsigned x) { x^=x>>4; x^=x>>2; x^=x>>1; return x&1; }
/* Sony's three ECC bytes of a 128-byte chunk (mymc ps2mc_ecc.py). */
static void ecc_calc(const unsigned char *p,unsigned char out[3]) {
    static const unsigned masks[]={0x55,0x33,15,0,0xaa,0xcc,0xf0};
    unsigned cp=0x77,l0=127,l1=127;
    for(unsigned i=0;i<128;i++) { for(unsigned j=0;j<7;j++) cp^=parity(p[i]&masks[j])<<j; if(parity(p[i])) { l0^=~i; l1^=i; } }
    out[0]=(unsigned char)cp; out[1]=(unsigned char)(l0&127); out[2]=(unsigned char)l1;
}
/* A chunk's stored ECC is "unwritten" when its three bytes are all 0xFF (erased) or all 0; it matches when it equals the computed
 * bytes, ignoring bit 7 of the second one (PCSX2's copy of the algorithm keeps it, mymc's drops it). */
static int ecc_chunk_bad(const unsigned char *p,const unsigned char *stored) {
    if((stored[0]==0xff && stored[1]==0xff && stored[2]==0xff) || (!stored[0] && !stored[1] && !stored[2])) return 0;
    unsigned char want[3]; ecc_calc(p,want);
    return stored[0]!=want[0] || (stored[1]&127)!=want[1] || stored[2]!=want[2];
}
static size_t ecc_bad_pages(const unsigned char *b,size_t pages) {
    size_t bad=0;
    for(size_t i=0;i<pages;i++) {
        const unsigned char *p=b+i*528; int page_bad=0;
        for(size_t j=0;j<4 && !page_bad;j++) page_bad=ecc_chunk_bad(p+j*128,p+512+j*3);
        bad+=page_bad;
    }
    return bad;
}
typedef struct { unsigned char *raw; uint32_t clusters,alloc,end,root,ifc[32]; } Card;
static const unsigned char *cluster(Card *c,uint32_t n) { return n<c->clusters ? c->raw+(size_t)n*CLUSTER : NULL; }
static int fat(Card *c,uint32_t n,uint32_t *v) {
    if(n>=c->end) return -1;
    uint32_t group=(n/256)/256; if(group>=32) return -1;
    const unsigned char *ind=cluster(c,c->ifc[group]); if(!ind) return -1;
    const unsigned char *table=cluster(c,rd(ind+((n/256)%256)*4)); if(!table) return -1;
    *v=rd(table+(n%256)*4); return 0;
}
/* The bytes of the chain starting at allocatable cluster `start` (a loop, an unallocated entry or a cluster outside the card refuse). */
static unsigned char *chain(Card *c,uint32_t start,size_t *size) {
    unsigned char *seen=calloc(c->end?c->end:1,1); if(!seen) return NULL;
    uint32_t n=start,next; size_t count=0;
    while(1) {
        if(n>=c->end || seen[n] || !cluster(c,c->alloc+n) || fat(c,n,&next) || !(next&0x80000000)) { free(seen); return NULL; }
        seen[n]=1; count++;
        if(next==0xffffffff) break;
        n=next&0x7fffffff;
    }
    free(seen);
    unsigned char *out=malloc(count*CLUSTER); if(!out) return NULL;
    n=start;
    for(size_t i=0;i<count;i++) { memcpy(out+i*CLUSTER,cluster(c,c->alloc+n),CLUSTER); if(fat(c,n,&next)) { free(out); return NULL; } n=next&0x7fffffff; }
    *size=count*CLUSTER; return out;
}
/* How many pages of a raw 528-byte-page card image fail their ECC (0 for any other image): a refusal says so, because a damaged card
 * usually fails both. Never a reason to refuse by itself. */
size_t p4save_card_ecc_pages(const unsigned char *b,size_t n) {
    if(n<8192 || memcmp(b,"Sony PS2 Memory Card Format ",28)) return 0;
    uint32_t clusters=rd(b+48);
    if(!clusters || clusters>MAX_CLUSTERS || clusters%8192 || n!=(size_t)clusters*2*528) return 0;
    return ecc_bad_pages(b,(size_t)clusters*2);
}
/* Appends the ECC remark to a refusal that came from reading the card, when the card's spare bytes disagree with their data too. */
void p4save_card_ecc_note(const unsigned char *b,size_t n,char *e,size_t cap) {
    if(!cap || !e[0]) return;
    size_t bad=p4save_card_ecc_pages(b,n), used=strlen(e);
    if(bad && used+96<cap) snprintf(e+used,cap-used," (%zu page(s) of the card also fail their ECC: the card file is probably damaged)",bad);
}
/* Emit directories through the same checked archive writer as other formats. */
int p4save_card(const unsigned char *b,size_t n,int (*visit)(P4SaveArchive *,void *),void *ctx,char *e,size_t cap) {
    Card c={0}; int rc=-1;
    if(n<8192 || memcmp(b,"Sony PS2 Memory Card Format ",28)) return err(e,cap,"Not a formatted PS2 memory card image");
    /* page 512 bytes, 2 pages per cluster, then the card's cluster count; every supported card is a whole number of 8 MiB */
    uint32_t clusters=rd(b+48);
    if(b[40]!=0 || b[41]!=2 || b[42]!=2 || b[43]!=0) return err(e,cap,"Invalid PS2 memory-card geometry");
    if(!clusters || clusters>MAX_CLUSTERS || clusters%8192) return err(e,cap,"Unsupported memory-card size (PS2 cards of 8, 16, 32 or 64 MiB)");
    size_t stride=n==(size_t)clusters*CLUSTER?512:n==(size_t)clusters*2*528?528:0;
    if(!stride) return err(e,cap,"The memory-card file size does not match the size its header declares (truncated or not a PS2 card image)");
    size_t pages=(size_t)clusters*2;
    c.clusters=clusters;
    c.raw=malloc((size_t)clusters*CLUSTER); if(!c.raw) return err(e,cap,"Out of memory");
    for(size_t i=0;i<pages;i++) memcpy(c.raw+i*512,b+i*stride,512);
    c.alloc=rd(c.raw+52); c.end=rd(c.raw+56); c.root=rd(c.raw+60);
    if(c.alloc>=clusters || c.end>clusters-c.alloc || !c.end) { err(e,cap,"Invalid memory-card allocation range"); goto done; }
    for(size_t i=0;i<32;i++) c.ifc[i]=rd(c.raw+80+i*4);
    size_t rootsize; unsigned char *root=chain(&c,c.root,&rootsize);
    if(!root) { err(e,cap,"Invalid root FAT chain"); goto done; }
    uint32_t roots=rd(root+4); if(roots>rootsize/512) { free(root); err(e,cap,"Invalid root directory length"); goto done; }
    rc=0;
    for(uint32_t i=0;i<roots;i++) {
        const unsigned char *d=root+(size_t)i*512;
        /* only live Persona 4 save directories: every other game's saves on the card are ignored, damaged or not */
        if((rd(d)&0x8020)!=0x8020 || memcmp(d+64,P4_GAME_SAVE_PREFIX,sizeof P4_GAME_SAVE_PREFIX-1)) continue;
        P4SaveArchive s={0}; size_t ds; unsigned char *dir=chain(&c,rd(d+16),&ds);
        if(!dir || rd(d+4)>ds/512 || rd(d+4)>P4SAVE_MAX_FILES+2 || !memchr(d+64,0,32)) { free(dir); rc=err(e,cap,"Invalid save directory FAT chain"); break; }
        memcpy(s.name,d+64,32); memcpy(s.created,d+8,8); memcpy(s.modified,d+24,8);
        size_t total=0;
        for(uint32_t j=0;j<rd(d+4);j++) {
            const unsigned char *p=dir+(size_t)j*512;
            if(!(rd(p)&0x8000) || p[64]=='.') continue;
            if((rd(p)&0x30)!=0x10 || s.count==P4SAVE_MAX_FILES) { rc=err(e,cap,"Invalid save file directory entry"); break; }
            P4SaveFile *f=&s.files[s.count++]; memcpy(f->name,p+64,32); memcpy(f->created,p+8,8); memcpy(f->modified,p+24,8); f->size=rd(p+4);
            if(f->size>P4SAVE_MAX_BYTES-total) { rc=err(e,cap,"Memory-card save exceeds 8 MiB"); break; }
            total+=f->size;
            size_t bytes=0; f->data=f->size?chain(&c,rd(p+16),&bytes):malloc(1);
            if(!f->data || f->size>bytes || f->size>P4SAVE_MAX_BYTES) { rc=err(e,cap,"Invalid save file FAT chain or size"); break; }
        }
        free(dir);
        if(!rc) rc=visit(&s,ctx);
        p4save_archive_free(&s); if(rc) break;
    }
    free(root);
done: if(rc) p4save_card_ecc_note(b,n,e,cap);
    free(c.raw); return rc;
}

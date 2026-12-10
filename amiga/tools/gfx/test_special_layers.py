#!/usr/bin/env python3
"""Host regression for the actual hw.c special-layer routines.

Emulates their A->D blitter registers (including descending overlap/chunking),
uses the portable equivalent of the existing 68000 tile-copy assembly, and
compares against independently rasterised complete frames. This does NOT
measure Amiga timing; run the emulator/perf overlay for that.

Usage: test_special_layers.py /path/to/build/data/tower.bin
Requires a host C compiler with AddressSanitizer/UBSan.
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
hw = (ROOT / "amiga/game/src/platform/hw.c").read_text()
routines = hw[hw.index("#define TB("):hw.index("void hwRebuildPristine(")]

prefix = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t UBYTE;
typedef uint16_t UWORD;
typedef int16_t WORD;
typedef uint32_t ULONG;
enum { WIDTH=384, HEIGHT=256, MARGIN=32, BPP=5, PLANE_ROW=48, STRIDE=240,
       GAME_W=320, GAME_H=240, USEA=0x800, USED=0x100 };
#define ROW(y) ((ULONG)(y)*STRIDE)
#define MROW(y) ((ULONG)(y)*PLANE_ROW)
#define PROF_T0() ((void)0)
#define PROF_ADD(n) ((void)0)
typedef struct { UBYTE *Planes[5]; } tBitMap;
typedef struct { UBYTE *data; } Asset;
static UBYTE storage[HEIGHT*STRIDE], page[HEIGHT*STRIDE], expected[HEIGHT*STRIDE];
static UBYTE mask[HEIGHT*PLANE_ROW], record[84];
static tBitMap pristine = {{storage}}, bitmap = {{page}}, *s_pristine=&pristine;
static struct { tBitMap *bm; } activePage={&bitmap}, *s_page=&activePage;
static UBYTE *s_tmask=mask;
static const UBYTE *s_record=record;
static Asset s_tower;
static UBYTE s_gen=1, s_warpType, s_warpColour, s_warpPhase, s_towerValid, s_frameActive=1;
static UWORD s_roomPal[16], s_towerRows, s_towerCamera, s_towerKey;
static const WORD *s_towerSource;
static struct {
    UWORD bltcon0,bltcon1,bltafwm,bltalwm,bltamod,bltdmod,bltsize;
    UBYTE *bltapt,*bltdpt;
} custom, *g_pCustom=&custom;
static UWORD be16(const UBYTE *p) { return p[0]*256+p[1]; }
static void addDirty(WORD x0,WORD y0,WORD x1,WORD y1) {
    assert(x0>=0 && y0>=0 && x1<=WIDTH && y1<=HEIGHT);
}
static void blitWait(void) {
    if(!custom.bltsize) return;
    assert(custom.bltcon0==(USEA|USED|0xf0));
    assert(custom.bltafwm==65535 && custom.bltalwm==65535);
    int step=custom.bltcon1 ? -2:2, w=custom.bltsize&63, h=custom.bltsize>>6;
    assert(w>0 && h>0 && h<1024);
    ptrdiff_t s=custom.bltapt-storage, d=custom.bltdpt-storage;
    for(int y=0;y<h;y++) {
        for(int x=0;x<w;x++,s+=step,d+=step) {
            assert(s>=0 && d>=0 && s+1<sizeof storage && d+1<sizeof storage);
            UBYTE a=storage[s], b=storage[s+1];
            storage[d]=a; storage[d+1]=b;
        }
        s+=step<0 ? -custom.bltamod : custom.bltamod;
        d+=step<0 ? -custom.bltdmod : custom.bltdmod;
    }
    custom.bltsize=0;
}
static void clearBitmapRect(tBitMap *bm,UWORD x0,UWORD x1,UWORD y0,UWORD y1) {
    blitWait();
    for(int y=y0;y<y1;y++) for(int p=0;p<5;p++)
        memset(bm->Planes[0]+ROW(y)+p*PLANE_ROW+x0*2,0,(x1-x0+1)*2);
}
'''

tests = r'''
static void reference(const WORD *map,int rows,int camera) {
    memset(expected,0,sizeof expected);
    for(int y=0;y<GAME_H;y++) for(int x=0;x<GAME_W;x++) {
        int tile=map[((camera+y)/8%rows)*40+x/8];
        if(tile<=0 || tile>=30) continue;
        const UBYTE *t=s_tower.data+968+tile*40;
        for(int p=0;p<4;p++) if(t[p*8+((camera+y)&7)]&(128>>(x&7)))
            expected[ROW(y+8)+p*PLANE_ROW+(x+MARGIN)/8]|=128>>(x&7);
    }
}
static uint32_t rng=12345;
static unsigned random16(void) { rng=rng*1664525u+1013904223u; return rng>>16; }
int main(int argc,char **argv) {
    assert(argc==2);
    FILE *f=fopen(argv[1],"rb"); assert(f);
    UBYTE asset[2168]; assert(fread(asset,1,sizeof asset,f)==sizeof asset); fclose(f);
    s_tower.data=asset;
    WORD cells[700*40];
    for(int i=0;i<700*40;i++) cells[i]=random16()%32; /* includes missing/out-of-range tiles */
    int checks=0;
    for(int mini=0;mini<2;mini++) {
        int rows=mini ? 100:700, camera=0, key=mini;
        for(int n=0;n<800;n++) {
            int delta=(int)(random16()%479)-239;
            if(n<32) delta=n%2 ? -1:2; /* partial rows, both scroll directions */
            camera+=delta;
            if(camera<0) camera=0;
            if(camera>=rows*8) camera=rows*8-1; /* map wrap at lower edge */
            if(n%31==0) camera=random16()%(rows*8); /* full redraw / camera jumps */
            if(n%53==0) { cells[random16()%(rows*40)]=random16()%30; ++key; }
            hwTowerMap(cells,rows,camera,n%30,key);
            blitWait();
            reference(cells,rows,camera);
            assert(!memcmp(expected,storage,sizeof storage));
            for(int i=0;i<16;i++) assert(s_roomPal[i]==be16(asset+8+(n%30)*32+i*2));
            ++checks;
        }
    }
    for(int type=3;type<=5;type++) {
        memset(storage,0,sizeof storage);
        memset(expected,0,sizeof expected);
        memset(mask,0,sizeof mask);
        for(int y=0;y<240;y++) for(int x=0;x<320;x++) {
            int b=(x+MARGIN)/8, bit=128>>(x&7);
            int opaque=(random16()&3)==0;
            if(opaque) {
                mask[MROW(y+8)+b]|=bit;
                storage[ROW(y+8)+b]|=bit;
                storage[ROW(y+8)+2*PLANE_ROW+b]|=bit;
            }
            int ax=x<160 ? 159-x:x-160, ay=y<120 ? 119-y:y-120;
            int band=type==3 ? x/4 : type==4 ? y/4 : (ax>ay ? ax:ay)/8;
            int pen=opaque ? 5 : 12+(band&3);
            for(int p=0;p<5;p++) if(pen&(1<<p)) expected[ROW(y+8)+p*PLANE_ROW+b]|=bit;
        }
        hwWarpConfig(type,0,0);
        bakeWarp();
        assert(!memcmp(expected,storage,sizeof storage));
    }
    record[11]=12;
    assert(hwWarpConfig(3,0,0) && !s_warpType); /* palette-heavy room: never steal a tile pen */
    for(int top=0;top<=8;top++) for(int bottom=0;bottom<=8;bottom++) {
        memset(page,0x55,sizeof page);
        memcpy(expected,page,sizeof page);
        int ys[2]={-8+top,230-bottom}, heights[2]={8,bottom}, ids[2]={9,8};
        for(int k=0;k<2;k++) for(int y=0;y<heights[k];y++) {
            int dy=ys[k]+y;
            if(dy<0 || dy>=240) continue;
            const UBYTE *t=asset+968+ids[k]*40;
            for(int x=0;x<320;x++) if(t[32+y]&(128>>(x&7))) {
                for(int p=0;p<5;p++) {
                    UBYTE *dst=expected+ROW(dy+8)+p*PLANE_ROW+(x+MARGIN)/8;
                    int bit=128>>(x&7);
                    if(p<4 && (t[p*8+y]&bit)) *dst|=bit; else *dst&=~bit;
                }
            }
        }
        hwTowerSpikes(top,bottom);
        assert(!memcmp(expected,page,sizeof page));
    }
    printf("PASS: %d tower scrolls/jumps/colour changes, both map heights; warp opacity/pens; 81 spike clips\n",checks);
}
'''

with tempfile.TemporaryDirectory(prefix="vvv-special-", dir="/tmp/opencode") as tmp:
    source, exe = Path(tmp) / "test.c", Path(tmp) / "test"
    source.write_text("#include <stddef.h>\n" + prefix + routines + tests)
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O1", "-g",
                    "-fsanitize=address,undefined", str(source), "-o", str(exe)], check=True)
    subprocess.run([str(exe), str(Path(sys.argv[1]).resolve())], check=True)

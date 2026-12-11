#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run the real dashboard LRU with a large virtual library and GPU budget."""
from pathlib import Path
import subprocess,sys
root=Path(__file__).resolve().parents[2]
s=(root/'src/ui/ui.c').read_text()
a=s.index('typedef struct { char key[112];');b=s.index('// An independent, bounded CPU cache',a)
code=r"""
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef struct { unsigned id; int w,h; } utex;
struct pin_image { const uint32_t *pixels; int w,h; };
static long frame_no,now_ms;static int serial,live,checks;
static void ugfx_tex_free(utex*t){if(t->id){live--;t->id=0;}}
static int ugfx_tex_argb(utex*t,const uint32_t*p,int w,int h,int stride,float round,int max){(void)p;(void)stride;(void)round;(void)max;t->id=++serial;t->w=w;t->h=h;live++;return 0;}
"""+s[a:b]+r"""
static void check(int ok,const char*why){checks++;if(!ok){fprintf(stderr,"FAIL %s\n",why);exit(1);}}
int main(void){
 uint32_t pixel=0;struct pin_image im={&pixel,1280,720};
 check(tc_image_bytes(1280,720,512)<2*1024*1024,"thumbnail estimate is bounded");
 check(tc_image_bytes(1280,720,1024)>tc_image_bytes(1280,720,512),"full mip chain participates in budget");
 for(int i=0;i<1000;i++){
  frame_no++;now_ms+=16;char key[32];snprintf(key,sizeof key,"g3:fixture-%d",i);
  tce_t*e=tc_add(key,im,0,512,0);check(e&&tc_slot(key)==e,"new scrolling card loads after many evictions");
  size_t used=0;for(int j=0;j<TCN;j++)used+=tc[j].bytes;
  check(used<=TC_BYTES,"large library never exceeds texture budget");
 }
 frame_no++;tce_t*visible=tc_slot("g3:fixture-999");unsigned id=visible->t.id;
 check(!tc_reserve(TC_BYTES),"cannot evict artwork used in current frame");
 check(visible->t.id==id,"visible texture remains valid for deferred GPU draw");
 frame_no++;check(tc_reserve(TC_BYTES),"old artwork can be reclaimed on following frame");
 check(live==0,"eviction releases textures");
 tce_t*e=tc_add("f2:test",im,0,512,512*1024);check(e&&e->bytes>=512*1024,"wordmark halo counts toward budget");
 e->halo.id=++serial;live++;tc_drop_prefix('f');check(live==0&&e->bytes==0,"invalidation frees logo and halo together");
 check(!tc_reserve(TC_BYTES+1),"oversized request rejected safely");
 printf("Artwork budget: %d checks passed (1000 cards)\n",checks);return 0;
}
"""
out=root/'build/host-art-budget';out.mkdir(parents=True,exist_ok=True)
c=out/'test.c';c.write_text(code);exe=out/('test.exe' if sys.platform=='win32' else 'test')
subprocess.run(['clang','-std=c11','-Wall','-Wextra',str(c),'-o',str(exe)],check=True)
subprocess.run([str(exe)],check=True)

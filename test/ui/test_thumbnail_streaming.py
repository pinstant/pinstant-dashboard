#!/usr/bin/env python3
"""Exercise production resampling, prepared cache, and GPU eviction."""
from pathlib import Path
import subprocess,sys
root=Path(__file__).resolve().parents[2]
ui=(root/'src/ui/ui.c').read_text()
gfx=(root/'src/ui/ui_gfx.c').read_text()
def block(s,a,b):return s[s.index(a):s.index(b,s.index(a))]
prefix=r"""
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
typedef struct { unsigned id; int w,h; } utex;
struct pin_image { const uint32_t *pixels; int w,h; };
static long frame_no,now_ms; static int serial,uploads,checks;
static void ugfx_tex_free(utex*t){t->id=0;}
static int ugfx_tex_argb(utex*t,const uint32_t*p,int w,int h,int stride,float round,int max)
{(void)p;(void)stride;(void)round;(void)max;t->id=++serial;t->w=w;t->h=h;return 0;}
static int ugfx_tex_prepared(utex*t,const uint32_t*p,int tw,int th,int w,int h,int mips)
{(void)p;(void)tw;(void)th;(void)mips;uploads++;t->id=++serial;t->w=w;t->h=h;return 0;}
"""
code=prefix+block(gfx,'static int pot_floor(','// Upload level 0')+block(gfx,'uint32_t *ugfx_prepare_thumb(','int ugfx_tex_prepared(')
code+=block(ui,'typedef struct { char key[112];','// Game art (PLATFORM_PLAN')
code+=r"""
static void check(int ok,const char*why){checks++;if(!ok){fprintf(stderr,"FAIL: %s\n",why);exit(1);}}
int main(void){
 int w=600,h=900,tw,th;uint32_t *pixels=malloc((size_t)w*h*4);
 for(int i=0;i<w*h;i++)pixels[i]=0xffc08020;
 uint32_t *p=ugfx_prepare_thumb(pixels,w,h,w,20,512,&tw,&th);
 check(p && tw==256 && th==512,"portrait is fitted before POT sizing");
 check((p[(th/2)*tw+tw/2]>>24)==255 && (p[0]>>24)==0,"alpha and rounded corners");free(p);
 struct pin_image im={pixels,w,h};
 thumb_t *a=thumb_prepare("g4:cover:hash",im,.04f,512);
 check(a && a->tw==256 && a->th==512,"prepared base thumb");
 check(thumb_bytes==512*256*4,"prepared bytes");
 frame_no=1;tce_t *e=tc_add_thumb(a->key,a);
 check(e && uploads==1,"one upload from prepared pixels");
 check(tc_image_bytes(256,512,512)<tc_image_bytes(512,512,512),"smaller GPU reservation");
 frame_no++;check(tc_reserve(tc_bytes_limit),"GPU eviction");check(!tc_slot(a->key),"GPU entry gone");
 check(thumb_find("g4:cover:hash")==a,"CPU copy survives GPU eviction");
 check(tc_add_thumb(a->key,a) && uploads==2,"re-upload without preparing again");
 check(!thumb_find("g4:cover:new-hash"),"changed artwork cannot reuse stale data");
 frame_no++;thumb_bytes_limit=2u*512*256*4;
 check(thumb_prepare("g4:two",im,0,512)!=0,"another thumb");
 frame_no++;check(thumb_prepare("g4:three",im,0,512)!=0,"LRU can add a third");
 check(thumb_bytes<=thumb_bytes_limit && !thumb_find("g4:cover:hash"),"CPU cache bounded");
 for(int i=0;i<THUMB_N;i++)thumb_free(&thumbs[i]);
 check(!thumb_bytes,"prepared memory released");
 free(pixels);printf("Thumbnail streaming: %d checks passed\n",checks);return 0;
}
"""
out=root/'build/host-thumbnail-streaming';out.mkdir(parents=True,exist_ok=True)
c=out/'test.c';c.write_text(code);exe=out/('test.exe' if sys.platform=='win32' else 'test')
cmd=['clang','-std=c11','-O2',str(c),'-o',str(exe)]
if sys.platform!='win32':cmd+=['-lm']
subprocess.run(cmd,check=True);subprocess.run([str(exe)],check=True)

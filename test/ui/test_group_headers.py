#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise sticky-header geometry and the real pointer picker."""
from pathlib import Path
import subprocess, sys
root = Path(__file__).resolve().parents[2]
s = (root / 'src/ui/ui.c').read_text()
def section(a,b): return s[s.index(a):s.index(b,s.index(a))]
# Keep the test linked to production item registration and picking, including
# clipping. Keyboard navigation must still see items hidden by the header.
code = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui_group_header.h"
#include "ui_wordmark.h"
#define CONTENT_TOP 130
#define HINT_Y 1000
#define DLG_NONE 0
static int dlg, checks, nit, npit, focus, act, take_lr, cur_zone;
static int clip_stack[4][4], nclip;
"""
code += section('typedef struct { int id; float x, y, w, h, r;', 'static int nit, npit;')

code += section('static int item(', 'static const item_t *find_item')
code += section('static int hit_item(', 'static int zone_of')
code += r"""
static void check(int ok, const char *why) { checks++; if(!ok){fprintf(stderr,"FAIL: %s\n",why);exit(1);} }
int main(void) {
 check(ui_group_header_y(304,1500,130,104)==304,"header stays in natural position before scrolling");
 check(ui_group_header_y(-200,900,130,104)==130,"long group pins below navigation");
 check(ui_group_header_y(-500,200,130,104)==96,"following group pushes previous header away");
 check(ui_group_header_y(-800,80,130,104)==-24,"departed group does not cover next group");
 for(int row=0;row<8;row++) {
   float child=408+350*row;
   float scroll=ui_group_focus_top(child,104)-130-40;
   float header=ui_group_header_y(304-scroll,3240-scroll,130,104);
   check(header>=130,"focused child keeps complete header onscreen");
   check(child-scroll>=header+104,"focused child clears floating header");
 }
 nclip=1;clip_stack[0][0]=0;clip_stack[0][1]=234;clip_stack[0][2]=1920;clip_stack[0][3]=846;
 cur_zone=1;item(1200,80,180,400,230,12); item_capacity(&pit,&pit_cap,nit); memcpy(pit,it,sizeof *it * nit);npit=nit;
 check(npit==1,"clipped child retained for directional navigation");
 check(hit_item(100,210)==0,"floating header blocks click-through");
 check(hit_item(100,234)==1200,"visible child accepts clicks at clip edge");
 check(hit_item(100,409)==1200,"visible bottom accepts clicks");
 check(hit_item(100,410)==0,"outside item rejected");
 uint32_t original[25], copy[25];
 for(int i=0;i<25;i++) original[i]=0xFF123456u;
 memcpy(copy,original,sizeof copy);int hw=0,hh=0;
 uint32_t *halo=ui_wordmark_halo(original,5,5,&hw,&hh);
 check(halo && hw==21 && hh==21,"halo padded beyond source edges");
 check(!memcmp(copy,original,sizeof copy),"original wordmark RGB and alpha unchanged");
 check((halo[10*hw+10] & 0xFFFFFFu)==0xFFFFFFu && (halo[10*hw+10]>>24)>128,"centre remains a tintable white silhouette");
 check((halo[8*hw+4]>>24)>0 && (halo[8*hw+4]>>24)<255,"Gaussian extends softly beyond original edge");
 check((halo[0]>>24)==0,"outer padding stays transparent");free(halo);
 memset(original,0,sizeof original);halo=ui_wordmark_halo(original,5,5,&hw,&hh);
 int transparent=1;for(int i=0;i<hw*hh;i++)if(halo[i]>>24)transparent=0;
 check(transparent,"transparent source cannot produce a rectangular shadow");free(halo);
 check(!ui_wordmark_halo(original,0,5,&hw,&hh),"invalid dimensions rejected");
 printf("Grouped headers and wordmark halos: %d checks passed\n",checks);return 0;
}
"""
out=root/'build/host-group-headers';out.mkdir(parents=True,exist_ok=True)
c=out/'test.c';c.write_text(code);exe=out/('test.exe' if sys.platform=='win32' else 'test')
subprocess.run(['clang','-std=c11','-Wall','-Wextra','-I'+str(root/'src/ui'),str(c),'-o',str(exe)],check=True)
subprocess.run([str(exe)],check=True)

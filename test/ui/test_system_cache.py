#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Regression-check real dashboard registry caching beyond eight systems."""
from pathlib import Path
import subprocess,sys,os
root=Path(__file__).resolve().parents[2];s=(root/'src/ui/ui.c').read_text()
def part(a,b):return s[s.index(a):s.index(b,s.index(a))]
globals_=part('static struct pin_format_info *fmts;', 'static char (*gtags)')
functions=part('static int find_system(', '// tag t is in')+part('static void refresh_system_cache(', 'static void tc_drop_prefix(char p);')
prefix=r"""
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "ui_shell_contract.h"
static int count,skip=-1,fail_at,alloc_calls,live,checks;
int pin_shell_format_count(void){return count;}
int pin_shell_system_count(void){return count;}
int pin_shell_format_get(int i,struct pin_format_info*out){if(i==skip)return -1;snprintf(out->format,sizeof out->format,"system%d",i);return 0;}
int pin_shell_system_get(int i,struct pin_system_info*out){if(i==skip)return -1;snprintf(out->format,sizeof out->format,"system%d",i);return 0;}
static void*alloc_(size_t n,size_t z){if(++alloc_calls==fail_at)return 0;void*p=calloc(n,z);if(p)live++;return p;}
static void free_(void*p){if(p)live--;free(p);}
static void check(int ok,const char*msg){checks++;if(!ok){fprintf(stderr,"FAILED %s\n",msg);exit(1);}}
#define calloc alloc_
#define free free_
"""
tests=r"""
int main(void){
 int sizes[]={0,1,8,9,14,80};
 for(unsigned c=0;c<sizeof sizes/sizeof sizes[0];c++){
  count=sizes[c];alloc_calls=0;refresh_system_cache();check(nsys==count&&nfmts==count,"all registry entries retained");
  check(live==(count?3:0),"refresh replaces previous allocations");
  for(int i=0;i<count;i++){char id[33];snprintf(id,sizeof id,"system%d",i);int slot=find_system(id);check(slot>=0,"wordmark lookup succeeds past eighth system");check(system_slots[slot]==i,"SDK artwork index preserved");}
 }
 count=14;skip=3;alloc_calls=0;refresh_system_cache();check(nsys==13&&nfmts==13,"failed reads skipped");
 for(int i=0;i<count;i++){char id[33];snprintf(id,sizeof id,"system%d",i);int slot=find_system(id);if(i==skip)check(slot==-1,"missing metadata not exposed");else check(slot>=0&&system_slots[slot]==i,"skipped read cannot shift SDK artwork index");}
 skip=-1;
 for(int f=1;f<=3;f++){
  fail_at=f;alloc_calls=0;refresh_system_cache();
  check(f==1?(nfmts==0&&nsys==14):(nfmts==14&&nsys==0),"allocation failure leaves safe independent caches");
  check(live==(f==1?2:1),"partial allocations and previous buffers released");
 }
 fail_at=0;count=2;alloc_calls=0;refresh_system_cache();check(nsys==2&&nfmts==2,"cache recovers after allocation failure");
 count=0;refresh_system_cache();check(live==0&&nsys==0&&nfmts==0,"empty registry releases all buffers");
 printf("Dashboard system cache: %d checks passed (0, 1, 8, 9, 14, 80 systems)\n",checks);return 0;
}
"""
out=root/'build/host-system-cache';out.mkdir(parents=True,exist_ok=True);c=out/'test.c';c.write_text(prefix+globals_+functions+tests);exe=out/('test.exe' if sys.platform=='win32' else 'test')
subprocess.run(['clang','-std=c11','-Wall','-Wextra','-I'+str(root/'src/ui'),'-I'+str(Path(os.environ.get('PINSTANT_SDK',str(root.parent/'sdk')))/'include'),str(c),'-o',str(exe)],check=True)
subprocess.run([str(exe)],check=True)

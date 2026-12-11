"""Actual UI preference/status helpers: default, persistence, rollback, bounds."""
from pathlib import Path
import os,subprocess,tempfile
ROOT=Path(__file__).resolve().parents[2]
s=(ROOT/'src/ui/ui.c').read_text();a=s.index('int (*ui_store_read)');b=s.index('static void snd(',a)
pre=r"""
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include "ui.h"
static int applied=-1,set_calls,status_calls,failed,active,progress,nonterminated;
static const char *fixture;
static char saved[512];
static void pin_shell_ui_sound_level(int v){(void)v;}
static void set_enabled(int on){applied=on;set_calls++;}
static int status(char *text,int cap,int *pct){assert(set_calls>0);status_calls++;*pct=progress;if(nonterminated)memset(text,'X',cap);else snprintf(text,cap,"Updating test game");return active;}
static int read_pref(const char *name,char *out,int cap){assert(!strcmp(name,"dashboard.json"));if(!fixture)return -1;int n=(int)strlen(fixture);if(n>cap)n=cap;memcpy(out,fixture,n);return n;}
static int write_pref(const char *name,const char *text,int n){assert(!strcmp(name,"dashboard.json"));if(failed)return -1;assert(n>0&&n<(int)sizeof saved);memcpy(saved,text,n);saved[n]=0;return 0;}
static const struct ui_auto_games_api bridge={set_enabled,status};
"""
post=r"""
int main(void){
 ui_auto_games=&bridge;ui_store_read=read_pref;ui_store_write=write_pref;
 fixture=0;prefs_load();assert(auto_games_on==1&&applied==1);auto_games_poll();assert(status_calls==1);
 fixture="{\"sounds\":0,\"cloud_auto\":0}";auto_games_on=0;prefs_load();assert(auto_games_on==1&&applied==1);
 fixture="{\"auto_update_games\":0}";prefs_load();assert(!auto_games_on&&!applied);
 fixture="{\"auto_update_games\" : true}";prefs_load();assert(auto_games_on&&applied);
 fixture="{\"auto_update_games\": false}";prefs_load();assert(!auto_games_on&&!applied);
 fixture="{\"auto_update_games\": invalid}";prefs_load();assert(auto_games_on&&applied);
 assert(!auto_games_set(0)&&!applied&&strstr(saved,"\"auto_update_games\": 0"));
 int calls=set_calls;failed=1;assert(auto_games_set(1)<0&&!auto_games_on&&!applied&&set_calls==calls&&auto_games_save_error);
 assert(strstr(saved,"\"auto_update_games\": 0"));failed=0;assert(!auto_games_set(1)&&applied&&!auto_games_save_error);
 fixture=saved;prefs_load();assert(auto_games_on==1&&applied==1);prefs_save();
 ui_store_write=0;calls=set_calls;assert(auto_games_set(0)<0&&auto_games_on==1&&set_calls==calls);
 active=1;progress=4000;nonterminated=1;auto_games_poll();assert(auto_games_working&&auto_games_progress==1000&&auto_games_text[95]==0);
 progress=-42;auto_games_poll();assert(auto_games_progress==-1);
 active=0;auto_games_poll();assert(!auto_games_working&&!auto_games_text[0]);
 ui_auto_games=0;prefs_load();auto_games_poll();assert(!auto_games_working);ui_store_read=0;prefs_load();assert(auto_games_on==1);
 ui_store_read=read_pref;ui_store_write=write_pref;
 fixture="{\"sounds\":0,\"sound_volume\":40,\"game_covers\" : true}";prefs_load();assert(games_covers==1);
 prefs_save();assert(strstr(saved,"\"game_covers\": 1")&&strstr(saved,"\"sound_volume\": 40"));
 games_covers=0;fixture=saved;prefs_load();assert(games_covers==1); // simulated new dashboard, same storage
 games_covers=0;prefs_save();assert(strstr(saved,"\"game_covers\": 0"));
 fixture=saved;games_covers=1;prefs_load();assert(games_covers==0);
 fixture="{\"auto_update_games\":1}";games_covers=1;prefs_load();assert(games_covers==0);
 fixture="{\"game_covers\":invalid}";prefs_load();assert(games_covers==0);
 fixture=0;games_covers=1;prefs_load();assert(games_covers==0);
 puts("auto games UI: default/old/boolean prefs, persisted policy-before-poll, failed save rollback, null hooks and bounded status passed");
}
"""
with tempfile.TemporaryDirectory(prefix='auto-games-prefs-') as d:
 p=Path(d)/'test.c';exe=Path(d)/'test';p.write_text(pre+s[a:b]+post)
 flags=os.environ.get('SANITIZE','').split()
 subprocess.run([os.environ.get('CC','clang'),'-std=c11','-Wall','-Wextra','-Werror','-O1',*flags,'-I'+str(ROOT/'src/ui'),str(p),'-o',str(exe)],check=True)
 subprocess.run([str(exe)],check=True)

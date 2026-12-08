#include "handoff_config.h"
#include <assert.h>
#include <stdio.h>
int main(int argc,char **argv){
 struct hs_options o;
 if(argc>1)return hs_options_parse(argc,argv,&o)?2:0;
 char *defaults[]={"hs","--pci-line","--mount"};
 assert(!hs_options_parse(3,defaults,&o)&&!o.split&&!o.watch_config&&!strcmp(o.tag,"f0test")&&!strcmp(o.mountpoint,"/mnt/host"));
 char *custom[]={"hs","--tag","dev-inputs","--mountpoint","/mnt/dev-inputs","--mount","--pci-line"};
 assert(!hs_options_parse(7,custom,&o)&&!strcmp(o.tag,"dev-inputs"));
 char *split[]={"hs","--mount-split","--mountpoint","/mnt/split"};
 assert(!hs_options_parse(4,split,&o)&&o.mount&&o.split&&!o.supervised);
 char *supervised[]={"hs","--mount-split-supervised","--mountpoint","/mnt/split"};
 assert(!hs_options_parse(4,supervised,&o)&&o.mount&&o.split&&o.supervised);
 char *barrier[]={"hs","--mount-split-supervised","--idle-barrier","--idle-barrier"};
 assert(!hs_options_parse(3,barrier,&o)&&o.idle_barrier);
 assert(hs_options_parse(4,barrier,&o));
 char *default_barrier[]={"hs","--mount","--idle-barrier"};
 assert(hs_options_parse(3,default_barrier,&o));
 char *two_split[]={"hs","--mount-split-supervised","--mount-split"};
 assert(hs_options_parse(3,two_split,&o));
 char *conflict[]={"hs","--mount-split","--mount-drop"};
 assert(hs_options_parse(3,conflict,&o));
 char *watch[]={"hs","--watch-config","--mount-stable-worker","--watch-config"};
 assert(!hs_options_parse(3,watch,&o)&&o.watch_config&&o.stable_worker);
 assert(hs_options_parse(4,watch,&o));
 assert(hs_options_parse(2,watch,&o));
 watch[2]="--mount";
 assert(!hs_options_parse(3,watch,&o)&&o.watch_config&&!o.split);
 watch[2]="--mount-split";
 assert(hs_options_parse(3,watch,&o));
 watch[2]="--mount-drop";
 assert(hs_options_parse(3,watch,&o));
 assert(!hs_tag_valid(""));assert(!hs_tag_valid("a/b"));assert(!hs_tag_valid(".."));
 assert(!hs_mountpoint_valid("/mnt/a/../b"));assert(!hs_mountpoint_valid("/mnt/a/"));assert(!hs_mountpoint_valid("/etc/passwd"));
 puts("HANDOFF_CONFIG_PASS HOST_ONLY");return 0;
}

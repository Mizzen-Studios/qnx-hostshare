/* Host-built QNX client: read the readonly BOOT mount; no writes/restarts. */
#include <stdio.h>
#include <string.h>
int main(int argc,char **argv){
 unsigned char data[256];size_t n;FILE *f;
 int raw=argc==3 && strcmp(argv[1],"--raw")==0;
 if(!raw && argc!=2)return 2;
 f=fopen(argv[raw?2:1],"rb");if(!f)return 3;
 if(!raw && puts("HOSTSHARE_DEVLOOP_BEGIN")==EOF){fclose(f);return 4;}
 while((n=fread(data,1,sizeof data,f))!=0){if(fwrite(data,1,n,stdout)!=n){fclose(f);return 4;}}
 if(ferror(f)){fclose(f);return 5;}fclose(f);
 if((!raw && puts("HOSTSHARE_DEVLOOP_END")==EOF) || fflush(stdout)==EOF)return 4;
 return 0;
}

#ifndef __QNXNTO__
#define _POSIX_C_SOURCE 200809L
#endif
/* POSIX cksum (CRC + length), reads only through the normal filesystem API. */
#include <stdio.h>
#include <stdint.h>
#include <inttypes.h>
static uint32_t step(uint32_t crc,unsigned char b){crc^=(uint32_t)b<<24;for(int i=0;i<8;i++)crc=(crc<<1)^((crc&0x80000000u)?0x04c11db7u:0);return crc;}
int mount_checksum(const char *path){
 FILE *f=fopen(path,"rb");if(!f){perror(path);return 1;}
 unsigned char b[4096];size_t n;uint32_t crc=0;uint64_t size=0;
 while((n=fread(b,1,sizeof b,f))){for(size_t i=0;i<n;i++)crc=step(crc,b[i]);size+=n;}
 if(ferror(f)){perror("fread");fclose(f);return 1;}fclose(f);
 for(uint64_t nsize=size;nsize;nsize>>=8)crc=step(crc,(unsigned char)nsize);
 printf("HOSTSHARE CHECKSUM %" PRIu32 " %" PRIu64 " %s\n",~crc,size,path);return 0;
}
#ifdef CHECKSUM_STANDALONE
int main(int argc,char **argv){return argc==2?mount_checksum(argv[1]):2;}
#endif

/* Observe actual POSIX read result after server death; never translate errno. */
#if !defined(CHECKSUM_STANDALONE) && !defined(SAME_FD_STANDALONE) && !defined(CONFIG_RELOAD_STANDALONE)
#include <sys/neutrino.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
int mount_read_once(const char *path){
 setvbuf(stdout,NULL,_IONBF,0);
 int fd=open(path,O_RDONLY);if(fd<0){printf("HOSTSHARE READ_ONCE OPEN_FAIL errno=%d\n",errno);return 2;}
 unsigned char b[4096];uint64_t timeout=UINT64_C(10000000000);
 puts("HOSTSHARE READ_ONCE CALL_BEGIN");
 struct timespec before,after;clock_gettime(CLOCK_MONOTONIC,&before);
 if(TimerTimeout(CLOCK_MONOTONIC,_NTO_TIMEOUT_SEND|_NTO_TIMEOUT_REPLY,NULL,&timeout,NULL)<0){perror("read deadline");close(fd);return 2;}
 errno=0;
 ssize_t n=read(fd,b,sizeof b);int saved=errno;clock_gettime(CLOCK_MONOTONIC,&after);
 double elapsed=(double)(after.tv_sec-before.tv_sec)+(after.tv_nsec-before.tv_nsec)/1e9;
 printf("HOSTSHARE READ_ONCE RESULT n=%lld errno=%d EIO=%d elapsed_seconds=%.6f\n",(long long)n,saved,EIO,elapsed);
 close(fd);return n==-1&&saved==EIO?0:3;
}
#endif

#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <sys/stat.h>

static uint32_t finish_crc(uint32_t crc, uint64_t size) {
  for (; size; size >>= 8)
    crc = step(crc, (unsigned char)size);
  return ~crc;
}

static int read_until(int fd, uint64_t *offset, uint64_t limit, uint32_t *crc) {
  unsigned char buf[4096];
  while (*offset < limit) {
    size_t count = limit - *offset < sizeof buf ? (size_t)(limit - *offset) : sizeof buf;
    ssize_t n = read(fd, buf, count);
    if (n <= 0)
      return -1;
    for (ssize_t i = 0; i < n; ++i)
      *crc = step(*crc, buf[i]);
    *offset += (size_t)n;
  }
  return 0;
}

static int wait_grant(const char *grant) {
  struct timespec start, now;
  const struct timespec interval = {0, 20000000};
  if (clock_gettime(CLOCK_MONOTONIC, &start))
    return -1;
  do {
    struct stat st;
    if (lstat(grant, &st) == 0)
      return S_ISREG(st.st_mode) && !st.st_size ? 0 : -1;
    if (errno != ENOENT)
      return -1;
    nanosleep(&interval, NULL);
  } while (!clock_gettime(CLOCK_MONOTONIC, &now) && now.tv_sec - start.tv_sec < 45);
  return -1;
}

int mount_same_fd(const char *path, const char *grant) {
  const uint64_t boundary = 524293, total = 1048576;
  uint64_t offset = 0;
  uint32_t crc = 0;
  struct stat st;
  setvbuf(stdout, NULL, _IONBF, 0);
  /* A stale grant must never let the reader bypass the boundary. */
  if (lstat(grant, &st) == 0 || errno != ENOENT)
    return 1;
  int fd = open(path, O_RDONLY);
  if (fd < 0)
    return 1;
  int rc = 1;
  unsigned char eof;
  if (read_until(fd, &offset, boundary, &crc) ||
      lseek(fd, 0, SEEK_CUR) != (off_t)boundary)
    goto done;
  printf("HOSTSHARE SAME_FD PARK pid=%ld fd=%d offset=%" PRIu64 " crc=%" PRIu32 "\n",
         (long)getpid(), fd, offset, finish_crc(crc, offset));
  if (wait_grant(grant) || lseek(fd, 0, SEEK_CUR) != (off_t)boundary ||
      read_until(fd, &offset, total, &crc) || read(fd, &eof, 1) != 0 ||
      lseek(fd, 0, SEEK_CUR) != (off_t)total)
    goto done;
  printf("HOSTSHARE SAME_FD DONE pid=%ld fd=%d start=%" PRIu64
         " offset=%" PRIu64 " crc=%" PRIu32 "\n",
         (long)getpid(), fd, boundary, offset, finish_crc(crc, offset));
  rc = 0;
done:
  if (close(fd))
    rc = 1;
  return rc;
}

#ifdef SAME_FD_STANDALONE
int main(int argc, char **argv) { return argc == 3 ? mount_same_fd(argv[1], argv[2]) : 2; }
#endif

#include <sys/select.h>

static int config_ready(int fd, unsigned seconds) {
  fd_set fds;
  FD_ZERO(&fds);
  FD_SET(fd, &fds);
  struct timeval timeout = {.tv_sec = seconds};
  int n = select(fd + 1, &fds, NULL, NULL, &timeout);
  return n < 0 ? -1 : !!(n && FD_ISSET(fd, &fds));
}

/* Reload from a separate descriptor after each notification. Small synthetic
 * config only; an oversized, failed or missing read cannot become a receipt. */
static int config_crc(const char *path, uint32_t *crc, uint64_t *size) {
  int fd = open(path, O_RDONLY);
  if (fd < 0)
    return -1;
  unsigned char buf[4096];
  *size = 0;
  *crc = 0;
  int rc = -1;
  for (;;) {
    ssize_t n = read(fd, buf, sizeof buf);
    if (n < 0 || *size + (size_t)n > 65536)
      break;
    if (!n) {
      *crc = finish_crc(*crc, *size);
      rc = 0;
      break;
    }
    for (ssize_t i = 0; i < n; ++i)
      *crc = step(*crc, buf[i]);
    *size += (size_t)n;
  }
  return close(fd) ? -1 : rc;
}

int mount_reload_config(const char *path) {
  int fd = open(path, O_RDONLY);
  if (fd < 0)
    return 1;
  int rc = 1;
  uint32_t crc;
  uint64_t size;
  setvbuf(stdout, NULL, _IONBF, 0);
  if (fd >= FD_SETSIZE || config_crc(path, &crc, &size))
    goto done;
  printf("HOSTSHARE F2 BASELINE crc=%" PRIu32 " bytes=%" PRIu64 "\n", crc, size);
  for (int i = 1; i <= 5; ++i) {
    unsigned char ignored;
    if (config_ready(fd, 30) != 1 || config_crc(path, &crc, &size) ||
        read(fd, &ignored, 1) < 0)
      goto done;
    printf("HOSTSHARE F2 RELOAD edit=%d crc=%" PRIu32 " bytes=%" PRIu64 "\n", i, crc, size);
  }
  if (config_ready(fd, 30) != 0)
    goto done;
  puts("HOSTSHARE F2 QUIET seconds=30");
  rc = 0;
done:
  return close(fd) ? 1 : rc;
}

#ifdef CONFIG_RELOAD_STANDALONE
int main(int argc, char **argv) { return argc == 2 ? mount_reload_config(argv[1]) : 2; }
#endif

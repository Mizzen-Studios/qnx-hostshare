/* Sole-waiter helper shared by the Linux model and QNX source. */
#ifndef HS_EXACT_CHILD_H
#define HS_EXACT_CHILD_H
#include <errno.h>
#include <sys/wait.h>

/* 1: expected child terminally reaped; 0: still live; -1: unproved.
 * Never call with a group/wildcard PID or with a previously reaped PID. */
static inline int hs_exact_child(pid_t expected, int flags, int *status) {
  if (expected <= 0) {
    errno = EINVAL;
    return -1;
  }
  pid_t got;
  do {
    got = waitpid(expected, status, flags);
  } while (got < 0 && errno == EINTR);
  if (!got)
    return 0;
  if (got < 0)
    return -1;
  if (got == expected && (WIFEXITED(*status) || WIFSIGNALED(*status)))
    return 1;
  errno = EPROTO;
  return -1;
}
#endif

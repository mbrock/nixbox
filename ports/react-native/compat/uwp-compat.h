// POSIX pieces upstream's QuickJS and runtime use, for the UCRT in a UWP app.
// Force-included into every C file; implemented in uwp-compat.c, which keeps
// <windows.h> out of QuickJS (its TRUE/FALSE enum clashes with the macros).
#pragma once
#ifdef _WIN32

#include <errno.h>
#include <malloc.h>  // _msize and alloca, which QuickJS includes only on Linux
#include <time.h>

typedef int clockid_t;
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
int clock_gettime(clockid_t clock, struct timespec *ts);

struct timeval {
  long tv_sec;
  long tv_usec;
};
int gettimeofday(struct timeval *tv, void *timezone);

// Same size and zero initializer as SRWLOCK and CONDITION_VARIABLE.
typedef struct { void *opaque; } pthread_mutex_t;
typedef struct { void *opaque; } pthread_cond_t;
#define PTHREAD_MUTEX_INITIALIZER {0}
int pthread_mutex_init(pthread_mutex_t *mutex, const void *attributes);
int pthread_mutex_lock(pthread_mutex_t *mutex);
int pthread_mutex_unlock(pthread_mutex_t *mutex);
int pthread_cond_init(pthread_cond_t *cond, const void *attributes);
int pthread_cond_destroy(pthread_cond_t *cond);
int pthread_cond_signal(pthread_cond_t *cond);
int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex);
int pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex, const struct timespec *deadline);

#endif

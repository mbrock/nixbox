// Lean, so winsock.h does not define a second struct timeval.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "uwp-compat.h"

// 100 ns intervals between 1601-01-01 and 1970-01-01.
#define UNIX_EPOCH_IN_FILETIME 116444736000000000LL

static long long unix_time_100ns(void) {
  FILETIME now;
  GetSystemTimePreciseAsFileTime(&now);
  return (((long long)now.dwHighDateTime << 32) | now.dwLowDateTime) - UNIX_EPOCH_IN_FILETIME;
}

int clock_gettime(clockid_t clock, struct timespec *ts) {
  if (clock == CLOCK_MONOTONIC) {
    LARGE_INTEGER counter, frequency;
    QueryPerformanceCounter(&counter);
    QueryPerformanceFrequency(&frequency);
    ts->tv_sec = (time_t)(counter.QuadPart / frequency.QuadPart);
    ts->tv_nsec = (long)(counter.QuadPart % frequency.QuadPart * 1000000000LL / frequency.QuadPart);
    return 0;
  }
  long long now = unix_time_100ns();
  ts->tv_sec = (time_t)(now / 10000000);
  ts->tv_nsec = (long)(now % 10000000 * 100);
  return 0;
}

int gettimeofday(struct timeval *tv, void *timezone) {
  long long now = unix_time_100ns();
  tv->tv_sec = (long)(now / 10000000);
  tv->tv_usec = (long)(now % 10000000 / 10);
  return 0;
}

int pthread_mutex_init(pthread_mutex_t *mutex, const void *attributes) {
  InitializeSRWLock((SRWLOCK *)mutex);
  return 0;
}

int pthread_mutex_lock(pthread_mutex_t *mutex) {
  AcquireSRWLockExclusive((SRWLOCK *)mutex);
  return 0;
}

int pthread_mutex_unlock(pthread_mutex_t *mutex) {
  ReleaseSRWLockExclusive((SRWLOCK *)mutex);
  return 0;
}

int pthread_cond_init(pthread_cond_t *cond, const void *attributes) {
  InitializeConditionVariable((CONDITION_VARIABLE *)cond);
  return 0;
}

int pthread_cond_destroy(pthread_cond_t *cond) {
  return 0;
}

int pthread_cond_signal(pthread_cond_t *cond) {
  WakeConditionVariable((CONDITION_VARIABLE *)cond);
  return 0;
}

int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex) {
  SleepConditionVariableSRW((CONDITION_VARIABLE *)cond, (SRWLOCK *)mutex, INFINITE, 0);
  return 0;
}

int pthread_cond_timedwait(pthread_cond_t *cond, pthread_mutex_t *mutex, const struct timespec *deadline) {
  long long remaining = ((long long)deadline->tv_sec * 10000000 + deadline->tv_nsec / 100 - unix_time_100ns()) / 10000;
  DWORD milliseconds = remaining > 0 ? (DWORD)remaining : 0;
  if (SleepConditionVariableSRW((CONDITION_VARIABLE *)cond, (SRWLOCK *)mutex, milliseconds, 0)) return 0;
  return GetLastError() == ERROR_TIMEOUT ? ETIMEDOUT : EINVAL;
}

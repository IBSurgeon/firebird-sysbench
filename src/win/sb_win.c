/*
   Copyright (C) 2026 sysbench contributors

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 2 of the License, or
   (at your option) any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program; if not, write to the Free Software
   Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
*/

/*
  Windows (MSVC) compatibility layer: POSIX threads, time, alarm(), random(),
  libgen and dlfcn functions on top of the Win32 API.

  See src/win/include/sb_win.h and src/win/include/pthread.h.
*/

#ifndef WIN32_LEAN_AND_MEAN
# define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <process.h>
#include <crtdbg.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sb_win.h"
#include "pthread.h"
#include "libgen.h"
#include "dlfcn.h"

/* This file needs the C runtime signal() */
#undef signal

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
# define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

_Static_assert(sizeof(pthread_mutex_t) == sizeof(SRWLOCK),
               "pthread_mutex_t must have the size of SRWLOCK");
_Static_assert(sizeof(pthread_cond_t) == sizeof(CONDITION_VARIABLE),
               "pthread_cond_t must have the size of CONDITION_VARIABLE");
_Static_assert(sizeof(pthread_once_t) == sizeof(INIT_ONCE),
               "pthread_once_t must have the size of INIT_ONCE");

/* --- Threads ------------------------------------------------------------- */

struct sb_win_thread
{
  HANDLE           handle;
  HANDLE           cancel_event;    /* manual-reset, set by pthread_cancel() */
  void             *(*start_routine)(void *);
  void             *arg;
  void             *retval;
  volatile LONG    cancelled;
  sb_win_cleanup_t *cleanup;        /* innermost cleanup handler */
};

/* Descriptor of the current thread; NULL for threads not created here */
static __declspec(thread) struct sb_win_thread *tls_self;

/* Waitable timer of the current thread, created on the first sleep */
static __declspec(thread) HANDLE tls_timer;

static void thread_release_tls(void)
{
  if (tls_timer != NULL)
  {
    CloseHandle(tls_timer);
    tls_timer = NULL;
  }
}

/* Run cleanup handlers and terminate the current thread */

static void thread_terminate(void *retval)
{
  struct sb_win_thread * const self = tls_self;

  if (self != NULL)
  {
    while (self->cleanup != NULL)
    {
      sb_win_cleanup_t * const cleanup = self->cleanup;

      self->cleanup = cleanup->prev;
      cleanup->routine(cleanup->arg);
    }

    self->retval = retval;
  }

  thread_release_tls();

  _endthreadex(0);
}

static unsigned __stdcall thread_trampoline(void *param)
{
  struct sb_win_thread * const self = param;

  tls_self = self;

  self->retval = self->start_routine(self->arg);

  thread_release_tls();

  return 0;
}

int pthread_attr_init(pthread_attr_t *attr)
{
  attr->stacksize = 0;

  return 0;
}

int pthread_attr_destroy(pthread_attr_t *attr)
{
  (void) attr; /* unused */

  return 0;
}

int pthread_attr_setstacksize(pthread_attr_t *attr, size_t stacksize)
{
  attr->stacksize = stacksize;

  return 0;
}

int pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                   void *(*start_routine)(void *), void *arg)
{
  const size_t stacksize = (attr != NULL) ? attr->stacksize : 0;
  struct sb_win_thread *t;
  uintptr_t handle;

  t = calloc(1, sizeof(*t));
  if (t == NULL)
    return errno = ENOMEM;

  t->start_routine = start_routine;
  t->arg = arg;

  t->cancel_event = CreateEventW(NULL, TRUE, FALSE, NULL);
  if (t->cancel_event == NULL)
  {
    free(t);
    return errno = EAGAIN;
  }

  /*
    The stack size is the reserved size, as with pthread_attr_setstacksize().
    Without the flag Windows would use it as the initially committed size.
  */
  handle = _beginthreadex(NULL, (unsigned) stacksize, thread_trampoline, t,
                          stacksize > 0 ? STACK_SIZE_PARAM_IS_A_RESERVATION : 0,
                          NULL);
  if (handle == 0)
  {
    const int err = (errno != 0) ? errno : EAGAIN;

    CloseHandle(t->cancel_event);
    free(t);

    return errno = err;
  }

  t->handle = (HANDLE) handle;
  *thread = t;

  return 0;
}

int pthread_join(pthread_t thread, void **retval)
{
  if (thread == NULL)
    return errno = ESRCH;

  if (WaitForSingleObject(thread->handle, INFINITE) != WAIT_OBJECT_0)
    return errno = EINVAL;

  if (retval != NULL)
    *retval = thread->retval;

  CloseHandle(thread->handle);
  CloseHandle(thread->cancel_event);
  free(thread);

  return 0;
}

int pthread_cancel(pthread_t thread)
{
  if (thread == NULL)
    return errno = ESRCH;

  InterlockedExchange(&thread->cancelled, 1);
  SetEvent(thread->cancel_event);

  return 0;
}

void pthread_testcancel(void)
{
  struct sb_win_thread * const self = tls_self;

  if (self != NULL && self->cancelled)
    thread_terminate(PTHREAD_CANCELED);
}

void pthread_exit(void *retval)
{
  thread_terminate(retval);
}

int pthread_yield(void)
{
  SwitchToThread();

  return 0;
}

int sched_yield(void)
{
  SwitchToThread();

  return 0;
}

void sb_win_cleanup_push(sb_win_cleanup_t *cleanup)
{
  struct sb_win_thread * const self = tls_self;

  if (self != NULL)
  {
    cleanup->prev = self->cleanup;
    self->cleanup = cleanup;
  }
}

void sb_win_cleanup_pop(int execute)
{
  struct sb_win_thread * const self = tls_self;

  if (self != NULL && self->cleanup != NULL)
  {
    sb_win_cleanup_t * const cleanup = self->cleanup;

    self->cleanup = cleanup->prev;

    if (execute)
      cleanup->routine(cleanup->arg);
  }
}

/* --- Mutexes ------------------------------------------------------------- */

int pthread_mutex_init(pthread_mutex_t *mutex, const void *attr)
{
  (void) attr; /* unused */

  InitializeSRWLock((PSRWLOCK) mutex);

  return 0;
}

int pthread_mutex_destroy(pthread_mutex_t *mutex)
{
  (void) mutex; /* SRW locks need no cleanup */

  return 0;
}

int pthread_mutex_lock(pthread_mutex_t *mutex)
{
  AcquireSRWLockExclusive((PSRWLOCK) mutex);

  return 0;
}

int pthread_mutex_trylock(pthread_mutex_t *mutex)
{
  return TryAcquireSRWLockExclusive((PSRWLOCK) mutex) ? 0 : EBUSY;
}

int pthread_mutex_unlock(pthread_mutex_t *mutex)
{
  ReleaseSRWLockExclusive((PSRWLOCK) mutex);

  return 0;
}

/* --- Condition variables -------------------------------------------------- */

int pthread_cond_init(pthread_cond_t *cond, const void *attr)
{
  (void) attr; /* unused */

  InitializeConditionVariable((PCONDITION_VARIABLE) cond);

  return 0;
}

int pthread_cond_destroy(pthread_cond_t *cond)
{
  (void) cond; /* condition variables need no cleanup */

  return 0;
}

int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex)
{
  if (!SleepConditionVariableSRW((PCONDITION_VARIABLE) cond, (PSRWLOCK) mutex,
                                 INFINITE, 0))
    return errno = EINVAL;

  return 0;
}

int pthread_cond_signal(pthread_cond_t *cond)
{
  WakeConditionVariable((PCONDITION_VARIABLE) cond);

  return 0;
}

int pthread_cond_broadcast(pthread_cond_t *cond)
{
  WakeAllConditionVariable((PCONDITION_VARIABLE) cond);

  return 0;
}

/* --- Read-write locks ----------------------------------------------------- */

int pthread_rwlock_init(pthread_rwlock_t *rwlock, const void *attr)
{
  (void) attr; /* unused */

  InitializeSRWLock((PSRWLOCK) &rwlock->p);
  rwlock->exclusive = 0;

  return 0;
}

int pthread_rwlock_destroy(pthread_rwlock_t *rwlock)
{
  (void) rwlock; /* SRW locks need no cleanup */

  return 0;
}

int pthread_rwlock_rdlock(pthread_rwlock_t *rwlock)
{
  AcquireSRWLockShared((PSRWLOCK) &rwlock->p);

  return 0;
}

int pthread_rwlock_wrlock(pthread_rwlock_t *rwlock)
{
  AcquireSRWLockExclusive((PSRWLOCK) &rwlock->p);

  /* Only the exclusive owner changes this flag, shared owners read 0 */
  rwlock->exclusive = 1;

  return 0;
}

int pthread_rwlock_unlock(pthread_rwlock_t *rwlock)
{
  if (rwlock->exclusive)
  {
    rwlock->exclusive = 0;
    ReleaseSRWLockExclusive((PSRWLOCK) &rwlock->p);
  }
  else
    ReleaseSRWLockShared((PSRWLOCK) &rwlock->p);

  return 0;
}

/* --- One-time initialization ---------------------------------------------- */

static BOOL CALLBACK once_trampoline(PINIT_ONCE once, PVOID param,
                                     PVOID *context)
{
  void (**init_routine)(void) = param;

  (void) once;    /* unused */
  (void) context; /* unused */

  (*init_routine)();

  return TRUE;
}

int pthread_once(pthread_once_t *once, void (*init_routine)(void))
{
  if (!InitOnceExecuteOnce((PINIT_ONCE) once, once_trampoline, &init_routine,
                           NULL))
    return errno = EINVAL;

  return 0;
}

/* --- Time ----------------------------------------------------------------- */

int clock_gettime(int clock_id, struct timespec *ts)
{
  if (clock_id == CLOCK_MONOTONIC)
  {
    /* The frequency is fixed at boot, so a racy initialization is safe */
    static LONGLONG frequency;
    LARGE_INTEGER   counter;

    if (frequency == 0)
    {
      LARGE_INTEGER f;

      QueryPerformanceFrequency(&f);
      frequency = f.QuadPart;
    }

    QueryPerformanceCounter(&counter);

    ts->tv_sec = counter.QuadPart / frequency;
    ts->tv_nsec = (long) ((counter.QuadPart % frequency) * 1000000000LL /
                          frequency);
  }
  else
  {
    /* 100 ns intervals between 1601-01-01 and 1970-01-01 */
    const ULONGLONG epoch_offset = 116444736000000000ULL;
    FILETIME        ft;
    ULARGE_INTEGER  now;

    GetSystemTimePreciseAsFileTime(&ft);
    now.LowPart = ft.dwLowDateTime;
    now.HighPart = ft.dwHighDateTime;
    now.QuadPart -= epoch_offset;

    ts->tv_sec = now.QuadPart / 10000000ULL;
    ts->tv_nsec = (long) (now.QuadPart % 10000000ULL) * 100;
  }

  return 0;
}

/* Return the waitable timer of the current thread, or NULL */

static HANDLE thread_timer(void)
{
  if (tls_timer == NULL)
  {
    tls_timer = CreateWaitableTimerExW(NULL, NULL,
                                       CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                       TIMER_ALL_ACCESS);
    /* High-resolution timers need Windows 10 1803 or newer */
    if (tls_timer == NULL)
      tls_timer = CreateWaitableTimerExW(NULL, NULL, 0, TIMER_ALL_ACCESS);
  }

  return tls_timer;
}

/* Sleep for a number of nanoseconds, or until the thread is cancelled */

static void sleep_ns(uint64_t ns)
{
  struct sb_win_thread * const self = tls_self;
  HANDLE        handles[2];
  DWORD         nhandles = 0;
  DWORD         timeout = (DWORD) (ns / 1000000);
  LARGE_INTEGER due;
  HANDLE        timer;

  pthread_testcancel();

  /* A negative due time is relative, in 100 ns units */
  due.QuadPart = -(LONGLONG) ((ns + 99) / 100);
  if (due.QuadPart == 0)
    due.QuadPart = -1;

  timer = thread_timer();

  if (timer != NULL && SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE))
  {
    handles[nhandles++] = timer;
    timeout = INFINITE;
  }

  if (self != NULL)
    handles[nhandles++] = self->cancel_event;

  /* Without a timer, wait with the millisecond resolution of the scheduler */
  if (nhandles > 0)
    WaitForMultipleObjects(nhandles, handles, FALSE, timeout);
  else
    Sleep(timeout);

  pthread_testcancel();
}

int nanosleep(const struct timespec *req, struct timespec *rem)
{
  if (req->tv_sec < 0 || req->tv_nsec < 0 || req->tv_nsec >= 1000000000L)
  {
    errno = EINVAL;
    return -1;
  }

  sleep_ns((uint64_t) req->tv_sec * 1000000000ULL + (uint64_t) req->tv_nsec);

  if (rem != NULL)
  {
    rem->tv_sec = 0;
    rem->tv_nsec = 0;
  }

  return 0;
}

int usleep(unsigned int usec)
{
  sleep_ns((uint64_t) usec * 1000ULL);

  return 0;
}

unsigned int sleep(unsigned int sec)
{
  sleep_ns((uint64_t) sec * 1000000000ULL);

  return 0;
}

/* --- alarm() and SIGALRM -------------------------------------------------- */

static SRWLOCK             alarm_lock = SRWLOCK_INIT;
static sb_win_sighandler_t alarm_handler;
static HANDLE              alarm_timer;
static uintptr_t           alarm_generation;

static VOID CALLBACK alarm_callback(PVOID param, BOOLEAN timer_fired)
{
  sb_win_sighandler_t handler = NULL;

  (void) timer_fired; /* unused */

  /* Do nothing if alarm() was called again after this timer was started */
  AcquireSRWLockExclusive(&alarm_lock);
  if ((uintptr_t) param == alarm_generation)
    handler = alarm_handler;
  ReleaseSRWLockExclusive(&alarm_lock);

  if (handler != NULL && handler != SIG_DFL && handler != SIG_IGN)
    handler(SIGALRM);
}

sb_win_sighandler_t sb_win_signal(int sig, sb_win_sighandler_t handler)
{
  sb_win_sighandler_t old;

  if (sig != SIGALRM)
    return signal(sig, handler);

  AcquireSRWLockExclusive(&alarm_lock);
  old = alarm_handler;
  alarm_handler = handler;
  ReleaseSRWLockExclusive(&alarm_lock);

  return (old != NULL) ? old : SIG_DFL;
}

unsigned int alarm(unsigned int seconds)
{
  const unsigned int max_seconds = 0xFFFFFFFEU / 1000;
  HANDLE             old_timer;

  if (seconds > max_seconds)
    seconds = max_seconds;

  AcquireSRWLockExclusive(&alarm_lock);

  old_timer = alarm_timer;
  alarm_timer = NULL;
  alarm_generation++;

  if (seconds > 0 &&
      !CreateTimerQueueTimer(&alarm_timer, NULL, alarm_callback,
                             (PVOID) alarm_generation, seconds * 1000, 0,
                             WT_EXECUTEONLYONCE | WT_EXECUTELONGFUNCTION))
    alarm_timer = NULL;

  ReleaseSRWLockExclusive(&alarm_lock);

  if (old_timer != NULL)
    DeleteTimerQueueTimer(NULL, old_timer, NULL);

  return 0;
}

/* --- random() ------------------------------------------------------------- */

static SRWLOCK  random_lock = SRWLOCK_INIT;
static uint64_t random_state = 1;

void srandom(unsigned int seed)
{
  AcquireSRWLockExclusive(&random_lock);
  random_state = seed;
  ReleaseSRWLockExclusive(&random_lock);
}

/* SplitMix64; returns 31 random bits as POSIX random() does */

long random(void)
{
  uint64_t z;

  AcquireSRWLockExclusive(&random_lock);
  z = (random_state += 0x9E3779B97F4A7C15ULL);
  ReleaseSRWLockExclusive(&random_lock);

  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
  z ^= z >> 31;

  return (long) (z >> 33);
}

/* --- libgen --------------------------------------------------------------- */

static int is_separator(char c)
{
  return c == '\\' || c == '/';
}

/* Remove trailing separators, but keep a path that is only a separator */

static size_t trim_separators(char *path)
{
  size_t len = strlen(path);

  while (len > 1 && is_separator(path[len - 1]) && path[len - 2] != ':')
    path[--len] = '\0';

  return len;
}

char *basename(char *path)
{
  size_t len;

  if (path == NULL || *path == '\0')
    return ".";

  len = trim_separators(path);

  while (len > 0 && !is_separator(path[len - 1]) && path[len - 1] != ':')
    len--;

  return (path[len] != '\0') ? path + len : path;
}

char *dirname(char *path)
{
  size_t len;

  if (path == NULL || *path == '\0')
    return ".";

  len = trim_separators(path);

  while (len > 0 && !is_separator(path[len - 1]) && path[len - 1] != ':')
    len--;

  if (len == 0)
    return ".";

  /* Keep the separator of a root directory: "\", "C:\" and "C:" */
  if (len > 1 && is_separator(path[len - 1]) && path[len - 2] != ':')
    len--;

  path[len] = '\0';

  return path;
}

/* --- dlfcn ---------------------------------------------------------------- */

static __declspec(thread) char dl_error[512];
static __declspec(thread) int  dl_error_set;

static void dl_set_error(const char *what, const char *name)
{
  const DWORD code = GetLastError();

  snprintf(dl_error, sizeof(dl_error), "%s '%s': %s", what, name,
           sb_win_strerror(code));
  dl_error_set = 1;
}

void *dlopen(const char *filename, int flags)
{
  char    fullpath[MAX_PATH * 4];
  HMODULE module;
  UINT    old_mode;

  (void) flags; /* unused */

  if (filename == NULL)
    return GetModuleHandleW(NULL);

  /* Do not show a message box if a dependent DLL is missing */
  old_mode = SetErrorMode(SEM_FAILCRITICALERRORS);

  if (strpbrk(filename, "\\/") != NULL &&
      GetFullPathNameA(filename, sizeof(fullpath), fullpath, NULL) > 0)
  {
    /*
      Search the DLLs that the library needs in the directory of the library
      first. This flag needs an absolute path.
    */
    module = LoadLibraryExA(fullpath, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
  }
  else
    module = LoadLibraryExA(filename, NULL, 0);

  if (module == NULL)
    dl_set_error("cannot load", filename);

  SetErrorMode(old_mode);

  return module;
}

void *dlsym(void *handle, const char *symbol)
{
  const FARPROC address = GetProcAddress((HMODULE) handle, symbol);

  if (address == NULL)
    dl_set_error("cannot find symbol", symbol);

  return (void *) (uintptr_t) address;
}

int dlclose(void *handle)
{
  if (!FreeLibrary((HMODULE) handle))
  {
    dl_set_error("cannot unload", "library");
    return -1;
  }

  return 0;
}

const char *dlerror(void)
{
  if (!dl_error_set)
    return NULL;

  dl_error_set = 0;

  return dl_error;
}

/* --- Miscellaneous -------------------------------------------------------- */

static INIT_ONCE exe_dir_once = INIT_ONCE_STATIC_INIT;
static char      exe_dir[MAX_PATH * 4];

static BOOL CALLBACK exe_dir_init(PINIT_ONCE once, PVOID param, PVOID *context)
{
  const DWORD len = GetModuleFileNameA(NULL, exe_dir, sizeof(exe_dir));
  char        *sep;

  (void) once;    /* unused */
  (void) param;   /* unused */
  (void) context; /* unused */

  if (len == 0 || len >= sizeof(exe_dir))
    strcpy(exe_dir, ".");
  else if ((sep = strrchr(exe_dir, '\\')) != NULL)
    *sep = '\0';

  return TRUE;
}

const char *sb_win_exe_dir(void)
{
  InitOnceExecuteOnce(&exe_dir_once, exe_dir_init, NULL, NULL);

  return exe_dir;
}

void sb_win_init(void)
{
  /*
    A benchmark often runs without a user at the console. Report fatal
    errors to stderr, and do not open a message box that waits for a click.
  */
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
  _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);

  /* These calls do nothing in a release build */
  _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
  _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
  _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
  _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
}

size_t sb_win_page_size(void)
{
  SYSTEM_INFO info;

  GetSystemInfo(&info);

  return info.dwPageSize;
}

const char *sb_win_strerror(unsigned long code)
{
  static __declspec(thread) char buf[512];
  char  msg[400];
  DWORD len;

  len = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                       NULL, code, 0, msg, sizeof(msg), NULL);

  /* Remove the trailing line break and period */
  while (len > 0 && (msg[len - 1] == '\r' || msg[len - 1] == '\n' ||
                     msg[len - 1] == ' ' || msg[len - 1] == '.'))
    msg[--len] = '\0';

  if (len > 0)
    snprintf(buf, sizeof(buf), "%s (Windows error %lu)", msg, code);
  else
    snprintf(buf, sizeof(buf), "Windows error %lu", code);

  return buf;
}

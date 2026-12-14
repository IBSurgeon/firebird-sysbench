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
  The subset of POSIX threads that sysbench uses, on top of the Win32 API
  (MSVC builds only). Implementation: src/win/sb_win.c.

  Mapping:
    pthread_mutex_t   SRWLOCK (exclusive mode)
    pthread_rwlock_t  SRWLOCK
    pthread_cond_t    CONDITION_VARIABLE
    pthread_once_t    INIT_ONCE
    pthread_t         _beginthreadex() thread

  Cancellation is deferred. The only cancellation points are nanosleep(),
  usleep(), sleep() and pthread_testcancel().
*/

#ifndef SB_WIN_PTHREAD_H
#define SB_WIN_PTHREAD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sb_win_thread *pthread_t;

typedef struct { size_t stacksize; } pthread_attr_t;

/* Each of these has the size and the zero initial state of the Win32 object */
typedef struct { void *p; } pthread_mutex_t;
typedef struct { void *p; } pthread_cond_t;
typedef struct { void *p; } pthread_once_t;
typedef struct { void *p; int exclusive; } pthread_rwlock_t;

#define PTHREAD_MUTEX_INITIALIZER  { NULL }
#define PTHREAD_COND_INITIALIZER   { NULL }
#define PTHREAD_ONCE_INIT          { NULL }
#define PTHREAD_RWLOCK_INITIALIZER { NULL, 0 }

#define PTHREAD_CANCELED ((void *) (intptr_t) -1)

/* Threads */
int pthread_attr_init(pthread_attr_t *attr);
int pthread_attr_destroy(pthread_attr_t *attr);
int pthread_attr_setstacksize(pthread_attr_t *attr, size_t stacksize);

int pthread_create(pthread_t *thread, const pthread_attr_t *attr,
                   void *(*start_routine)(void *), void *arg);
int pthread_join(pthread_t thread, void **retval);
int pthread_cancel(pthread_t thread);
void pthread_testcancel(void);
void pthread_exit(void *retval);
int pthread_yield(void);
int sched_yield(void);

/* Mutexes */
int pthread_mutex_init(pthread_mutex_t *mutex, const void *attr);
int pthread_mutex_destroy(pthread_mutex_t *mutex);
int pthread_mutex_lock(pthread_mutex_t *mutex);
int pthread_mutex_trylock(pthread_mutex_t *mutex);
int pthread_mutex_unlock(pthread_mutex_t *mutex);

/* Condition variables */
int pthread_cond_init(pthread_cond_t *cond, const void *attr);
int pthread_cond_destroy(pthread_cond_t *cond);
int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *mutex);
int pthread_cond_signal(pthread_cond_t *cond);
int pthread_cond_broadcast(pthread_cond_t *cond);

/* Read-write locks */
int pthread_rwlock_init(pthread_rwlock_t *rwlock, const void *attr);
int pthread_rwlock_destroy(pthread_rwlock_t *rwlock);
int pthread_rwlock_rdlock(pthread_rwlock_t *rwlock);
int pthread_rwlock_wrlock(pthread_rwlock_t *rwlock);
int pthread_rwlock_unlock(pthread_rwlock_t *rwlock);

/* One-time initialization */
int pthread_once(pthread_once_t *once, void (*init_routine)(void));

/*
  Cleanup handlers. As in POSIX, push and pop must be in the same block of
  the same function. A handler runs when the thread is cancelled, when it
  calls pthread_exit(), or at pthread_cleanup_pop(1).
*/
typedef struct sb_win_cleanup
{
  void                  (*routine)(void *);
  void                  *arg;
  struct sb_win_cleanup *prev;
} sb_win_cleanup_t;

void sb_win_cleanup_push(sb_win_cleanup_t *cleanup);
void sb_win_cleanup_pop(int execute);

#define pthread_cleanup_push(routine_, arg_)                            \
  {                                                                     \
    sb_win_cleanup_t sb_win_cleanup_ = { (routine_), (arg_), NULL };    \
    sb_win_cleanup_push(&sb_win_cleanup_);

#define pthread_cleanup_pop(execute_)                                   \
    sb_win_cleanup_pop(execute_);                                       \
  }

#ifdef __cplusplus
}
#endif

#endif /* SB_WIN_PTHREAD_H */

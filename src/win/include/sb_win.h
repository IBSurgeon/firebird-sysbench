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
  Windows (MSVC) compatibility layer.

  This header is included from builds/msvc/config.h, so every sysbench source
  file gets it first. It does not include <windows.h>: the Win32 API is used
  only in src/win/sb_win.c and in the Windows parts of the built-in tests.

  The POSIX and Concurrency Kit headers that sysbench includes by name
  (<pthread.h>, <unistd.h>, "ck_pr.h", ...) are provided by the other files of
  this directory.
*/

#ifndef SB_WIN_H
#define SB_WIN_H

#ifndef _MSC_VER
# error This header is for Microsoft Visual C++ builds only.
#endif

#if _MSC_VER < 1930
# error Visual Studio 2022 (MSVC 19.30) or newer is required.
#endif

#ifndef _M_X64
# error Only x64 builds are supported with MSVC.
#endif

#include <stddef.h>
#include <stdint.h>
#include <signal.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef intptr_t ssize_t;

/* --- Time ---------------------------------------------------------------- */

#define CLOCK_REALTIME  0
#define CLOCK_MONOTONIC 1

/* CLOCK_MONOTONIC is QueryPerformanceCounter() */
int clock_gettime(int clock_id, struct timespec *ts);

/*
  Sleep functions use a high-resolution waitable timer when the OS has it
  (Windows 10 1803 or newer). They are cancellation points for
  pthread_cancel().
*/
int nanosleep(const struct timespec *req, struct timespec *rem);
int usleep(unsigned int usec);
unsigned int sleep(unsigned int sec);

/* --- alarm() and SIGALRM ------------------------------------------------- */

/*
  There are no asynchronous signals on Windows. alarm() starts a one-shot
  timer; the SIGALRM handler runs in a system thread pool thread.
*/
#define SIGALRM 14

typedef void (*sb_win_sighandler_t)(int);

sb_win_sighandler_t sb_win_signal(int sig, sb_win_sighandler_t handler);
unsigned int alarm(unsigned int seconds);

#define signal(sig, handler) sb_win_signal((sig), (handler))

/* --- random() ------------------------------------------------------------ */

/*
  POSIX random()/srandom(). The generator is not the glibc one: the same
  --rand-seed gives a different sequence than on Linux.
*/
void srandom(unsigned int seed);
long random(void);

/* --- Miscellaneous ------------------------------------------------------- */

/* Directory of sysbench.exe without the trailing backslash */
const char *sb_win_exe_dir(void);

/* Process setup. Call it at the start of main(). */
void sb_win_init(void);

/* OS page size */
size_t sb_win_page_size(void);

/* Text of a Win32 error code, in a thread-local buffer */
const char *sb_win_strerror(unsigned long code);

/*
  Allocate memory in large pages: VirtualAlloc(MEM_LARGE_PAGES). The account
  needs the "Lock pages in memory" privilege (SeLockMemoryPrivilege). Returns
  NULL and the Win32 error code on failure.
*/
void *sb_win_large_page_alloc(size_t size, unsigned long *error);

#ifdef __cplusplus
}
#endif

#endif /* SB_WIN_H */

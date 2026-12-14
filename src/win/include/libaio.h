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
  The part of the Linux libaio API that the fileio test uses, on top of
  Windows overlapped I/O and I/O completion ports (MSVC builds only).
  Implementation: src/win/sb_win_io.c.

  Each context has its own completion port. A Windows file handle can be
  bound to one completion port only, so a context opens its own handle for
  each file (ReOpenFile() with FILE_FLAG_OVERLAPPED) on the first request.
  A context must be used by one thread, as sysbench does.

  Windows has no asynchronous flush: IO_CMD_FSYNC and IO_CMD_FDSYNC requests
  run in io_submit() and their completion is queued at once.

  As in libaio, the functions return a negative errno value on failure.
*/

#ifndef SB_WIN_LIBAIO_H
#define SB_WIN_LIBAIO_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sb_win_aio_context *io_context_t;

enum
{
  IO_CMD_PREAD = 0,
  IO_CMD_PWRITE = 1,
  IO_CMD_FSYNC = 2,
  IO_CMD_FDSYNC = 3
};

struct iocb
{
  void      *data;
  int       aio_fildes;
  short     aio_lio_opcode;
  void      *buf;
  size_t    nbytes;
  long long offset;
  /* Storage for the Win32 OVERLAPPED structure of the request */
  uintptr_t sb_win_overlapped[4];
};

struct io_event
{
  void        *data;
  struct iocb *obj;
  long long   res;      /* bytes transferred, or a negative errno value */
  long long   res2;
};

int io_queue_init(int maxevents, io_context_t *ctxp);
int io_queue_release(io_context_t ctx);
int io_submit(io_context_t ctx, long nr, struct iocb *iocbs[]);
int io_getevents(io_context_t ctx, long min_nr, long nr,
                 struct io_event *events, struct timespec *timeout);

void io_prep_pread(struct iocb *iocb, int fd, void *buf, size_t count,
                   long long offset);
void io_prep_pwrite(struct iocb *iocb, int fd, void *buf, size_t count,
                    long long offset);
void io_prep_fsync(struct iocb *iocb, int fd);
void io_prep_fdsync(struct iocb *iocb, int fd);

#ifdef __cplusplus
}
#endif

#endif /* SB_WIN_LIBAIO_H */

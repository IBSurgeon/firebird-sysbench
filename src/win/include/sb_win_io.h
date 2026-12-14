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
  POSIX file functions for the fileio test (MSVC builds only).
  Implementation: src/win/sb_win_io.c.

  Include this header only from sb_fileio.c, after the system headers: it
  replaces open(), stat, fstat() and lseek() with macros.

  Mapping of the open() flags:
    O_SYNC    FILE_FLAG_WRITE_THROUGH
    O_DIRECT  FILE_FLAG_NO_BUFFERING. The block size and the buffer address
              must be multiples of the volume sector size, or the I/O fails
              with EINVAL, as it does on Linux.
    O_DSYNC   Not defined. Windows has no flag with this meaning, so
              --file-extra-flags=dsync is refused.

  Files are opened in binary mode with full sharing. File sizes and offsets
  are 64-bit.
*/

#ifndef SB_WIN_IO_H
#define SB_WIN_IO_H

#include <fcntl.h>
#include <io.h>
#include <sys/types.h>
#include <sys/stat.h>

#include "sb_win.h"

#ifdef __cplusplus
extern "C" {
#endif

/* These bits are not used by the open() flags of the C runtime */
#define O_SYNC   0x01000000
#define O_DIRECT 0x02000000

#define S_IRUSR _S_IREAD
#define S_IWUSR _S_IWRITE

int sb_win_open(const char *path, int flags, ...);

ssize_t pread(int fd, void *buf, size_t count, long long offset);
ssize_t pwrite(int fd, const void *buf, size_t count, long long offset);

/* FlushFileBuffers() */
int fsync(int fd);

/*
  NtFlushBuffersFileEx(FLUSH_FLAGS_FILE_DATA_SYNC_ONLY): flush the file data,
  but not the metadata. Fails with ENOSYS if the OS or the file system does
  not support it.
*/
int fdatasync(int fd);

int ftruncate(int fd, long long length);

#ifndef SB_WIN_IO_IMPLEMENTATION
# define open  sb_win_open
# define stat  _stat64
# define fstat _fstat64
# define lseek _lseeki64
#endif

#ifdef __cplusplus
}
#endif

#endif /* SB_WIN_IO_H */

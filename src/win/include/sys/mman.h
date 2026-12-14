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
  POSIX <sys/mman.h> for MSVC builds: file mappings for the fileio test.
  Implementation: src/win/sb_win_io.c.

    mmap()    CreateFileMapping() + MapViewOfFile()
    msync()   FlushViewOfFile() + FlushFileBuffers()
    munmap()  UnmapViewOfFile()

  Only shared file mappings are supported.
*/

#ifndef SB_WIN_SYS_MMAN_H
#define SB_WIN_SYS_MMAN_H

#include <stddef.h>

#define PROT_READ  1
#define PROT_WRITE 2

#define MAP_SHARED  1
#define MAP_PRIVATE 2
#define MAP_FAILED  ((void *) -1)

#define MS_ASYNC      1
#define MS_INVALIDATE 2
#define MS_SYNC       4

#ifdef __cplusplus
extern "C" {
#endif

void *mmap(void *addr, size_t length, int prot, int flags, int fd,
           long long offset);
int munmap(void *addr, size_t length);
int msync(void *addr, size_t length, int flags);

#ifdef __cplusplus
}
#endif

#endif /* SB_WIN_SYS_MMAN_H */

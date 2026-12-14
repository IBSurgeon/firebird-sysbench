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
  Windows (MSVC) file I/O for the fileio and memory tests:

    - POSIX file functions (sb_win_io.h)
    - file mappings (sys/mman.h)
    - asynchronous I/O with the libaio API (libaio.h)
    - large page allocation (sb_win.h)
*/

#ifndef WIN32_LEAN_AND_MEAN
# define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#define SB_WIN_IO_IMPLEMENTATION
#include "sb_win.h"
#include "sb_win_io.h"
#include "sys/mman.h"
#include "libaio.h"

/* The C runtime has at most 8192 open file descriptors */
#define SB_WIN_MAX_FDS 8192

/* CreateFile() flags of the files opened with sb_win_open(), by descriptor */
static DWORD fd_flags[SB_WIN_MAX_FDS];

/* Set errno from a Win32 error code */

static int win32_to_errno(DWORD code)
{
  switch (code)
  {
    case ERROR_SUCCESS:
      return 0;
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_INVALID_DRIVE:
    case ERROR_BAD_PATHNAME:
      return ENOENT;
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
    case ERROR_WRITE_PROTECT:
      return EACCES;
    case ERROR_PRIVILEGE_NOT_HELD:
    case ERROR_NOT_ALL_ASSIGNED:
      return EPERM;
    case ERROR_FILE_EXISTS:
    case ERROR_ALREADY_EXISTS:
      return EEXIST;
    case ERROR_INVALID_HANDLE:
      return EBADF;
    case ERROR_INVALID_PARAMETER:
    case ERROR_INVALID_USER_BUFFER:
    case ERROR_NEGATIVE_SEEK:
      return EINVAL;
    case ERROR_NOT_ENOUGH_MEMORY:
    case ERROR_OUTOFMEMORY:
    case ERROR_NO_SYSTEM_RESOURCES:
    case ERROR_COMMITMENT_LIMIT:
      return ENOMEM;
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL:
      return ENOSPC;
    case ERROR_TOO_MANY_OPEN_FILES:
      return EMFILE;
    case ERROR_NOT_SUPPORTED:
    case ERROR_INVALID_FUNCTION:
    case ERROR_CALL_NOT_IMPLEMENTED:
      return ENOSYS;
    default:
      return EIO;
  }
}

static int set_errno(DWORD code)
{
  return errno = win32_to_errno(code);
}

static HANDLE fd_handle(int fd)
{
  return (HANDLE) _get_osfhandle(fd);
}

/* --- POSIX file functions -------------------------------------------------- */

int sb_win_open(const char *path, int flags, ...)
{
  const int accmode = flags & (_O_RDONLY | _O_WRONLY | _O_RDWR);
  DWORD     access;
  DWORD     disposition;
  DWORD     attrs = FILE_ATTRIBUTE_NORMAL;
  HANDLE    handle;
  int       fd;

  /* The third argument, the POSIX file mode, has no meaning on Windows */

  if (accmode == _O_WRONLY)
    access = GENERIC_WRITE;
  else if (accmode == _O_RDWR)
    access = GENERIC_READ | GENERIC_WRITE;
  else
    access = GENERIC_READ;

  if (flags & _O_CREAT)
  {
    if (flags & _O_EXCL)
      disposition = CREATE_NEW;
    else
      disposition = (flags & _O_TRUNC) ? CREATE_ALWAYS : OPEN_ALWAYS;
  }
  else
    disposition = (flags & _O_TRUNC) ? TRUNCATE_EXISTING : OPEN_EXISTING;

  if (flags & O_SYNC)
    attrs |= FILE_FLAG_WRITE_THROUGH;
  if (flags & O_DIRECT)
    attrs |= FILE_FLAG_NO_BUFFERING;

  handle = CreateFileA(path, access,
                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       NULL, disposition, attrs, NULL);
  if (handle == INVALID_HANDLE_VALUE)
  {
    set_errno(GetLastError());
    return -1;
  }

  fd = _open_osfhandle((intptr_t) handle, accmode | _O_BINARY);
  if (fd < 0)
  {
    CloseHandle(handle);
    errno = EMFILE;
    return -1;
  }

  if (fd < SB_WIN_MAX_FDS)
    fd_flags[fd] = attrs;

  return fd;
}

ssize_t pread(int fd, void *buf, size_t count, long long offset)
{
  OVERLAPPED overlapped;
  DWORD      nbytes;

  memset(&overlapped, 0, sizeof(overlapped));
  overlapped.Offset = (DWORD) (offset & 0xFFFFFFFF);
  overlapped.OffsetHigh = (DWORD) (offset >> 32);

  if (!ReadFile(fd_handle(fd), buf, (DWORD) count, &nbytes, &overlapped))
  {
    const DWORD code = GetLastError();

    if (code == ERROR_HANDLE_EOF)
      return 0;

    set_errno(code);
    return -1;
  }

  return (ssize_t) nbytes;
}

ssize_t pwrite(int fd, const void *buf, size_t count, long long offset)
{
  OVERLAPPED overlapped;
  DWORD      nbytes;

  memset(&overlapped, 0, sizeof(overlapped));
  overlapped.Offset = (DWORD) (offset & 0xFFFFFFFF);
  overlapped.OffsetHigh = (DWORD) (offset >> 32);

  if (!WriteFile(fd_handle(fd), buf, (DWORD) count, &nbytes, &overlapped))
  {
    set_errno(GetLastError());
    return -1;
  }

  return (ssize_t) nbytes;
}

int fsync(int fd)
{
  if (!FlushFileBuffers(fd_handle(fd)))
  {
    set_errno(GetLastError());
    return -1;
  }

  return 0;
}

/*
  NtFlushBuffersFileEx() is in ntdll.dll since Windows 8, but the Windows SDK
  has no declaration of it for user-mode programs.
*/

typedef struct
{
  union
  {
    LONG  Status;
    PVOID Pointer;
  } u;
  ULONG_PTR Information;
} sb_io_status_block_t;

typedef LONG (NTAPI *nt_flush_buffers_file_ex_t)(HANDLE file, ULONG flags,
                                                 PVOID parameters,
                                                 ULONG parameters_size,
                                                 sb_io_status_block_t *iosb);

#define SB_FLUSH_FLAGS_FILE_DATA_SYNC_ONLY 0x00000004
#define SB_STATUS_PENDING                  ((LONG) 0x00000103)

static INIT_ONCE                  nt_flush_once = INIT_ONCE_STATIC_INIT;
static nt_flush_buffers_file_ex_t nt_flush_buffers_file_ex;

static BOOL CALLBACK nt_flush_init(PINIT_ONCE once, PVOID param, PVOID *context)
{
  const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");

  (void) once;    /* unused */
  (void) param;   /* unused */
  (void) context; /* unused */

  if (ntdll != NULL)
    nt_flush_buffers_file_ex = (nt_flush_buffers_file_ex_t) (uintptr_t)
      GetProcAddress(ntdll, "NtFlushBuffersFileEx");

  return TRUE;
}

int fdatasync(int fd)
{
  const HANDLE         handle = fd_handle(fd);
  sb_io_status_block_t iosb;
  LONG                 status;

  InitOnceExecuteOnce(&nt_flush_once, nt_flush_init, NULL, NULL);

  if (nt_flush_buffers_file_ex == NULL)
  {
    errno = ENOSYS;
    return -1;
  }

  memset(&iosb, 0, sizeof(iosb));

  status = nt_flush_buffers_file_ex(handle, SB_FLUSH_FLAGS_FILE_DATA_SYNC_ONLY,
                                    NULL, 0, &iosb);
  if (status == SB_STATUS_PENDING)
  {
    WaitForSingleObject(handle, INFINITE);
    status = iosb.u.Status;
  }

  if (status < 0)
  {
    /*
      A file system that does not know the flag rejects the request, for
      example with STATUS_INVALID_PARAMETER or STATUS_NOT_SUPPORTED.
    */
    errno = ENOSYS;
    return -1;
  }

  return 0;
}

int ftruncate(int fd, long long length)
{
  const errno_t err = _chsize_s(fd, length);

  if (err != 0)
  {
    errno = err;
    return -1;
  }

  return 0;
}

/* --- File mappings --------------------------------------------------------- */

typedef struct sb_win_mapping
{
  void                  *addr;
  HANDLE                file;   /* duplicate of the file handle, for msync() */
  struct sb_win_mapping *next;
} sb_win_mapping_t;

static SRWLOCK          mappings_lock = SRWLOCK_INIT;
static sb_win_mapping_t *mappings;

void *mmap(void *addr, size_t length, int prot, int flags, int fd,
           long long offset)
{
  const HANDLE     process = GetCurrentProcess();
  const DWORD      protect = (prot & PROT_WRITE) ? PAGE_READWRITE : PAGE_READONLY;
  const DWORD      access = (prot & PROT_WRITE) ? FILE_MAP_WRITE : FILE_MAP_READ;
  sb_win_mapping_t *mapping;
  HANDLE           section;
  void             *view;

  if (addr != NULL || !(flags & MAP_SHARED))
  {
    errno = EINVAL;
    return MAP_FAILED;
  }

  mapping = malloc(sizeof(*mapping));
  if (mapping == NULL)
  {
    errno = ENOMEM;
    return MAP_FAILED;
  }

  if (!DuplicateHandle(process, fd_handle(fd), process, &mapping->file, 0,
                       FALSE, DUPLICATE_SAME_ACCESS))
  {
    set_errno(GetLastError());
    free(mapping);
    return MAP_FAILED;
  }

  section = CreateFileMappingW(mapping->file, NULL, protect, 0, 0, NULL);
  if (section == NULL)
  {
    set_errno(GetLastError());
    CloseHandle(mapping->file);
    free(mapping);
    return MAP_FAILED;
  }

  view = MapViewOfFile(section, access, (DWORD) (offset >> 32),
                       (DWORD) (offset & 0xFFFFFFFF), length);

  /* The view keeps the section object alive */
  if (view == NULL)
    set_errno(GetLastError());
  CloseHandle(section);

  if (view == NULL)
  {
    CloseHandle(mapping->file);
    free(mapping);
    return MAP_FAILED;
  }

  mapping->addr = view;

  AcquireSRWLockExclusive(&mappings_lock);
  mapping->next = mappings;
  mappings = mapping;
  ReleaseSRWLockExclusive(&mappings_lock);

  return view;
}

int munmap(void *addr, size_t length)
{
  sb_win_mapping_t **link;
  sb_win_mapping_t *mapping = NULL;

  (void) length; /* a view is always unmapped as a whole */

  AcquireSRWLockExclusive(&mappings_lock);
  for (link = &mappings; *link != NULL; link = &(*link)->next)
  {
    if ((*link)->addr == addr)
    {
      mapping = *link;
      *link = mapping->next;
      break;
    }
  }
  ReleaseSRWLockExclusive(&mappings_lock);

  if (mapping == NULL || !UnmapViewOfFile(addr))
  {
    errno = EINVAL;
    return -1;
  }

  CloseHandle(mapping->file);
  free(mapping);

  return 0;
}

int msync(void *addr, size_t length, int flags)
{
  sb_win_mapping_t *mapping;
  HANDLE           file = NULL;

  AcquireSRWLockShared(&mappings_lock);
  for (mapping = mappings; mapping != NULL; mapping = mapping->next)
  {
    if (mapping->addr == addr)
    {
      file = mapping->file;
      break;
    }
  }
  ReleaseSRWLockShared(&mappings_lock);

  if (file == NULL)
  {
    errno = EINVAL;
    return -1;
  }

  /* Write the dirty pages of the view to the file ... */
  if (!FlushViewOfFile(addr, length))
  {
    set_errno(GetLastError());
    return -1;
  }

  /* ... and, for MS_SYNC, wait until they are on the disk */
  if ((flags & MS_SYNC) && !FlushFileBuffers(file))
  {
    set_errno(GetLastError());
    return -1;
  }

  return 0;
}

/* --- Asynchronous I/O (libaio API) ----------------------------------------- */

struct sb_win_aio_context
{
  HANDLE           port;
  int              maxevents;
  OVERLAPPED_ENTRY *entries;                 /* maxevents elements */
  HANDLE           handles[SB_WIN_MAX_FDS];  /* own handle for each file */
};

_Static_assert(sizeof(((struct iocb *) 0)->sb_win_overlapped) >=
               sizeof(OVERLAPPED),
               "struct iocb has no room for OVERLAPPED");

static OVERLAPPED *iocb_overlapped(struct iocb *iocb)
{
  return (OVERLAPPED *) iocb->sb_win_overlapped;
}

static struct iocb *overlapped_iocb(OVERLAPPED *overlapped)
{
  return (struct iocb *) ((char *) overlapped -
                          offsetof(struct iocb, sb_win_overlapped));
}

int io_queue_init(int maxevents, io_context_t *ctxp)
{
  struct sb_win_aio_context *ctx;

  if (maxevents <= 0)
    return -EINVAL;

  ctx = calloc(1, sizeof(*ctx));
  if (ctx == NULL)
    return -ENOMEM;

  ctx->maxevents = maxevents;
  ctx->entries = malloc(maxevents * sizeof(OVERLAPPED_ENTRY));
  ctx->port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 1);

  if (ctx->entries == NULL || ctx->port == NULL)
  {
    const int err = (ctx->entries == NULL) ? ENOMEM : set_errno(GetLastError());

    if (ctx->port != NULL)
      CloseHandle(ctx->port);
    free(ctx->entries);
    free(ctx);

    return -err;
  }

  *ctxp = ctx;

  return 0;
}

int io_queue_release(io_context_t ctx)
{
  if (ctx == NULL)
    return -EINVAL;

  for (int fd = 0; fd < SB_WIN_MAX_FDS; fd++)
  {
    if (ctx->handles[fd] != NULL)
      CloseHandle(ctx->handles[fd]);
  }

  CloseHandle(ctx->port);
  free(ctx->entries);
  free(ctx);

  return 0;
}

/*
  Return the handle of this context for a file descriptor. It is opened for
  overlapped I/O and bound to the completion port of the context.
*/

static HANDLE context_handle(io_context_t ctx, int fd)
{
  HANDLE handle;
  DWORD  flags;

  if (fd < 0 || fd >= SB_WIN_MAX_FDS)
  {
    errno = EBADF;
    return NULL;
  }

  if (ctx->handles[fd] != NULL)
    return ctx->handles[fd];

  /* Keep the caching mode of the original handle */
  flags = (fd_flags[fd] & (FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH)) |
    FILE_FLAG_OVERLAPPED;

  handle = ReOpenFile(fd_handle(fd), GENERIC_READ | GENERIC_WRITE,
                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                      flags);
  if (handle == INVALID_HANDLE_VALUE)
  {
    set_errno(GetLastError());
    return NULL;
  }

  if (CreateIoCompletionPort(handle, ctx->port, 0, 0) == NULL)
  {
    set_errno(GetLastError());
    CloseHandle(handle);
    return NULL;
  }

  return ctx->handles[fd] = handle;
}

static int submit_one(io_context_t ctx, struct iocb *iocb)
{
  OVERLAPPED * const overlapped = iocb_overlapped(iocb);
  HANDLE     handle;
  BOOL       ok;

  memset(overlapped, 0, sizeof(*overlapped));

  switch (iocb->aio_lio_opcode)
  {
    case IO_CMD_PREAD:
    case IO_CMD_PWRITE:
      handle = context_handle(ctx, iocb->aio_fildes);
      if (handle == NULL)
        return -errno;

      overlapped->Offset = (DWORD) (iocb->offset & 0xFFFFFFFF);
      overlapped->OffsetHigh = (DWORD) (iocb->offset >> 32);

      /*
        A request that completes at once also puts a completion packet into
        the port, so both cases are handled in io_getevents().
      */
      if (iocb->aio_lio_opcode == IO_CMD_PREAD)
        ok = ReadFile(handle, iocb->buf, (DWORD) iocb->nbytes, NULL, overlapped);
      else
        ok = WriteFile(handle, iocb->buf, (DWORD) iocb->nbytes, NULL,
                       overlapped);

      if (!ok && GetLastError() != ERROR_IO_PENDING)
        return -set_errno(GetLastError());

      return 0;

    case IO_CMD_FSYNC:
    case IO_CMD_FDSYNC:
      /* There is no asynchronous flush: do it now, queue the completion */
      if (iocb->aio_lio_opcode == IO_CMD_FSYNC)
        ok = fsync(iocb->aio_fildes) == 0;
      else
        ok = fdatasync(iocb->aio_fildes) == 0;

      /* 'Internal' has the NTSTATUS of the request; 0 is success */
      overlapped->Internal = ok ? 0 : (ULONG_PTR) 0xC0000001L;

      if (!PostQueuedCompletionStatus(ctx->port, 0, 0, overlapped))
        return -set_errno(GetLastError());

      return 0;

    default:
      return -EINVAL;
  }
}

int io_submit(io_context_t ctx, long nr, struct iocb *iocbs[])
{
  long i;

  if (ctx == NULL)
    return -EINVAL;

  for (i = 0; i < nr; i++)
  {
    const int rc = submit_one(ctx, iocbs[i]);

    /* As io_submit() does: report the error only if nothing was submitted */
    if (rc != 0)
      return (i > 0) ? (int) i : rc;
  }

  return (int) i;
}

int io_getevents(io_context_t ctx, long min_nr, long nr,
                 struct io_event *events, struct timespec *timeout)
{
  long got = 0;

  (void) timeout; /* sysbench always waits without a timeout */

  if (ctx == NULL || nr <= 0 || min_nr > nr)
    return -EINVAL;

  for (;;)
  {
    /* Wait until min_nr events are here, then take what is ready */
    const DWORD wait = (got < min_nr) ? INFINITE : 0;
    ULONG       count = (ULONG) (nr - got);
    ULONG       removed = 0;

    if (count > (ULONG) ctx->maxevents)
      count = (ULONG) ctx->maxevents;

    if (!GetQueuedCompletionStatusEx(ctx->port, ctx->entries, count, &removed,
                                     wait, FALSE))
    {
      if (GetLastError() == WAIT_TIMEOUT)
        break;

      return -set_errno(GetLastError());
    }

    for (ULONG i = 0; i < removed; i++)
    {
      OVERLAPPED * const  overlapped = ctx->entries[i].lpOverlapped;
      struct iocb * const iocb = overlapped_iocb(overlapped);

      events[got].data = iocb->data;
      events[got].obj = iocb;
      events[got].res2 = 0;

      if (overlapped->Internal == 0)
        events[got].res = ctx->entries[i].dwNumberOfBytesTransferred;
      else
        events[got].res = -EIO;

      got++;
    }

    if (got >= nr || wait == 0)
      break;
  }

  return (int) got;
}

static void prep(struct iocb *iocb, short opcode, int fd, void *buf,
                 size_t count, long long offset)
{
  memset(iocb, 0, sizeof(*iocb));

  iocb->aio_fildes = fd;
  iocb->aio_lio_opcode = opcode;
  iocb->buf = buf;
  iocb->nbytes = count;
  iocb->offset = offset;
}

void io_prep_pread(struct iocb *iocb, int fd, void *buf, size_t count,
                   long long offset)
{
  prep(iocb, IO_CMD_PREAD, fd, buf, count, offset);
}

void io_prep_pwrite(struct iocb *iocb, int fd, void *buf, size_t count,
                    long long offset)
{
  prep(iocb, IO_CMD_PWRITE, fd, buf, count, offset);
}

void io_prep_fsync(struct iocb *iocb, int fd)
{
  prep(iocb, IO_CMD_FSYNC, fd, NULL, 0, 0);
}

void io_prep_fdsync(struct iocb *iocb, int fd)
{
  prep(iocb, IO_CMD_FDSYNC, fd, NULL, 0, 0);
}

/* --- Large pages ----------------------------------------------------------- */

/* Enable the "Lock pages in memory" privilege for this process */

static DWORD enable_lock_memory_privilege(void)
{
  TOKEN_PRIVILEGES privileges;
  HANDLE           token;
  DWORD            code = ERROR_SUCCESS;

  if (!OpenProcessToken(GetCurrentProcess(),
                        TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token))
    return GetLastError();

  privileges.PrivilegeCount = 1;
  privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;

  if (!LookupPrivilegeValueW(NULL, L"SeLockMemoryPrivilege",
                             &privileges.Privileges[0].Luid))
    code = GetLastError();
  else
  {
    /*
      The call succeeds also when the account does not have the privilege;
      the last error is ERROR_NOT_ALL_ASSIGNED then.
    */
    AdjustTokenPrivileges(token, FALSE, &privileges, 0, NULL, NULL);
    code = GetLastError();
  }

  CloseHandle(token);

  return code;
}

void *sb_win_large_page_alloc(size_t size, unsigned long *error)
{
  const SIZE_T page_size = GetLargePageMinimum();
  DWORD        code;
  void         *ptr;

  *error = ERROR_SUCCESS;

  if (page_size == 0)
  {
    *error = ERROR_NOT_SUPPORTED;
    return NULL;
  }

  code = enable_lock_memory_privilege();
  if (code != ERROR_SUCCESS)
  {
    *error = code;
    return NULL;
  }

  /* The size must be a multiple of the large page size */
  size = (size + page_size - 1) / page_size * page_size;

  ptr = VirtualAlloc(NULL, size, MEM_RESERVE | MEM_COMMIT | MEM_LARGE_PAGES,
                     PAGE_READWRITE);
  if (ptr == NULL)
    *error = GetLastError();

  return ptr;
}

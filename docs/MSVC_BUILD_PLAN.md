# Plan: MSVC build for firebird-sysbench

Date: 2026-12-14. Start point: branch `master`, commit `6284bdc`. Status: done, see section 9.
Build instructions for users: [BUILDING_WINDOWS.md](BUILDING_WINDOWS.md).

## 1. Goal and rules

- Build `sysbench.exe` with **MSVC**. Minimum version: **Visual Studio 2022**.
- Deliver a **solution** (`.sln` + `.vcxproj`). No MinGW, no Cygwin, no MSYS at build time or run time.
- Each platform-specific option gets a Windows analog. If no analog exists, sysbench prints a clear error and stops.
- The Linux build (autotools) must continue to work without changes in behavior.

## 2. Facts found in the code

- The code has **no Windows support** now. `_WIN32` occurs one time (`src/tests/fileio/crc32.c`).
- Build system: autotools only. `config.h` comes from `configure`.
- **Concurrency Kit (CK)** does not support MSVC (GCC inline assembler). sysbench uses a small part: `ck_pr_*` atomics, `ck_spinlock`, `ck_ring` (SPMC queue), `CK_CC_CACHELINE`.
- **LuaJIT 2.1.0-beta3** is bundled and has `src\msvcbuild.bat`. It supports MSVC x64.
- **pthreads** are used in 14 files: mutex, rwlock, cond, once, create/join, attr (stack size), cancel, kill, cleanup_push/pop.
- GCC extensions: statement expressions `({ ... })` (4 files), `__typeof__`, `__attribute__`, `__thread`, suffix alignment attribute (about 30 places).
- Lua scripts call **38 C functions through `ffi.C`**. On Windows, LuaJIT finds them only if `sysbench.exe` **exports** them.
- Firebird driver loads the client with `dlopen("libfbclient.so")`. It needs `firebird/fb_c_api.h` (Firebird 5+).
- Embedded Lua headers (`sysbench.lua.h` and 4 more) are generated with `sed` in `src/lua/internal/Makefile.am`.
- Tests (`tests/t/*.t`) use `cram` and a POSIX shell. They cannot run on Windows without a shell.
- Development machine: VS 2026 Community (toolset **v145**) and VS 2019 Build Tools. **VS 2022 (v143) is not installed.**
- **`fb_c_api.h` is a generated file.** It is not in the Windows kits of Firebird and not in the Firebird source tree (checked with Firebird 6.0.0.2561, `master`, commit `991799369b`).
  - Only the POSIX makefile creates it (`builds\posix\Makefile.in`, lines 144-148): `cloop FirebirdInterface.idl c-header <tmp> FB_C_API_H I macro`, then `fb_c_api.hdr` + `<tmp>`.
  - The Windows build of Firebird (`builds\win32`) does not create it. So a Windows Firebird kit does not contain this header.
  - The source tree has all inputs: `src\include\firebird\fb_c_api.hdr`, `FirebirdInterface.idl`, `ibase.h`, and the `cloop` sources in `extern\cloop` (CMake project).

## 2a. Source review results (2026-12-14) and plan changes

The review covered `sysbench.c`, `sb_thread.c`, `sb_timer.h`, `sb_util.*`, `sb_counter.h`, `sb_ck_pr.h`, `sb_lua.c`, `sysbench.h` and the 5 internal Lua files.

| # | Finding | Plan change |
|---|---|---|
| 1 | All POSIX and CK headers are included by name (`<pthread.h>`, `<unistd.h>`, `"ck_pr.h"`, ...) | **Shim headers with the same names** in `src\win\include`. MSVC `config.h` includes `sb_win.h`. Shared code needs few edits |
| 2 | Thread cancel is used for 3 helper threads. They all block in `sb_nanosleep` | Cancel is done **inside the shim**: deferred cancel at sleep points, with `pthread_cleanup_push/pop`. No stop flag in `sysbench.c` |
| 3 | `alarm` + `signal(SIGALRM)` are under `HAVE_ALARM`. Handlers only log and call `exit` | Shim provides `alarm` and a `signal` wrapper (timer-queue timer). No edit in `sysbench.c` |
| 4 | `sb_memalign` memory is released with `free()` (7 places) | **New bug risk on Windows**: `_aligned_malloc` needs `_aligned_free`. Add `sb_memalign_free()` and use it |
| 5 | Alignment attribute is in suffix position (25 places). MSVC accepts prefix position only | Move `CK_CC_CACHELINE` to prefix position. GCC accepts both |
| 6 | `({ ... })` is used only in 3 `xfree` macros. `SB_MIN/SB_MAX` already have a portable branch | Smaller refactor than planned |
| 7 | Lua `cdef` blocks declare 38 functions. Struct layouts use the same type names as C (`unsigned long`, `size_t`) | `.def` file is generated from the `cdef` blocks. LLP64 is consistent on both sides |
| 8 | `long` holds no 64-bit value in core code. `fileio` uses `sizeof(long)` for the offset in the block and `%ld` casts | Review `fileio` during its port. No change in core |
| 9 | `msvcbuild.bat` builds in the source folder | Build LuaJIT in a **copy** under `builds\msvc\obj`. Use the DLL CRT (`/MD`): `ffi.C` needs it |
| 10 | `DATADIR`/`LIBDIR` are compile-time strings in `sb_lua.c`. Scripts are found through `package.path` | `#ifdef _WIN32` block adds `<exe dir>` paths. Post-build step copies `src\lua\*.lua` to `<out>\lua` |

Other changes:

- **CI job moves up** (after the first link), because CI is the only v143 check. CI makes `fb_c_api.h` from a sparse checkout of `FirebirdSQL/firebird`.
- **Local smoke test uses embedded Firebird** (file path connection string). It needs no server password.
- `--thread-stack-size` default (64K) stays. If the Firebird client needs more stack on Windows, the Windows default changes and the docs say so.

## 3. Design decisions

| Topic | Decision | Reason |
|---|---|---|
| Solution type | Hand-written `.sln` + `.vcxproj` in `builds\msvc\` | The user wants a solution. No CMake dependency. |
| Toolset | `$(DefaultPlatformToolset)` | VS 2022 gives v143, VS 2026 gives v145. No retarget step. |
| Platform | **x64 only**. `Debug` and `Release`. | LuaJIT and 64-bit atomics. x86 gives `#error`. |
| C standard | `/std:c17`, `/utf-8`, `/W3` | Works in all VS 2022 versions. |
| CK | Do not build CK. Add `src\win\ck_compat` with the used API only | CK cannot compile with MSVC. |
| Atomics | `Interlocked*` intrinsics, not `<stdatomic.h>` | `stdatomic.h` needs VS 17.5+ and an experimental flag. |
| pthreads | Own thin layer over Win32 (`SRWLOCK`, `CONDITION_VARIABLE`, `_beginthreadex`, `InitOnceExecuteOnce`) | No external library. About 300 lines. |
| Drivers | Phase 1: **Firebird only**. MySQL and PostgreSQL: optional, by property | The main target of this fork is Firebird. |
| `config.h` | Hand-written `builds\msvc\config.h` | No `configure` on Windows. |

## 4. Platform-specific options: Windows analog or error

| Option | Linux | Windows |
|---|---|---|
| `--file-io-mode=sync` | `pread`/`pwrite` | `ReadFile`/`WriteFile` with `OVERLAPPED` offset |
| `--file-io-mode=async` | libaio | Overlapped I/O + **IOCP** (`FILE_FLAG_OVERLAPPED`, `GetQueuedCompletionStatusEx`). `--file-async-backlog` works the same way |
| `--file-io-mode=mmap` | `mmap` | `CreateFileMapping` + `MapViewOfFile`; sync = `FlushViewOfFile` + `FlushFileBuffers` |
| `--file-extra-flags=direct` | `O_DIRECT` | `FILE_FLAG_NO_BUFFERING`. Error if block size is not a multiple of the sector size |
| `--file-extra-flags=sync` | `O_SYNC` | `FILE_FLAG_WRITE_THROUGH` |
| `--file-extra-flags=dsync` | `O_DSYNC` | **Error**: no exact analog. Message proposes `sync` |
| `--file-fsync-mode=fsync` | `fsync` | `FlushFileBuffers` |
| `--file-fsync-mode=fdatasync` | `fdatasync` | `NtFlushBuffersFileEx(FLUSH_FLAGS_FILE_DATA_SYNC_ONLY)`. Error if the OS does not support it |
| `--memory-hugetlb` | `shmget(SHM_HUGETLB)` | `VirtualAlloc(MEM_LARGE_PAGES)`. Error if `SeLockMemoryPrivilege` is missing |
| `--forced-shutdown`, `--thread-init-timeout` | `alarm` + `SIGALRM` | Timer-queue timer (`CreateTimerQueueTimer`) that calls the same handler |
| `--firebird-client` | default `libfbclient.so`, `dlopen` | default `fbclient.dll`, `LoadLibraryEx` + `GetProcAddress` |
| `--mysql-socket` | Unix socket | **Error** on Windows (only if the MySQL driver is built) |

Options that need work but have the same meaning on Windows:

- `--thread-stack-size`: stack size parameter of `_beginthreadex`.
- Thread cancel (`pthread_cancel`, `pthread_kill(SIGUSR1)`): no analog. Replace with a stop flag that the report, event-generator and checkpoint threads check after each sleep.
- Lua search path: `HOME` becomes `USERPROFILE`. `DATADIR` is found at run time: `<exe dir>\lua` and `<exe dir>\..\share\sysbench`. `/usr/share/...` paths are skipped.
- Timers: `clock_gettime(CLOCK_MONOTONIC)` becomes `QueryPerformanceCounter`. `nanosleep`/`usleep` become a high-resolution waitable timer.

All error messages use one helper, for example:
`FATAL: --file-extra-flags=dsync is not supported on Windows. Use 'sync' (FILE_FLAG_WRITE_THROUGH).`

## 5. Work steps

Each step is one small commit with a Conventional Commits prefix. The Linux build must pass after each step.

1. **`build:` solution skeleton.** Create `builds\msvc\sysbench.sln`, `sysbench.vcxproj`, `luajit.vcxproj` (Makefile project that runs `msvcbuild.bat static`), `Directory.Build.props` (`FirebirdRoot`, `WithMySQL`, `WithPgSQL`), `config.h`. Add `lua2h.ps1` as a pre-build step. It creates the 5 `*.lua.h` files and `sb_git_sha.h`. Add `gen_fb_c_api.ps1 -FirebirdSrc <path>`: it builds `cloop.exe` from `extern\cloop` with MSVC, runs the `c-header` command, and writes `builds\msvc\gen\include\firebird\fb_c_api.h`. The project takes `ibase.h` from `<FirebirdSrc>\src\include\firebird`.
2. **`refactor:` remove GCC-only syntax in shared code.** Replace `({ ... })` macros with `do { } while (0)` or inline functions. Move the alignment attribute to prefix position with a new macro `SB_CACHELINE_ALIGNED` (works in GCC and MSVC). Map `TLS` to `__declspec(thread)`, `alloca` to `_alloca`, `strcasecmp` to `_stricmp`, `ssize_t` to `SSIZE_T`. Verify on Linux first.
3. **`feat:` `src\win\` compatibility layer.** Files: `sb_win.h`, `sb_win_pthread.c`, `sb_win_time.c`, `sb_win_misc.c` (`basename`, `strerror_r`, page size, `isatty`), `ck_compat\ck_pr.h`, `ck_spinlock.h`, `ck_ring.h`, `ck_cc.h`.
4. **`feat:` core compiles and links.** `sysbench.c`, `sb_thread.c`, `sb_timer.*`, `sb_logger.c`, `sb_lua.c`. Replace `alarm` and thread cancel (see section 4). Add `sysbench.def` with the 38 exported functions for LuaJIT FFI.
5. **`feat:` built-in tests.** `cpu`, `threads`, `mutex` first. Then `memory` (large pages). Then `fileio` with a Windows file layer (`HANDLE`), and the option mapping from section 4. Separate commit: `--file-io-mode=async` with IOCP. Until that commit, `async` stops with the message `--file-io-mode=async is not supported on Windows`.
6. **`feat:` Firebird driver.** `LoadLibraryEx` in place of `dlopen`, default `fbclient.dll`, `Sleep` in place of `usleep`. Include path from `FirebirdRoot`.
7. **`feat:` optional MySQL and PostgreSQL drivers.** Only if needed. Properties `MySQLRoot`, `PgSQLRoot`.
8. **`test:` smoke script `builds\msvc\smoke.ps1`.** Runs `--version`, `cpu`, `memory`, `threads`, `mutex`, `fileio` (prepare/run/cleanup), each error case from section 4, and `oltp_read_write` (prepare/run/cleanup) with a local Firebird 5.
9. **`ci:` Windows job.** `windows-2022` runner in `.github\workflows\ci.yml`: `msbuild builds\msvc\sysbench.sln -p:Configuration=Release -p:Platform=x64`, then the smoke script without the database part.
10. **`docs:`** New `docs\BUILDING_WINDOWS.md`. Update the "Windows native support" paragraph in `FIREBIRD.md` and the option notes in `README.md`.

Build command for the user:

```powershell
msbuild builds\msvc\sysbench.sln -p:Configuration=Release -p:Platform=x64 -p:FirebirdSrc="C:\src\firebird"
```

## 6. Done criteria

- `msbuild` finishes with 0 errors in `Debug|x64` and `Release|x64`, with VS 2022 (v143) and VS 2026 (v145).
- `dumpbin /dependents sysbench.exe` shows no MinGW, Cygwin or MSYS DLL.
- The smoke script passes. `oltp_read_write` runs 60 seconds with 16 threads against Firebird 5 with 0 errors.
- Each option from section 4 works or prints its error. No option is ignored silently.
- Linux: `./autogen.sh && ./configure --with-firebird && make && make check` gives the same result as before.

## 7. Risks and open points

- **v143 is verified in CI, not on the development machine.** Decision of 2026-12-14: the `windows-2022` CI job verifies v143. Local builds use v145 (VS 2026).
  - Reason: the system drive of the development machine has too little free space for the v143 component (about 2.2 GB to install and 0.6 GB to download).
  - To build with v143 locally, install it in the Visual Studio Installer: Modify, Individual components, "MSVC v143 - VS 2022 C++ x64/x86 build tools (v14.44-17.14)".
  - Effect on the step order: the CI job (step 9) moves up, directly after step 4, so each later step is verified with v143.
- **`fb_c_api.h` must be generated on Windows.** Default in this plan: the script `gen_fb_c_api.ps1` with the Firebird source tree (option A). Not verified yet: `cloop` build with MSVC.
  - Option B: copy the header from a Linux Firebird 5 or 6 installation (`include/firebird/fb_c_api.h`) and set the property `FirebirdInclude`.
  - Option C: store a generated copy in the sysbench repository (`third_party\firebird\include`). The build then needs no Firebird sources. Needs a license check: the header is IDPL, sysbench is GPLv2.
  - A header from Firebird 6 has more interface methods than Firebird 5. The driver checks the client version at run time, so this is safe, but the smoke test must run with a Firebird 5 client also.
- **`ck_ring` replacement** is the most sensitive code (lock-free SPMC queue for `--rate`). Plan: port the CK header 1:1 on top of the `Interlocked*` layer, then run a stress run with `--rate`.
- **Sleep precision.** `--rate` needs sleeps below 1 ms. The high-resolution waitable timer needs Windows 10 1803 or later. Older systems get a lower precision.
- **Step 2 changes shared code.** It touches about 40 lines in 10 files. Regression risk on Linux is low but real, so the Linux tests run after this step.
- **Tests.** The `cram` test suite stays Linux-only. Windows has the smoke script only.

## 8. Questions for the user

1. Answered: solution location is `builds\msvc\`.
2. **Open.** Drivers in phase 1: Firebird only (default), or also MySQL and PostgreSQL?
3. Answered: `--file-io-mode=async` is implemented with IOCP, as a separate commit in step 5.
4. Answered: the Firebird source tree has no ready header. New question: option A (generate with `cloop`), B (copy from Linux) or C (store a copy in the repository)?

## 9. Result (2026-12-14)

The plan is done. Commits `1d7730f`..`4988bb1` are in `origin/master` of
IBSurgeon/firebird-sysbench.

| Item | Result |
|---|---|
| Solution | `builds\msvc\sysbench.sln`, Debug and Release, x64, no warnings in sysbench code |
| Local build | Visual Studio 2026 (v145), with the Firebird driver |
| v143 (Visual Studio 2022) | Checked by the `windows-2022` CI job, not locally |
| Smoke test | `builds\msvc\smoke.ps1`: 33 checks, embedded Firebird 5.0.4 |
| Linux | Build and runs on a test VM, plus the CI jobs |
| Docs | `docs\BUILDING_WINDOWS.md` |

Decisions taken without a user answer:

- Header: option A. The build makes `fb_c_api.h` and `impl\iberror_c.h` from
  a Firebird source tree (`-p:FirebirdSrc=...`, 5.0 or later).
- Drivers: Firebird only. MySQL and PostgreSQL are not in the solution.
- `--thread-stack-size` default is `1M` on Windows: the embedded Firebird
  engine fails with a 64K stack.

Bugs found during the port (they also exist on Linux):

- fileio: the random request generator changed `fsynced_file` without a
  lock ("Incorrect file id in request" with many threads), and unlocked a
  mutex that it did not own.
- Firebird driver: an integer parameter was written as 8 bytes into a
  4-byte INTEGER field. This overwrote the NULL flag and 2 bytes after the
  input buffer; a negative value became NULL.
- cpu test: MSVC removed the prime number loop as dead code; a volatile
  read keeps it.

Not done:

- MySQL and PostgreSQL drivers on Windows.
- `--validate=on` with `--file-io-mode=async` (does not work on Linux too).

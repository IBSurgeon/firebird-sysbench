# Building sysbench on Windows (MSVC)

sysbench builds as a native 64-bit Windows program with Microsoft Visual C++.
MinGW, Cygwin and WSL are not needed.

## Requirements

- Visual Studio 2022 or later (or the Build Tools), with the workload
  "Desktop development with C++". The projects use the default toolset of
  the installed Visual Studio (v143 for Visual Studio 2022).
- Windows 10 version 1803 or later, x64.
- Git, to put the commit id into the version string (optional).
- For the Firebird driver: a Firebird source tree, version 5.0 or later
  (see below).

## Build

Open `builds\msvc\sysbench.sln` in Visual Studio and build the `Release|x64`
configuration. From a command prompt:

```
msbuild builds\msvc\sysbench.sln -m -p:Configuration=Release -p:Platform=x64
```

The result is `builds\msvc\bin\Release\sysbench.exe`. The bundled Lua
scripts are copied to `builds\msvc\bin\Release\lua\`. To install sysbench,
copy `sysbench.exe` and the `lua` directory to one directory.

The build compiles the bundled LuaJIT in a copy under `builds\msvc\obj`, so
the source tree stays clean. Concurrency Kit is not compiled: the MSVC build
uses small replacements for the parts that sysbench needs
(`src\win\include`).

## Firebird driver

The driver needs the C header of the Firebird object-oriented API,
`firebird/fb_c_api.h`. The Windows kits of Firebird do not have it. The
build makes it from the Firebird sources: it compiles the `cloop` tool and
runs it on `FirebirdInterface.idl`.

```
git clone --depth 1 --branch v5.0.4 https://github.com/FirebirdSQL/firebird.git C:\src\firebird
msbuild builds\msvc\sysbench.sln -m -p:Configuration=Release -p:Platform=x64 -p:FirebirdSrc=C:\src\firebird
```

| Property | Meaning |
|---|---|
| `FirebirdSrc` | Firebird source tree. Enables the driver. |
| `FirebirdInclude` | Directory with `ibase.h` and `firebird\fb_c_api.h` (for example from a Linux installation). Use it in place of `FirebirdSrc`. |
| `WithFirebird` | `true` or `false`. Default: `true` if one of the two properties above is set. |

Set a property on the command line, as an environment variable, or in
`builds\msvc\local.props` (not in git):

```xml
<Project xmlns="http://schemas.microsoft.com/developer/msbuild/2003">
  <PropertyGroup>
    <FirebirdSrc>C:\src\firebird</FirebirdSrc>
  </PropertyGroup>
</Project>
```

At run time the driver loads `fbclient.dll`. Windows looks for it in the
directory of `sysbench.exe` and in `PATH`. To use another file:

```
sysbench oltp_read_write --db-driver=firebird --firebird-client=C:\Firebird\fbclient.dll ...
```

The MySQL and PostgreSQL drivers are not in the solution.

## Test

```
powershell -ExecutionPolicy Bypass -File builds\msvc\smoke.ps1
powershell -ExecutionPolicy Bypass -File builds\msvc\smoke.ps1 -FirebirdHome C:\Firebird
```

The script runs the cpu, memory, threads, mutex and fileio tests and a Lua
script. With `-FirebirdHome` (the root of a Firebird 5 kit) it also runs the
OLTP scripts with the embedded engine. It needs no Firebird server.

## Differences from Linux

| Option | Windows |
|---|---|
| `--file-io-mode=sync` | `ReadFile` / `WriteFile` with a file offset |
| `--file-io-mode=async` | Overlapped I/O with an I/O completion port for each thread. Windows has no asynchronous flush, so an fsync request runs at once. |
| `--file-io-mode=mmap` | `CreateFileMapping` / `MapViewOfFile` |
| `--file-extra-flags=direct` | `FILE_FLAG_NO_BUFFERING`. The block size must be a multiple of the disk sector size, or the test stops with "Invalid argument". |
| `--file-extra-flags=sync` | `FILE_FLAG_WRITE_THROUGH` |
| `--file-extra-flags=dsync` | Error. Windows has no flag with this meaning; use `sync`. |
| `--file-fsync-mode=fsync` | `FlushFileBuffers` |
| `--file-fsync-mode=fdatasync` | `NtFlushBuffersFileEx` with `FLUSH_FLAGS_FILE_DATA_SYNC_ONLY`. Error if the file system does not support it. |
| `--memory-hugetlb=on` | `VirtualAlloc` with `MEM_LARGE_PAGES`. The account needs the "Lock pages in memory" privilege; without it the test stops with an error. |
| `--thread-stack-size` | Default is `1M` (Linux: `64K`). The embedded Firebird engine fails with a 64K stack. |
| `--firebird-client` | Default is `fbclient.dll` (Linux: `libfbclient.so`) |

Other notes:

- `--validate=on` does not work with `--file-io-mode=async`. This is the
  same on Linux: the test checks the buffer before the read is complete.
- Lua scripts are found in the current directory, in the directory of
  `sysbench.exe`, in its `lua` subdirectory, and in the directories of
  `LUA_PATH`.
- A time limit uses a timer queue timer in place of `SIGALRM`.
- Fatal errors of the C runtime go to the standard error stream. sysbench
  does not open message boxes.

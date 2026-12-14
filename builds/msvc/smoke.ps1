# Smoke test of the MSVC build of sysbench.
#
#   powershell -ExecutionPolicy Bypass -File builds\msvc\smoke.ps1
#   powershell -ExecutionPolicy Bypass -File builds\msvc\smoke.ps1 -Configuration Debug
#   powershell -ExecutionPolicy Bypass -File builds\msvc\smoke.ps1 -FirebirdHome "C:\Firebird-5.0"
#
# -FirebirdHome is the root directory of a Firebird 5 kit (fbclient.dll,
# isql.exe, plugins\engine13.dll). The test then creates a database in the
# work directory and runs oltp_read_write with the embedded engine. It needs
# no Firebird server and no password.
#
# The exit code is the number of failed checks.

param(
  [string] $Configuration = 'Release',
  [string] $FirebirdHome = '',
  [string] $WorkDir = ''
)

$ErrorActionPreference = 'Stop'

$exe = Join-Path $PSScriptRoot "bin\$Configuration\sysbench.exe"
if (-not (Test-Path $exe)) { throw "'$exe' is missing. Build the solution first." }

if ($WorkDir -eq '') { $WorkDir = Join-Path $env:TEMP "sysbench-smoke-$PID" }
New-Item -ItemType Directory -Force $WorkDir | Out-Null

$script:failed = 0
$script:passed = 0

# Run a program. Returns its exit code and its output (stdout and stderr).
function Invoke-Program([string] $Program, [string[]] $Arguments, [hashtable] $Environment = @{}) {
  $info = New-Object System.Diagnostics.ProcessStartInfo
  $info.FileName = $Program
  $info.Arguments = ($Arguments | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }) -join ' '
  $info.WorkingDirectory = $WorkDir
  $info.UseShellExecute = $false
  $info.RedirectStandardOutput = $true
  $info.RedirectStandardError = $true
  $info.RedirectStandardInput = $true
  foreach ($key in $Environment.Keys) { $info.EnvironmentVariables[$key] = $Environment[$key] }

  $process = [System.Diagnostics.Process]::Start($info)
  $process.StandardInput.Close()
  $stderr = $process.StandardError.ReadToEndAsync()
  $stdout = $process.StandardOutput.ReadToEnd()
  $process.WaitForExit()

  return [pscustomobject] @{ Code = $process.ExitCode; Text = $stdout + $stderr.Result }
}

# Run sysbench and check the exit code and a pattern in the output.
#   -Fails: the run must fail (exit code 1) and print the pattern.
function Test-Sysbench([string] $Name, [string[]] $Arguments, [string] $Pattern = '', [switch] $Fails) {
  $result = Invoke-Program $exe $Arguments
  $wanted = if ($Fails) { 1 } else { 0 }
  $ok = ($result.Code -eq $wanted) -and (($Pattern -eq '') -or ($result.Text -match $Pattern))

  if ($ok) {
    $script:passed++
    Write-Host ("  ok    {0}" -f $Name)
  } else {
    $script:failed++
    Write-Host ("  FAIL  {0} (exit code {1}, expected {2})" -f $Name, $result.Code, $wanted)
    Write-Host ("        sysbench " + ($Arguments -join ' '))
    ($result.Text -split "`n" | Select-Object -Last 15) | ForEach-Object { Write-Host "        $_" }
  }
}

Write-Host "sysbench smoke test: $exe"

Write-Host 'General'
Test-Sysbench 'version' @('--version') '^sysbench \d'
Test-Sysbench 'help' @('--help') 'Compiled-in tests'
Test-Sysbench 'unknown option is refused' @('cpu', '--no-such-option=1', 'run') 'invalid option' -Fails

Write-Host 'Built-in tests'
Test-Sysbench 'cpu' @('cpu', '--threads=4', '--time=2', 'run') 'events per second'
Test-Sysbench 'cpu, event limit' @('cpu', '--threads=2', '--events=500', '--time=0', 'run') 'total number of events:\s+500\b'
Test-Sysbench 'cpu, rate limit and reports' @('cpu', '--threads=2', '--time=3', '--rate=100', '--report-interval=1', 'run') '\[ 2s \]'
Test-Sysbench 'cpu, histogram' @('cpu', '--events=500', '--time=0', '--histogram', 'run') 'Latency histogram'
Test-Sysbench 'memory, global' @('memory', '--threads=4', '--time=2', 'run') 'MiB transferred'
Test-Sysbench 'memory, local random read' @('memory', '--threads=2', '--time=2', '--memory-scope=local', '--memory-oper=read', '--memory-access-mode=rnd', 'run') 'MiB transferred'
Test-Sysbench 'threads' @('threads', '--threads=8', '--time=2', 'run') 'total number of events'
Test-Sysbench 'mutex' @('mutex', '--threads=8', '--mutex-num=256', '--mutex-locks=10000', '--mutex-loops=100', 'run') 'total number of events:\s+8\b'

# Large pages need a privilege that most accounts do not have. Both results
# are correct: a run in large pages, or a clear error message.
$result = Invoke-Program $exe @('memory', '--threads=1', '--time=1', '--memory-block-size=2M', '--memory-hugetlb=on', 'run')
if (($result.Code -eq 0) -or ($result.Text -match 'large pages')) {
  $script:passed++
  $how = if ($result.Code -eq 0) { 'allocated' } else { 'refused with a clear error' }
  Write-Host "  ok    memory, large pages ($how)"
} else {
  $script:failed++
  Write-Host "  FAIL  memory, large pages (exit code $($result.Code))"
  Write-Host $result.Text
}

Write-Host 'Lua'
$lua = Join-Path $WorkDir 'smoke.lua'
[System.IO.File]::WriteAllText($lua, @'
local ffi = require("ffi")

function event()
   local n = sysbench.rand.uniform(1, 100)
   assert(n >= 1 and n <= 100)
   assert(#sysbench.rand.string("###-@@@") == 7)
   assert(ffi.sizeof("int64_t") == 8)
end
'@)
Test-Sysbench 'Lua script with FFI calls' @($lua, '--threads=2', '--events=2000', '--time=0', 'run') 'total number of events:\s+2000\b'
Test-Sysbench 'bundled OLTP script, help' @('oltp_read_write', 'help') 'table_size'

Write-Host 'fileio'
$fio = @('fileio', '--file-num=4', '--file-total-size=32M')
Test-Sysbench 'prepare' ($fio + @('--validate=on', 'prepare')) 'bytes written'
# The validation runs go first: the runs without --validate write blocks
# that have no checksum.
Test-Sysbench 'sync, random read/write, validate' ($fio + @('--file-test-mode=rndrw', '--threads=2', '--time=2', '--validate=on', 'run')) 'read:\s+IOPS=[1-9]'
Test-Sysbench 'mmap, random read/write, validate' ($fio + @('--file-test-mode=rndrw', '--threads=2', '--time=2', '--file-io-mode=mmap', '--validate=on', 'run')) 'read:\s+IOPS=[1-9]'
Test-Sysbench 'sync, sequential read, validate' ($fio + @('--file-test-mode=seqrd', '--time=2', '--validate=on', 'run')) 'read:\s+IOPS=[1-9]'
Test-Sysbench 'async (IOCP), random read/write' ($fio + @('--file-test-mode=rndrw', '--threads=4', '--time=2', '--file-io-mode=async', 'run')) 'write:\s+IOPS=[1-9]'
Test-Sysbench 'async (IOCP), direct, fdatasync' ($fio + @('--file-test-mode=rndrw', '--threads=2', '--time=2', '--file-io-mode=async', '--file-extra-flags=direct', '--file-fsync-mode=fdatasync', 'run')) 'fsync:\s+IOPS=[1-9]'
Test-Sysbench 'direct (FILE_FLAG_NO_BUFFERING)' ($fio + @('--file-test-mode=rndwr', '--time=2', '--file-extra-flags=direct', '--file-block-size=4096', 'run')) 'write:\s+IOPS=[1-9]'
Test-Sysbench 'sync flag (FILE_FLAG_WRITE_THROUGH)' ($fio + @('--file-test-mode=rndwr', '--time=2', '--file-extra-flags=sync', 'run')) 'write:\s+IOPS=[1-9]'
Test-Sysbench 'fdatasync' ($fio + @('--file-test-mode=rndwr', '--time=2', '--file-fsync-mode=fdatasync', '--file-fsync-freq=10', 'run')) 'fsync:\s+IOPS=[1-9]'
Test-Sysbench 'fsync after each write' ($fio + @('--file-test-mode=seqrewr', '--time=2', '--file-fsync-all=on', 'run')) 'fsync:\s+IOPS=[1-9]'
Test-Sysbench 'mmap, sequential write' ($fio + @('--file-test-mode=seqwr', '--time=2', '--file-io-mode=mmap', 'run')) 'write:\s+IOPS=[1-9]'
Test-Sysbench 'dsync flag is refused' ($fio + @('--file-test-mode=rndwr', '--time=1', '--file-extra-flags=dsync', 'run')) 'no flag with the meaning of O_DSYNC' -Fails
Test-Sysbench 'direct with a wrong block size is refused' ($fio + @('--file-test-mode=rndwr', '--time=1', '--file-extra-flags=direct', '--file-block-size=1000', 'run')) 'Invalid argument' -Fails
Test-Sysbench 'cleanup' ($fio + @('cleanup')) 'Removing test files'

if ($FirebirdHome -ne '') {
  Write-Host 'Firebird (embedded engine)'

  $client = Join-Path $FirebirdHome 'fbclient.dll'
  $isql = Join-Path $FirebirdHome 'isql.exe'
  foreach ($p in $client, $isql) { if (-not (Test-Path $p)) { throw "'$p' is missing." } }

  $database = Join-Path $WorkDir 'sbtest.fdb'
  if (Test-Path $database) { Remove-Item $database -Force }

  # No host in the connection string: fbclient.dll loads the engine into
  # the process. The embedded engine does not check the password.
  $createSql = Join-Path $WorkDir 'create.sql'
  [System.IO.File]::WriteAllText($createSql, "create database '$database' page_size 8192;`n", (New-Object System.Text.ASCIIEncoding))
  $created = Invoke-Program $isql @('-q', '-b', '-i', $createSql) @{ ISC_USER = 'SYSDBA' }
  if (($created.Code -ne 0) -or -not (Test-Path $database)) {
    throw "Cannot create '$database' (isql exit code $($created.Code)):`n$($created.Text)"
  }

  $oltp = @('--db-driver=firebird', "--firebird-db=$database", "--firebird-client=$client", '--tables=2', '--table-size=2000')
  Test-Sysbench 'oltp_read_write prepare' (@('oltp_read_write') + $oltp + @('prepare')) "Creating a secondary index on 'sbtest2'"
  Test-Sysbench 'oltp_read_write run, 4 threads' (@('oltp_read_write') + $oltp + @('--threads=4', '--time=5', '--report-interval=1', 'run')) 'transactions:\s+[1-9]\d*'
  Test-Sysbench 'oltp_read_only run, 4 threads' (@('oltp_read_only') + $oltp + @('--threads=4', '--time=3', 'run')) 'transactions:\s+[1-9]\d*'
  Test-Sysbench 'oltp_read_write cleanup' (@('oltp_read_write') + $oltp + @('cleanup')) 'Dropping table'
  Test-Sysbench 'wrong client library is refused' (@('oltp_read_write') + $oltp + @('--firebird-client=no-such-client.dll', '--time=1', 'run')) '--firebird-client=PATH' -Fails
} else {
  Write-Host 'Firebird: skipped (no -FirebirdHome)'
}

Remove-Item $WorkDir -Recurse -Force -ErrorAction SilentlyContinue

Write-Host ''
Write-Host "$($script:passed) passed, $($script:failed) failed"
exit $script:failed

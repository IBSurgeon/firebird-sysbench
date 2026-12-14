# Firebird 5: write scaling from 1 to 8 threads

This document answers the roadmap item "Write scaling past 2 threads" of
`FIREBIRD.md`: on Firebird 5, `oltp_update_*` and `oltp_delete` grow from
1 to 2 threads and then stop, while MariaDB and PostgreSQL continue to grow
(see `BENCHMARK_RESULTS.md`). The question was: is this the cost of the
driver or a concurrency limit of the engine?

**Date:** 2026-12-14

## Answer

1. **The limit is the disk. It is not the driver and not the concurrency of
   the engine.** With Forced Writes ON, Firebird makes 4 to 8 synchronous
   page writes for each transaction. The test device does about 5,300 to
   5,500 such writes per second, and more threads do not increase this
   number. TPS stops there.
2. **The driver is not the limit.** The same driver and the same server
   give 5,800 to 7,700 TPS on one thread when Forced Writes is OFF. This is
   11 to 14 times more than with Forced Writes ON. sysbench uses 0.03 to
   0.08 CPU cores in the durable runs.
3. **The engine scales when it does not wait for the disk.** With Forced
   Writes OFF, TPS grows 3.0 to 3.6 times from 1 to 4 threads. In the
   durable runs the server uses only 0.2 to 0.4 CPU cores.
4. **MariaDB and PostgreSQL scale because commits share a log flush (group
   commit).** In an earlier measurement on the same host, MariaDB with
   `innodb_flush_log_at_trx_commit = 1` needed 0.13 log flushes for each
   transaction at 16 threads. Firebird 5 has no group commit: each
   transaction pays for its own synchronous page writes.

## Environment

| Item | Value |
|---|---|
| CPU | AMD Ryzen 5 5600G (6 cores, 12 threads), Linux 6.8, LXD container |
| Disk | Consumer NVMe without power-loss protection, ext4 |
| Server | Firebird 5.0.4.1812 SuperServer on 6 logical CPUs; sysbench on the other 6 |
| Database | 4 tables x 1,000,000 rows, page size 16 KB, 1.06 GB; a new copy for each run |
| Page cache | `DefaultDbCachePages = 8192` (128 MB); the file system cache is in use (no `O_DIRECT`) |
| Forced Writes ON | the database file has `O_DSYNC` (fd flags `02110002`) |
| Forced Writes OFF | no sync flag (`02100002`); Firebird calls no `fsync` (`MaxUnflushedWrites = -1`) |
| sysbench | this repository, TCP 127.0.0.1; garbage collection works during the runs |
| Runs | warm-up 10 s, 20 s measured, 2 runs for each cell; the tables show the average. 48 runs, no errors. |

The number of page writes comes from `MON$IO_STATS` of the database
(difference between the start and the end of a run). CPU use comes from
`/proc/<pid>/stat` of the server and from the `time` of sysbench.

## Results

### Forced Writes ON (TPS)

| Workload | 1 thread | 2 | 4 | 8 | Page writes for each transaction (1 -> 8 threads) |
|---|---:|---:|---:|---:|---|
| oltp_update_non_index | 501 | 742 | 1,003 | 1,079 | 6.0 -> 5.1 |
| oltp_update_index | 467 | 684 | 743 | 790 | 8.1 -> 6.9 |
| oltp_delete | 675 | 997 | 1,308 | 1,382 | 4.4 -> 3.9 |
| Synchronous page writes per second | 3,000-3,760 | 4,170-5,080 | 5,230-5,250 | 5,430-5,510 | |
| Server CPU, cores | 0.18-0.19 | 0.26-0.28 | 0.30-0.37 | 0.33-0.42 | |
| sysbench CPU, cores | 0.03 | 0.04-0.06 | 0.05-0.07 | 0.05-0.08 | |

The number of synchronous writes per second is the same for the three
workloads and stops at about 5,300 to 5,500. TPS = writes per second /
page writes for each transaction. `oltp_update_index` writes the most
pages, so it stops first (at 2 threads).

### Forced Writes OFF (TPS)

| Workload | 1 thread | 2 | 4 | 8 | Server CPU, cores (1 -> 8 threads) |
|---|---:|---:|---:|---:|---|
| oltp_update_non_index | 5,828 | 9,964 | 20,717 | 24,442 | 0.9 -> 4.7 |
| oltp_update_index | 6,629 | 11,514 | 19,959 | 20,095 | 1.1 -> 4.5 |
| oltp_delete | 7,661 | 13,827 | 24,577 | 28,384 | 1.0 -> 5.0 |

At 8 threads the 6 server CPUs are almost full, so the growth stops for a
different reason.

## Why the synchronous writes do not scale

- All page writes go to one database file. The device makes each
  synchronous write durable with a cache flush, and it does the flushes one
  at a time. `fio` on the same file system (16 KB random writes with
  `O_DIRECT | O_DSYNC`) gave 3,360 writes per second with 1 writer and
  3,713 in total with 4 writers.
- Each transaction writes the header page at its start and the transaction
  inventory page (TIP) at its commit. These are single pages for all
  threads. A thread holds the page latch during the synchronous write, so
  the other threads wait in a queue.
- The data, index and pointer pages add 2 to 6 more writes. Garbage
  collection of the old record version is a part of them.

## Differences from `BENCHMARK_RESULTS.md`

- The numbers there stop at 2 threads (for example `oltp_update_index`
  316 / 524 / 527). Here the stop is at 2 to 4 threads. The position of the
  stop depends on the flush rate of the device; that benchmark ran on WSL2.
- There `oltp_update_non_index` decreases at 4 threads (373 -> 212). These
  runs do not show a decrease. The cause of that decrease was not found.
  Possible causes: the driver of that time (see the note at the top of
  `BENCHMARK_RESULTS.md`), 10-second runs on one shared dataset, or
  run-to-run spread.
- The page size is 16 KB here and 8 KB there.

## Limits

- One host and one consumer NVMe. On storage with fast flushes the limit is
  higher.
- 20-second runs, 2 runs for each cell. The spread is below 6 % in most
  cells. It is larger for `oltp_update_non_index` with Forced Writes OFF at
  1 and 2 threads (6,878 / 4,777 and 12,536 / 7,393 TPS).
- MariaDB and PostgreSQL were not measured again in this test. PostgreSQL
  was not profiled; the statement about its shared log flush comes from its
  design (write-ahead log), not from a measurement here.

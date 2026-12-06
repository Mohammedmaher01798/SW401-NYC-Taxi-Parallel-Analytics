# Phase 2 – Bonus: TCP Query Service with Client Timeout

Code:
* [`src/query_server.cpp`](../src/query_server.cpp)
* [`src/query_client.cpp`](../src/query_client.cpp)
* [`src/net_common.h`](../src/net_common.h)

Demo script: [`scripts/phase2/run_rpc_demo.sh`](../scripts/phase2/run_rpc_demo.sh)

## 1. What is exposed

The MPI program writes its final per-(zone, hour) table with `--out`. `query_server` loads that table and answers one-line text requests over TCP, in a request/reply style like the Lab 6/7 RPC exercises. Each request is a single line, and the server sends a single line back:

| Request | Reply |
|---|---|
| `PING` | `PONG` |
| `GET <zone> <hour>` | `OK zone=.. hour=.. trips=.. avg_distance=.. total_fare=.. total_revenue=.. avg_tip_pct=.. avg_fare_per_mile=.. anomalies=..` or `NOTFOUND` |
| `TOP <k>` | the k (zone, hour) bins with the most z-score anomalies |
| `STATS` | number of bins, trips, revenue, anomalies |

`STATS` revenue is summed from the per-bin values, which the table stores rounded to 2 decimals. It can therefore differ from the MPI checksum in the last cent.

The server is iterative: it serves one client at a time, which is enough for a query demo. `--delay-ms N` makes it sleep before every reply, to play a slow server.

## 2. Client timeout

`query_client` puts one deadline (`--timeout-ms`, default 2000 ms) on the whole call. The deadline covers three steps:
* a non-blocking `connect` followed by `select`;
* sending the request;
* waiting for the reply line with `select` on the remaining time.

If the deadline passes, the client stops waiting and reports `TIMEOUT`. It also reports which step it was in: `connect` or `reply`.

Every call prints one line: `RESULT,status=OK|TIMEOUT|REFUSED|CLOSED|ERROR,phase=..,elapsed_ms=..,reply=..`

## 3. Experiment

`run_rpc_demo.sh` runs five scenarios against the same table:

| Scenario | What happens to the server | What the client can observe |
|---|---|---|
| A. normal | answers in a few ms | `OK` |
| B. slow | `--delay-ms 3000` | 2 s timeout → `TIMEOUT`, 5 s timeout → `OK` |
| C. frozen | process stopped with `SIGSTOP` (alive, never answers) | `TIMEOUT`; after `SIGCONT` → `OK` again |
| D. crashed (process killed) | `kill -9` before the request | `REFUSED` (see below) |
| E. crashed mid-request | killed 1 s into a 3 s reply | `CLOSED` (see below) |

Results: see `results/phase2/rpc_demo.log`, which the script writes.

## 4. Why a client cannot tell a slow server from a crashed one

The client only sees **the absence of a reply before its deadline**. Many different situations produce exactly the same silence:
* the server is busy or slow (scenario B);
* the server process is hung or paused (scenario C);
* the server machine crashed or lost power;
* the network dropped or delayed the request or the reply.

In an asynchronous network there is no upper bound on message delay or processing time. So no timeout value can prove that the server is dead: a reply might still arrive one millisecond later. This is also why the timed-out request in scenario B was still executed by the server after the client gave up. A client that retries could therefore make the server do the work twice. The request is safe to retry only if it is idempotent, which `GET` is.

Scenarios D and E look distinguishable only because the server's **operating system** is still alive:
* in D, the kernel answers the `connect` with a reset (`REFUSED`);
* in E, the kernel closes the dead process's socket (`CLOSED`).

If the whole machine crashes, or the network is partitioned, nothing answers at all. The client then sees the same `TIMEOUT` as in B and C. So in general a timeout means "no answer yet", never "the server is dead". Failure detection with timeouts is always a guess: it trades fast detection against falsely declaring a slow server dead.

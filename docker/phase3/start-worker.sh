#!/usr/bin/env bash
set -euo pipefail

# Each worker runs both services, so stopping one worker demonstrates both:
# 1) a lost DataNode (HDFS block re-replication), and
# 2) a lost NodeManager (YARN task retry).
hdfs datanode &
HDFS_PID=$!
yarn nodemanager &
YARN_PID=$!

cleanup() {
    kill "$HDFS_PID" "$YARN_PID" 2>/dev/null || true
    wait "$HDFS_PID" 2>/dev/null || true
    wait "$YARN_PID" 2>/dev/null || true
}
trap cleanup EXIT INT TERM

# If either daemon exits, make the container exit so Compose can report failure.
wait -n "$HDFS_PID" "$YARN_PID"

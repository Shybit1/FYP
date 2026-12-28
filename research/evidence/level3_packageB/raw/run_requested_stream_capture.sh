#!/bin/bash
set -euo pipefail
SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
unshare --net --map-root-user bash -c '
  set -euo pipefail
  ip link set lo up
  ip -brief addr > '"$SCRIPT_DIR"'/namespace_addresses_requested.txt
  ip route > '"$SCRIPT_DIR"'/namespace_routes_requested.txt
  '"$SCRIPT_DIR"'/arducopter_sitl -w -S -I0 --model quad --speedup 1 --home 51.5,-2.5,584,0 > '"$SCRIPT_DIR"'/sitl_startup_requested.log 2>&1 &
  sitl_pid=$!
  echo "$sitl_pid" > '"$SCRIPT_DIR"'/sitl_pid_requested.txt
  trap "kill $sitl_pid 2>/dev/null || true; wait $sitl_pid 2>/dev/null || true" EXIT
  sleep 3
  ss -ltnup > '"$SCRIPT_DIR"'/namespace_sockets_requested.txt
  /tmp/packageb-capture-venv/bin/python '"$SCRIPT_DIR"'/capture_requested_streams.py
'

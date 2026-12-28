#!/bin/bash
set -euo pipefail
unshare --net --map-root-user bash -c '
  set -euo pipefail
  ip link set lo up
  ip -brief addr > /workspaces/FYP/research/evidence/level3_packageB/raw/namespace_addresses.txt
  ip route > /workspaces/FYP/research/evidence/level3_packageB/raw/namespace_routes.txt
  /tmp/packageb/ardupilot/build/sitl/bin/arducopter -w -S -I0 --model quad --speedup 1 --home 51.5,-2.5,584,0 > /workspaces/FYP/research/evidence/level3_packageB/raw/sitl_startup.log 2>&1 &
  sitl_pid=$!
  echo "$sitl_pid" > /workspaces/FYP/research/evidence/level3_packageB/raw/sitl_pid.txt
  trap "kill $sitl_pid 2>/dev/null || true; wait $sitl_pid 2>/dev/null || true" EXIT
  sleep 3
  ss -ltnup > /workspaces/FYP/research/evidence/level3_packageB/raw/namespace_sockets.txt
  /tmp/packageb/sitl-venv/bin/python /workspaces/FYP/research/evidence/level3_packageB/raw/capture_passive.py
'

#!/usr/bin/env bash
set -euo pipefail
container=$(docker run -d -p 127.0.0.1:19091:9091 \
    -e PUID=1000 -e PGID=1000 -e TZ=Etc/UTC "$1")
trap 'docker logs "$container"; docker rm -fv "$container"' EXIT
base=http://127.0.0.1:19091/transmission
curl -fsS --retry 30 --retry-delay 2 --retry-all-errors "$base/web/" -o /dev/null
session=$(curl -sS -D - -o /dev/null "$base/rpc" |
    awk 'tolower($1) == "x-transmission-session-id:" {gsub(/\r/, "", $2); print $2}')
test -n "$session"
curl -fsS -H "X-Transmission-Session-Id: $session" -H 'Content-Type: application/json' \
    --data '{"method":"session-get"}' "$base/rpc" | jq -e '.result == "success"'

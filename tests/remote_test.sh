#!/bin/sh
# Unattended SW2NES test on the console (same idea as SW2PS2's tests/remote_test.sh).
#   tests/remote_test.sh [--bootstrap|--reuse] [--switch IP] [--port 6700] runs.json
# runs.json: the request without testId/nro, e.g.
#   {"game": "Super Mario Bros 3 (U) (PRG 0).nes", "slot": 99, "agent": true,
#    "runs": [{"shader": 3, "tvBorder": 19, "curve": 2}, {"shader": 3, "tvBorder": 19, "curve": 0}]}
# --bootstrap: hbmenu's NetLoader is open; the build is sent with nxlink and becomes the waiting agent.
# (default)    the agent is waiting: the build goes to /switch/sw2nes/sw2nes-test-{a,b}.nro (alternating,
#              the running one is locked) and the agent hands over to it.
# --reuse:     run the request in the build that is already waiting.
# Results: build-test/<id>/log.txt and the run screenshots. Release NROs are never touched.
set -e
cd "$(dirname "$0")/.."
IP=${SWITCH_IP:-192.168.1.26}; PORT=${FTP_PORT:-6700}; MODE=handover
NRO=${NRO:-hbmenu/sw2nes-test.nro}
while [ "$#" -gt 0 ]; do
  case "$1" in
    --switch) IP=$2; shift 2 ;;
    --port) PORT=$2; shift 2 ;;
    --bootstrap) MODE=bootstrap; shift ;;
    --reuse) MODE=reuse; shift ;;
    *) break ;;
  esac
done
REQ=${1:?runs.json}
ROOT="ftp://$IP:$PORT"; FTP="$ROOT/switch/sw2nes"
id="$(date +%Y%m%d%H%M%S)"
out="build-test/$id"; mkdir -p "$out"
T=/opt/devkitpro/tools/bin

if [ "$MODE" != bootstrap ]; then
  b1=$(curl -fsS --max-time 8 "$FTP/autotest.heartbeat" 2>/dev/null || true); sleep 3
  b2=$(curl -fsS --max-time 8 "$FTP/autotest.heartbeat" 2>/dev/null || true)
  if [ -z "$b2" ] || [ "$b1" = "$b2" ]; then echo "No waiting SW2NES test agent (open NetLoader and use --bootstrap)." >&2; exit 1; fi
fi
target=
if [ "$MODE" = handover ]; then
  last=$(cat build-test/.remote-nro 2>/dev/null || echo b)
  if [ "$last" = a ]; then name=b; else name=a; fi
  remote="sw2nes-test-$name.nro"
  curl -fsS --max-time 180 -T "$NRO" "$FTP/$remote.new"
  curl -fsS --max-time 180 "$FTP/$remote.new" -o "$out/readback.nro"
  if [ "$(shasum -a 256 < "$NRO")" != "$(shasum -a 256 < "$out/readback.nro")" ]; then echo "Upload read-back differs." >&2; exit 1; fi
  rm -f "$out/readback.nro"
  curl -fsS --max-time 8 -Q "DELE /switch/sw2nes/$remote" "$ROOT/" >/dev/null 2>&1 || true
  curl -fsS --max-time 8 -Q "RNFR /switch/sw2nes/$remote.new" -Q "RNTO /switch/sw2nes/$remote" "$ROOT/" >/dev/null
  echo "$name" > build-test/.remote-nro
  sleep 2
  target="\"nro\": \"$remote\", "
fi
python3 - "$REQ" "$id" "$target" > "$out/autotest.json" <<'EOF'
import json, sys
r = json.load(open(sys.argv[1])); r["testId"] = sys.argv[2]; r.setdefault("agent", True)
s = json.dumps(r)
if sys.argv[3]: s = "{" + sys.argv[3] + s[1:]
print(s)
EOF
n=$(python3 -c 'import json,sys; print(len(json.load(open(sys.argv[1]))["runs"]))' "$out/autotest.json")
curl -fsS --max-time 8 -Q "DELE /switch/sw2nes/autotest.finished" "$ROOT/" >/dev/null 2>&1 || true
curl -fsS --max-time 10 -T "$out/autotest.json" "$FTP/autotest.upload"
curl -fsS --max-time 10 -Q "RNFR /switch/sw2nes/autotest.upload" -Q "RNTO /switch/sw2nes/autotest.json" "$ROOT/" >/dev/null
if [ "$MODE" = bootstrap ] && ! "$T/nxlink" -a "$IP" -p sw2nes/sw2nes-test-boot.nro "$NRO"; then
  # (no request left behind: the next normal start of the test build would run it)
  curl -fsS --max-time 8 -Q "DELE /switch/sw2nes/autotest.json" "$ROOT/" >/dev/null 2>&1 || true
  echo "NetLoader did not answer." >&2; exit 1
fi
limit=$(( n * 30 + 90 )); waited=0
while [ $waited -lt $limit ]; do
  sleep 4; waited=$((waited + 4))
  marker=$(curl -fsS --max-time 8 "$FTP/autotest.finished" 2>/dev/null || true)
  case "$marker" in
    "done $id") break ;;
    "cannot"*) echo "$marker" >&2; exit 1 ;;
  esac
done
if [ "$marker" != "done $id" ]; then echo "TIMEOUT after ${limit}s" >&2; curl -sS --max-time 20 "$FTP/log.txt" -o "$out/log.txt" || true; tail -5 "$out/log.txt" 2>/dev/null; exit 1; fi
curl -fsS --max-time 60 "$FTP/log.txt" -o "$out/log.txt"
i=0
while [ $i -lt "$n" ]; do
  f=$(printf 'test-%s-run%02d.png' "$id" "$i")
  curl -fsS --max-time 60 "$FTP/screenshots/$f" -o "$out/$f" || echo "missing $f" >&2
  curl -fsS --max-time 8 -Q "DELE /switch/sw2nes/screenshots/$f" "$ROOT/" >/dev/null 2>&1 || true
  i=$((i + 1))
done
grep -E "^SW2NES|autotest: (request|picture|run [0-9]+ result)" "$out/log.txt" || tail -20 "$out/log.txt"
echo "results: $out"

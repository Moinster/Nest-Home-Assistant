#!/usr/bin/env bash
# End-to-end over a real MQTT broker (Mosquitto in Docker): the app (PC build, sim backend)
# and its discovery, with and without the Nest HA Hub integration's flag
# (nest_ha/<node>/system/integration, docs/integration.md). No Nest or HA involved.
#   scripts/test-mqtt.sh
set -u    # (no pipefail: grep closing a pipe early is not a failure here)
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE=nest-ha-toolchain
NET=nest-ha-e2e
BROKER=nest-ha-e2e-broker
APP=nest-ha-e2e-app
export MSYS_NO_PATHCONV=1
if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then docker build -t "$IMAGE" "$ROOT/toolchain"; fi
cleanup() { docker rm -f "$APP" "$BROKER" >/dev/null 2>&1; docker network rm "$NET" >/dev/null 2>&1; }
trap cleanup EXIT
cleanup

# PC build of the app into app/build/e2e/ (gitignored).
docker run --rm -v "$ROOT/app:/work" "$IMAGE" bash -c '
  set -e
  mkdir -p /tmp/app && cp -r /work/src /work/third_party /work/Makefile /tmp/app/ && cd /tmp/app
  make >/dev/null 2>&1
  mkdir -p /work/build/e2e && cp build/nest-ha /work/build/e2e/' || { echo "build failed"; exit 1; }

docker network create "$NET" >/dev/null
docker run -d --name "$BROKER" --network "$NET" eclipse-mosquitto:2 mosquitto -c /mosquitto-no-auth.conf >/dev/null

FAIL=0; PASS=0
check() { if eval "$1"; then PASS=$((PASS + 1)); else FAIL=$((FAIL + 1)); echo "FAIL: $2"; fi; }
sub() { docker exec "$BROKER" mosquitto_sub -t "$1" -v --retained-only -W 1 2>/dev/null; }
pub() { docker exec "$BROKER" mosquitto_pub -t nest_ha/e2e/system/integration "$@" -r; }
configs() { sub "homeassistant/#" | grep -c "/config {"; }
info() { sub nest_ha/e2e/system/info; }
start() {
    docker run -d --name "$APP" --network "$NET" -v "$ROOT/app/build/e2e:/e2e:ro" -w /tmp "$IMAGE" \
        /e2e/nest-ha --backend sim --host "$BROKER" --node-id e2e --setup-port 0 --interval 1 >/dev/null
    sleep 4
}
stop() { docker rm -f "$APP" >/dev/null 2>&1; sleep 1; }

# 1. No integration: the app makes its own entities (5 configs).
start
check '[ "$(configs)" = 5 ]' "no integration: expected 5 discovery configs, got $(configs)"
check 'info | grep entities.:.app >/dev/null' "info should say entities app: $(info)"
# 2. Integration set up ("1"): discovery stays until it has taken over; info says handover.
pub -m 1; sleep 2
check '[ "$(configs)" = 5 ]' "flag 1: discovery must stay, got $(configs)"
check 'info | grep entities.:.handover >/dev/null' "flag 1: info should say handover: $(info)"
# 3. Taken over ("2"): the app clears its discovery.
pub -m 2; sleep 2
check '[ "$(configs)" = 0 ]' "flag 2: discovery not cleared, $(configs) left"
check 'info | grep entities.:.integration >/dev/null' "flag 2: info should say integration: $(info)"
check 'sub nest_ha/e2e/state | grep backplate.:null >/dev/null' "state lacks the backplate field: $(sub nest_ha/e2e/state)"
# 4. Restart with the flag retained: the app publishes no discovery, not even briefly.
docker exec "$BROKER" sh -c 'mosquitto_sub -t "homeassistant/#" -v -W 7 > /tmp/seen 2>/dev/null' &
WATCH=$!
stop; start
wait $WATCH
check '[ "$(configs)" = 0 ]' "restart with flag 2: discovery came back ($(configs))"
check 'docker logs "$APP" 2>&1 | grep "discovery cleared" >/dev/null' "restart: the app did not clear discovery"
check '! docker exec "$BROKER" grep "/config {" /tmp/seen' "restart: the app published discovery: $(docker exec "$BROKER" cat /tmp/seen)"
# 5. Integration removed (flag cleared): the app makes its entities again.
pub -n; sleep 2
check '[ "$(configs)" = 5 ]' "flag removed: discovery not back ($(configs))"
stop
echo "$PASS passed, $FAIL failed"
[ "$FAIL" = 0 ]

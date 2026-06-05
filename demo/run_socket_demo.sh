#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# Demo B: run the REAL subsystem binaries as separate OS processes and show
# them talking to each other over real UDP/TCP sockets.
#
# It runs in three phases because the Risk Gateway and the Exchange Gateway
# both listen on TCP port 12346, so they can't be up at the same time:
#
#   Phase 1  Exchange feed  -> Feed Handler        over UDP  (port 12345)
#   Phase 2  OUCH client    -> Risk Gateway        over TCP  (port 12346)
#   Phase 3  OUCH client    -> Exchange Gateway    over TCP  (port 12346)
#
# Usage:  ./demo/run_socket_demo.sh            (from the repo root)
#         BUILD_DIR=build ./demo/run_socket_demo.sh
# ---------------------------------------------------------------------------
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT/build}"

FEED_HANDLER="$BUILD_DIR/projects/feed_handler/feed_handler"
FEED_PUBLISHER="$BUILD_DIR/simulator/feed_publisher"
RISK_GATEWAY="$BUILD_DIR/projects/risk_gateway/risk_gateway"
EXCHANGE_GATEWAY="$BUILD_DIR/simulator/exchange_gateway"
OUCH_CLIENT="$BUILD_DIR/simulator/ouch_client"

for bin in "$FEED_HANDLER" "$FEED_PUBLISHER" "$RISK_GATEWAY" "$EXCHANGE_GATEWAY" "$OUCH_CLIENT"; do
  if [[ ! -x "$bin" ]]; then
    echo "Missing binary: $bin"
    echo "Build first:  cmake -S . -B build && cmake --build build -j"
    exit 1
  fi
done

PIDS=()
cleanup() { for p in "${PIDS[@]:-}"; do kill "$p" 2>/dev/null; done; }
trap cleanup EXIT

hr() { printf '%s\n' "---------------------------------------------------------------------------"; }
title() { echo; hr; echo "  $1"; hr; }

title "Phase 1  EXCHANGE FEED -> FEED HANDLER   (real UDP socket, port 12345)"
echo "Starting Feed Handler (UDP listener) and the market-data publisher..."
"$FEED_HANDLER" >/tmp/feed_handler.log 2>&1 &
PIDS+=($!)
sleep 0.5
"$FEED_PUBLISHER" >/tmp/feed_publisher.log 2>&1 &
PUB_PID=$!
PIDS+=($PUB_PID)
sleep 2.5
kill "$PUB_PID" 2>/dev/null
echo "Live BBO updates the Feed Handler computed from the UDP feed:"
grep -m 8 "BBO Update" /tmp/feed_handler.log | sed 's/^/    /' || true
echo "(^ proves market data crossed a real UDP socket and the book was rebuilt)"
cleanup; PIDS=(); sleep 0.5

title "Phase 2  OUCH CLIENT -> RISK GATEWAY   (real TCP socket, port 12346)"
echo "Starting Risk Gateway (TCP server)..."
"$RISK_GATEWAY" >/tmp/risk_gateway.log 2>&1 &
PIDS+=($!)
sleep 0.6
echo "Sending a normal order (BUY 100 AAPL @ 150.00):"
"$OUCH_CLIENT" 127.0.0.1 12346 B 100 AAPL 150.00 | sed 's/^/    /'
sleep 0.3
echo "Sending a fat-finger order (BUY 5000 AAPL, over the 1000 limit):"
"$OUCH_CLIENT" 127.0.0.1 12346 B 5000 AAPL 150.00 | sed 's/^/    /'
sleep 0.3
echo "Risk Gateway log (its verdicts):"
grep -E "Accepted|Rejected|connected" /tmp/risk_gateway.log | sed 's/^/    /' || true
echo "(^ the risk server received both orders over TCP and ACCEPTED one, REJECTED the other)"
cleanup; PIDS=(); sleep 0.5

title "Phase 3  OUCH CLIENT -> EXCHANGE GATEWAY   (real TCP socket, port 12346)"
echo "Starting Exchange Gateway (TCP server)..."
"$EXCHANGE_GATEWAY" >/tmp/exchange_gateway.log 2>&1 &
PIDS+=($!)
sleep 0.6
echo "Sending an order and waiting for the exchange's replies:"
"$OUCH_CLIENT" 127.0.0.1 12346 B 100 AAPL 150.00 | sed 's/^/    /'
sleep 0.3
echo "Exchange Gateway log:"
grep -E "Received Order|Sent Order" /tmp/exchange_gateway.log | sed 's/^/    /' || true
echo "(^ the exchange received the order over TCP, acknowledged it, then filled it)"
cleanup; PIDS=()

title "DONE"
echo "All three links carried real bytes over real sockets between separate processes."
echo "Full logs: /tmp/feed_handler.log /tmp/risk_gateway.log /tmp/exchange_gateway.log"

#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# Multi-venue end-to-end demo (real binaries, real UDP/TCP sockets).
#
# Topology (two venues, one epoll loop in the firm):
#
#   signal_generator(imbalance) --ITCH/UDP :12345--> trading_firm_node venue 0
#                                                       |  OUCH/TCP :9001
#                                                       v
#                                                    exchange_node A
#   signal_generator(imbalance) --ITCH/UDP :12346--> trading_firm_node venue 1
#                                                       |  OUCH/TCP :9002
#                                                       v
#                                                    exchange_node B
#
# Proves: the firm ingests TWO venue feeds through one FeedEventLoop (epoll),
# builds a separate L3 book per venue, and routes orders to the matching
# venue's exchange — each through its OWN per-venue RiskGateway.
#
# NOTE: this is NOT the cross-venue *arbitrage* signal — that needs
# simulator/signal_generator.cpp::inject_xvenue, which is still a graded stub.
# This demo exercises the multi-venue PLUMBING with the implemented `imbalance`
# signal on each venue.
#
# Usage:  ./demo/run_multivenue_demo.sh          (from repo root)
#         BUILD_DIR=build ./demo/run_multivenue_demo.sh
# ---------------------------------------------------------------------------
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT/build}"

NODE="$BUILD_DIR/trading_firm/trading_firm_node"
EXCHANGE="$BUILD_DIR/exchange/exchange_node"
SIGGEN="$BUILD_DIR/simulator/signal_generator"

for bin in "$NODE" "$EXCHANGE" "$SIGGEN"; do
  if [[ ! -x "$bin" ]]; then
    echo "Missing binary: $bin"
    echo "Build first:  cmake -S . -B build && cmake --build build -j"
    exit 1
  fi
done

# Ports
FEED_A=12345; OUCH_A=9001; MDX_A=13001
FEED_B=12346; OUCH_B=9002; MDX_B=13002

PIDS=()
cleanup() { for p in "${PIDS[@]:-}"; do kill "$p" 2>/dev/null; done; wait 2>/dev/null; }
trap cleanup EXIT

hr() { printf '%s\n' "---------------------------------------------------------------------------"; }
title() { echo; hr; echo "  $1"; hr; }

LOG=/tmp/mvdemo
rm -f "$LOG".*

title "1/3  Start two exchanges (order side)"
"$EXCHANGE" --ouch-port "$OUCH_A" --md-port "$MDX_A" >"$LOG.exA.log" 2>&1 & PIDS+=($!)
"$EXCHANGE" --ouch-port "$OUCH_B" --md-port "$MDX_B" >"$LOG.exB.log" 2>&1 & PIDS+=($!)
sleep 0.5
echo "exchange A: OUCH :$OUCH_A   exchange B: OUCH :$OUCH_B"

title "2/3  Start the firm with TWO venues (one epoll loop)"
"$NODE" \
  --venue "$FEED_A:127.0.0.1:$OUCH_A" \
  --venue "$FEED_B:127.0.0.1:$OUCH_B" \
  >"$LOG.node.log" 2>&1 & PIDS+=($!)
sleep 0.7
sed 's/^/    /' "$LOG.node.log"

title "3/3  Inject an imbalance signal into EACH venue feed"
"$SIGGEN" --signal imbalance --base-port "$FEED_A" --exchange-port "$OUCH_A" >"$LOG.sigA.log" 2>&1 & PIDS+=($!)
"$SIGGEN" --signal imbalance --base-port "$FEED_B" --exchange-port "$OUCH_B" >"$LOG.sigB.log" 2>&1 & PIDS+=($!)
sleep 3.0

title "RESULT — what the firm saw"
echo "Firm node output (BBO/signals/routing):"
grep -iE "venue|signal|rout|book|reject|accept|bbo" "$LOG.node.log" | grep -viE "Running|Stopped|listen|connect" | head -30 | sed 's/^/    /'
echo
echo "Exchange A received:"; grep -iE "order|accept|enter|exec" "$LOG.exA.log" | head -6 | sed 's/^/    /'
echo "Exchange B received:"; grep -iE "order|accept|enter|exec" "$LOG.exB.log" | head -6 | sed 's/^/    /'

echo
hr
echo "  Logs: $LOG.node.log  $LOG.exA.log  $LOG.exB.log  $LOG.sigA.log  $LOG.sigB.log"
hr

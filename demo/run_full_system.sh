#!/usr/bin/env bash
# ---------------------------------------------------------------------------
# run_full_system.sh — boots the complete end-to-end simulated trading loop.
#
# Process map
# ───────────────────────────────────────────────────────────────────────────
#
#  EXCHANGE CAGE
#   exchange_node  OUCH TCP :9001  ←  orders from trading firms
#                  ITCH UDP :12346 →  execution feed (your exchange)
#
#  COMPETING TRADING FIRMS  (simulator, plays the role of other market participants)
#   signal_generator  ITCH UDP :12345 →  public market-data feed
#   Rotates through all four signal types (imbalance, xvenue, momentum,
#   mean_reversion) so the student's strategy is exposed to each.
#
#  STUDENT TRADING FIRM
#   trading_firm_node  reads ITCH :12345 (signal generator's feed)
#                      sends OUCH TCP :9001 (to exchange_node)
#
#  OBSERVATION
#   feed_tui  :12345  — watches the public signal feed live (TUI, foreground)
#   Logs for each node land in /tmp/hft_*.log.
#
# Usage:
#   ./demo/run_full_system.sh [--build-dir path/to/build] [--signal imbalance]
#
#   --build-dir  default: ./build (relative to repo root)
#   --signal     which signal to run (imbalance|xvenue|momentum|mean_reversion|all)
#                default: all — rotates through each in sequence
# ---------------------------------------------------------------------------
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT/build}"
SIGNAL="all"

for arg in "$@"; do
    case "$arg" in
        --build-dir) BUILD_DIR="$2"; shift 2 ;;
        --signal)    SIGNAL="$2";    shift 2 ;;
    esac
done

# ── binary paths ─────────────────────────────────────────────────────────────
EXCHANGE_NODE="$BUILD_DIR/exchange/exchange_node"
TRADING_FIRM_NODE="$BUILD_DIR/trading_firm/trading_firm_node"
SIGNAL_GEN="$BUILD_DIR/simulator/signal_generator"
FEED_TUI="$BUILD_DIR/simulator/feed_tui"
OUCH_EXCHANGE="$BUILD_DIR/simulator/ouch_exchange"

# ── check required binaries exist ────────────────────────────────────────────
MISSING=0
for bin in "$EXCHANGE_NODE" "$TRADING_FIRM_NODE" "$SIGNAL_GEN" "$FEED_TUI"; do
    if [[ ! -x "$bin" ]]; then
        echo "  MISSING: $bin"
        MISSING=1
    fi
done

if [[ $MISSING -eq 1 ]]; then
    echo ""
    echo "One or more binaries are missing. Build first:"
    echo "  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release"
    echo "  cmake --build build -j"
    exit 1
fi

# ── ports ────────────────────────────────────────────────────────────────────
SIGNAL_PORT=12345    # ITCH UDP  — signal_generator's market-data feed
EXEC_PORT=12346      # ITCH UDP  — exchange_node's execution feed
OUCH_PORT=9001       # OUCH TCP  — exchange_node's order entry
MOCK_OUCH_PORT=23456 # OUCH TCP  — ouch_exchange simulator (fallback when OEG is a stub)

# ── log files ─────────────────────────────────────────────────────────────────
LOG_EXCHANGE=/tmp/hft_exchange_node.log
LOG_FIRM=/tmp/hft_trading_firm_node.log
LOG_SIGGEN=/tmp/hft_signal_generator.log

# ── process group for clean teardown ─────────────────────────────────────────
PIDS=()
cleanup() {
    echo ""
    echo "[run_full_system] Shutting down..."
    for p in "${PIDS[@]:-}"; do kill "$p" 2>/dev/null; done
    wait "${PIDS[@]:-}" 2>/dev/null

    echo ""
    echo "── Exchange node ───────────────────────────────────"
    grep -E "^\[exchange" "$LOG_EXCHANGE" 2>/dev/null | tail -20 || true
    echo ""
    echo "── Trading firm node ───────────────────────────────"
    grep -E "^\[(trading_firm|venue_client)" "$LOG_FIRM" 2>/dev/null | tail -20 || true
}
trap cleanup EXIT

hr()    { printf '%*s\n' "${COLUMNS:-72}" '' | tr ' ' '─'; }
title() { echo; hr; printf '  %s\n' "$1"; hr; }

# ── helper: signal_generator loop for one signal type ───────────────────────
start_signal_gen() {
    local sig="$1"
    local gap="${2:-50}"
    "$SIGNAL_GEN" --signal "$sig" --loop \
                  --base-port "$SIGNAL_PORT" \
                  --gap-ms "$gap" \
                  >> "$LOG_SIGGEN" 2>&1 &
    PIDS+=($!)
    echo "  [signal_generator]  --signal $sig --gap-ms $gap  → ITCH UDP :$SIGNAL_PORT"
}

# ── step 1: exchange_node ─────────────────────────────────────────────────────
title "Step 1 — Exchange Cage"

echo "  Starting exchange_node ..."
echo "    OUCH TCP  :$OUCH_PORT  (order entry)"
echo "    ITCH UDP  :$EXEC_PORT  (execution feed)"
echo ""
echo "  NOTE: exchange_node will print 'not implemented' until Group 3 implements"
echo "  OrderEntryGateway::run(). The simulator ouch_exchange (fallback) runs on"
echo "  :$MOCK_OUCH_PORT in parallel so trading_firm_node still gets execution reports."
echo ""

"$EXCHANGE_NODE" \
    --ouch-port "$OUCH_PORT" \
    --md-ip 127.0.0.1 \
    --md-port "$EXEC_PORT" \
    >> "$LOG_EXCHANGE" 2>&1 &
PIDS+=($!)
sleep 0.3

# Fallback: simulator mock exchange for when OEG is not implemented yet.
if [[ -x "$OUCH_EXCHANGE" ]]; then
    "$OUCH_EXCHANGE" MOCK_EXCHANGE "$MOCK_OUCH_PORT" >> "$LOG_EXCHANGE" 2>&1 &
    PIDS+=($!)
    echo "  [ouch_exchange]  mock OUCH TCP :$MOCK_OUCH_PORT  (fallback until OEG is implemented)"
fi
sleep 0.3

# ── step 2: signal_generator ──────────────────────────────────────────────────
title "Step 2 — Competing Trading Firms (signal_generator)"

echo "  Signals published to ITCH UDP :$SIGNAL_PORT"
echo "  feed_tui will display this feed live."
echo ""

if [[ "$SIGNAL" == "all" ]]; then
    # Run one signal type at a time; the signal_generator --loop flag repeats it.
    # Start with imbalance; instructor can change the active signal at runtime
    # by killing this process and starting a different one.
    start_signal_gen "imbalance" 50
    echo ""
    echo "  TIP: change the active signal by running in another terminal:"
    echo "    kill \$(pgrep signal_generator)"
    echo "    $SIGNAL_GEN --signal momentum --loop --base-port $SIGNAL_PORT &"
else
    start_signal_gen "$SIGNAL" 50
fi
sleep 0.5

# ── step 3: trading_firm_node ─────────────────────────────────────────────────
title "Step 3 — Student Trading Firm"

# Connect to exchange_node if OEG is implemented, else fallback to mock.
# Check if exchange_node is still running (OEG stub exits immediately).
if kill -0 "${PIDS[0]}" 2>/dev/null; then
    CONNECT_PORT=$OUCH_PORT
    echo "  Connecting to exchange_node :$CONNECT_PORT"
else
    CONNECT_PORT=$MOCK_OUCH_PORT
    echo "  exchange_node exited (OEG stub). Connecting to ouch_exchange :$CONNECT_PORT instead."
fi
echo ""

"$TRADING_FIRM_NODE" \
    --signal-port  "$SIGNAL_PORT" \
    --exchange-ip  127.0.0.1 \
    --exchange-port "$CONNECT_PORT" \
    --max-shares 1000 \
    --collar-bps 500 \
    --max-msgs 100 \
    >> "$LOG_FIRM" 2>&1 &
PIDS+=($!)
sleep 0.5

# ── step 4: feed_tui (foreground — takes over the terminal) ───────────────────
title "Step 4 — Market Feed TUI"

echo "  Watching ITCH UDP :$SIGNAL_PORT  (the signal_generator's public market feed)"
echo ""
echo "  Log files:"
echo "    Exchange   : $LOG_EXCHANGE"
echo "    Trading firm: $LOG_FIRM"
echo "    Signals     : $LOG_SIGGEN"
echo ""
echo "  Press Ctrl-C to stop all processes."
hr
echo ""

"$FEED_TUI" --port "$SIGNAL_PORT"
# feed_tui exiting (Ctrl-C) triggers the cleanup trap above.

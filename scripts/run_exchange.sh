#!/usr/bin/env bash
# Launch the exchange_node.
#   ITCH market data -> UDP multicast 239.255.1.1, ports 36702 onwards.
#
# Usage:
#   scripts/run_exchange.sh [symbols_file]
# Env overrides:
#   MD_IP MD_PORT OUCH_PORT
set -euo pipefail

MD_IP="${MD_IP:-239.255.1.1}"     # ITCH multicast group
MD_PORT="${MD_PORT:-36702}"       # ITCH UDP port
OUCH_PORT="${OUCH_PORT:-35001}"   # OUCH TCP port

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

BIN="$(find "$ROOT/build" -name exchange_node -type f -executable 2>/dev/null | head -1)"
if [[ -z "$BIN" ]]; then
    echo "error: exchange_node not built." >&2
    echo "  build with: cmake -B build && cmake --build build --target exchange_node" >&2
    exit 1
fi

# symbols file: arg 1, else $SYMBOLS, else a generated default
SYMBOLS="${1:-${SYMBOLS:-}}"
if [[ -z "$SYMBOLS" ]]; then
    SYMBOLS="$ROOT/scripts/symbols.txt"
    if [[ ! -f "$SYMBOLS" ]]; then
        printf 'AAPL\nMSFT\nGOOG\nNVDA\n' > "$SYMBOLS"
        echo "note: created default symbols file $SYMBOLS"
    fi
fi
if [[ ! -f "$SYMBOLS" ]]; then
    echo "error: symbols file not found: $SYMBOLS" >&2
    exit 1
fi

echo "exchange_node"
echo "  OUCH TCP   : 0.0.0.0:$OUCH_PORT"
echo "  ITCH UDP   -> $MD_IP:$MD_PORT  (multicast)"
echo "  symbols    : $SYMBOLS ($(wc -l < "$SYMBOLS") lines)"
echo "  binary     : $BIN"
echo

exec "$BIN" --ouch-port "$OUCH_PORT" --md-ip "$MD_IP" --md-port "$MD_PORT" --symbols "$SYMBOLS"

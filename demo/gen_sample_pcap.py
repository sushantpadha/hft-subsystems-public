#!/usr/bin/env python3
"""Generate a synthetic ITCH 5.0 PCAP for the HFT TUI demo.

Produces Ethernet/IP/UDP frames containing single ITCH 5.0 messages ('A' Add
Order, 'E' Order Executed) that the PcapReplayer feeds into FeedHandler.
"""

import os
import random
import struct
import time

SYMBOLS = ['AAPL    ', 'MSFT    ', 'NVDA    ']
BASE_PRICES = {
    'AAPL    ': 1500000,  # $150.00  (4 implied decimal places)
    'MSFT    ': 3000000,  # $300.00
    'NVDA    ': 5000000,  # $500.00
}
# TUI strategy fires when ask - bid <= 500 ticks ($0.05).  Use 400 to stay
# comfortably under that threshold even with random jitter.
SPREAD_TICKS = 400


# ---------------------------------------------------------------------------
# PCAP framing helpers
# ---------------------------------------------------------------------------

def _pcap_global_header() -> bytes:
    return struct.pack('<IHHiIII', 0xa1b2c3d4, 2, 4, 0, 0, 65535, 1)


def _pcap_pkt_header(ts_sec: int, ts_usec: int, pkt_len: int) -> bytes:
    return struct.pack('<IIII', ts_sec, ts_usec, pkt_len, pkt_len)


def _eth_ip_udp(payload_len: int) -> bytes:
    eth = b'\xff\xff\xff\xff\xff\xff' + b'\x00\x00\x00\x00\x00\x01' + struct.pack('>H', 0x0800)
    ip = struct.pack('>BBHHHBBH4s4s',
                     0x45, 0, 20 + 8 + payload_len,
                     0, 0x4000, 64, 17, 0,
                     b'\x7f\x00\x00\x01', b'\x7f\x00\x00\x01')
    udp = struct.pack('>HHHH', 12345, 20001, 8 + payload_len, 0)
    return eth + ip + udp


def _write_pkt(f, ts_ns: int, payload: bytes) -> None:
    ts_sec = ts_ns // 10**9
    ts_usec = (ts_ns % 10**9) // 1000
    frame = _eth_ip_udp(len(payload)) + payload
    f.write(_pcap_pkt_header(ts_sec, ts_usec, len(frame)))
    f.write(frame)


# ---------------------------------------------------------------------------
# ITCH 5.0 message builders
# ---------------------------------------------------------------------------

def _ts6(ts_ns: int) -> bytes:
    """6-byte big-endian nanoseconds-since-midnight timestamp."""
    ns_midnight = ts_ns % (24 * 3600 * 10**9)
    return struct.pack('>Q', ns_midnight)[2:]


def _add_order(locate: int, ts_ns: int, oid: int,
               side: str, shares: int, symbol: str, price: int) -> bytes:
    """ITCH 5.0 Add Order ('A') — 38 bytes total."""
    body = (struct.pack('>HH', locate, 0) +
            _ts6(ts_ns) +
            struct.pack('>Q', oid) +
            side.encode() +
            struct.pack('>I', shares) +
            symbol.encode()[:8] +
            struct.pack('>I', price))
    return struct.pack('>H', 1 + len(body)) + b'A' + body


def _execute(locate: int, ts_ns: int, oid: int,
             shares: int, match_no: int) -> bytes:
    """ITCH 5.0 Order Executed ('E') — 33 bytes total."""
    body = (struct.pack('>HH', locate, 0) +
            _ts6(ts_ns) +
            struct.pack('>Q', oid) +
            struct.pack('>I', shares) +
            struct.pack('>Q', match_no))
    return struct.pack('>H', 1 + len(body)) + b'E' + body


# ---------------------------------------------------------------------------
# Generator
# ---------------------------------------------------------------------------

def generate(filename: str, duration_sec: int = 10,
             events_per_sec: int = 300, seed: int = 42) -> None:
    rng = random.Random(seed)
    oid_ctr = 1
    match_ctr = 1
    locates = {sym: i + 1 for i, sym in enumerate(SYMBOLS)}
    active: dict[int, tuple[str, str, int]] = {}  # oid -> (sym, side, shares)
    bids: dict[str, list[int]] = {s: [] for s in SYMBOLS}
    asks: dict[str, list[int]] = {s: [] for s in SYMBOLS}

    start_ns = int(time.time()) * 10**9
    interval_ns = 10**9 // events_per_sec

    with open(filename, 'wb') as f:
        f.write(_pcap_global_header())
        ts_ns = start_ns

        # Seed each symbol with initial resting bid/ask orders so the BBO is
        # populated from the very first TUI render.
        for sym in SYMBOLS:
            base = BASE_PRICES[sym]
            bid_p = base - SPREAD_TICKS // 2
            ask_p = base + SPREAD_TICKS // 2
            locate = locates[sym]
            for _ in range(3):
                oid = oid_ctr; oid_ctr += 1
                _write_pkt(f, ts_ns, _add_order(locate, ts_ns, oid, 'B', 500, sym, bid_p))
                active[oid] = (sym, 'B', 500); bids[sym].append(oid)
                ts_ns += interval_ns

                oid = oid_ctr; oid_ctr += 1
                _write_pkt(f, ts_ns, _add_order(locate, ts_ns, oid, 'S', 500, sym, ask_p))
                active[oid] = (sym, 'S', 500); asks[sym].append(oid)
                ts_ns += interval_ns

        # Main event stream
        for _ in range(duration_sec * events_per_sec):
            sym = rng.choice(SYMBOLS)
            base = BASE_PRICES[sym]
            bid_p = base - SPREAD_TICKS // 2 + rng.randint(-50, 0)
            ask_p = base + SPREAD_TICKS // 2 + rng.randint(0, 50)
            locate = locates[sym]
            roll = rng.random()

            if roll < 0.55 or not (bids[sym] or asks[sym]):
                # Add a new resting order
                side = rng.choice(['B', 'S'])
                price = bid_p if side == 'B' else ask_p
                shares = rng.choice([100, 200, 300, 500])
                oid = oid_ctr; oid_ctr += 1
                _write_pkt(f, ts_ns, _add_order(locate, ts_ns, oid, side, shares, sym, max(1, price)))
                active[oid] = (sym, side, shares)
                (bids if side == 'B' else asks)[sym].append(oid)

            elif roll < 0.75 and bids[sym]:
                # Execute a bid order then replenish
                oid = rng.choice(bids[sym])
                shares = active[oid][2]
                _write_pkt(f, ts_ns, _execute(locate, ts_ns, oid, shares, match_ctr))
                match_ctr += 1; bids[sym].remove(oid); del active[oid]
                ts_ns += interval_ns // 4
                oid2 = oid_ctr; oid_ctr += 1
                _write_pkt(f, ts_ns, _add_order(locate, ts_ns, oid2, 'B', 500, sym, bid_p))
                active[oid2] = (sym, 'B', 500); bids[sym].append(oid2)

            elif asks[sym]:
                # Execute an ask order then replenish
                oid = rng.choice(asks[sym])
                shares = active[oid][2]
                _write_pkt(f, ts_ns, _execute(locate, ts_ns, oid, shares, match_ctr))
                match_ctr += 1; asks[sym].remove(oid); del active[oid]
                ts_ns += interval_ns // 4
                oid2 = oid_ctr; oid_ctr += 1
                _write_pkt(f, ts_ns, _add_order(locate, ts_ns, oid2, 'S', 500, sym, ask_p))
                active[oid2] = (sym, 'S', 500); asks[sym].append(oid2)

            ts_ns += interval_ns + rng.randint(0, interval_ns // 5)

    total = duration_sec * events_per_sec
    print(f"Generated {filename}")
    print(f"  Symbols : {[s.strip() for s in SYMBOLS]}")
    print(f"  Events  : ~{total} over {duration_sec}s at {events_per_sec}/s")
    print(f"  Spread  : {SPREAD_TICKS} ticks (${SPREAD_TICKS/10000:.4f})")


if __name__ == '__main__':
    out = os.path.join(
        os.path.dirname(os.path.abspath(__file__)),
        '..', 'build', 'sample_itch.pcap'
    )
    generate(out)

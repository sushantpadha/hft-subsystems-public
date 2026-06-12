// feed_tui: a green-phosphor terminal tape for the exchange feed.
//
// A pure consumer — it binds a UDP port, decodes the MoldUDP-lite framed ITCH
// 5.0 stream broadcast by feed_publisher / scenario_player, rebuilds the order
// book, and renders a live depth ladder + trade tape. It does NOT depend on any
// graded subsystem, so it works regardless of how far the students have got.
//
// Usage:
//   feed_tui [--port 12345] [--symbol ABC]
//
// Pair it with the simulator, e.g.:
//   ./scenario_player ../scenarios/momentum_MOM.json --loop &
//   ./feed_tui --port 12345
//
// Quit with Ctrl-C.

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <map>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include <csignal>
#include <sys/ioctl.h>
#include <unistd.h>

#include "hft/endian.hpp"
#include "hft/itch_50.hpp"
#include "hft/net/udp.hpp"
#include "hft/protocol/itch_codec.hpp"
#include "hft/protocol/sequence.hpp"

using namespace hft::common;
namespace itch = hft::protocol::itch50;

// ── ANSI / phosphor palette ──────────────────────────────────────────────────
namespace ansi {
constexpr const char* kReset   = "\033[0m";
constexpr const char* kDim     = "\033[2m";
constexpr const char* kBold    = "\033[1m";
constexpr const char* kGreen   = "\033[32m";
constexpr const char* kBGreen  = "\033[92m";  // bright green
constexpr const char* kRed     = "\033[31m";
constexpr const char* kBRed    = "\033[91m";
constexpr const char* kAmber   = "\033[33m";
constexpr const char* kRev     = "\033[7m";
constexpr const char* kClrEol  = "\033[K";
}  // namespace ansi

// ── terminal lifecycle ───────────────────────────────────────────────────────
static volatile std::sig_atomic_t g_stop = 0;
static void on_signal(int) { g_stop = 1; }

static void enter_screen() {
    std::fputs("\033[?1049h\033[?25l\033[2J\033[H", stdout);  // alt buffer, hide cursor, clear
    std::fflush(stdout);
}
static void leave_screen() {
    std::fputs("\033[?25h\033[?1049l", stdout);  // show cursor, restore buffer
    std::fflush(stdout);
}

struct WinSize { int rows{24}; int cols{80}; };
static WinSize win_size() {
    winsize ws{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0)
        return {ws.ws_row, ws.ws_col};
    return {};
}

// ── book / tape state ────────────────────────────────────────────────────────
struct RestingOrder {
    std::array<char, 8> stock{};
    char     side{};        // 'B' or 'S'
    uint32_t price{};       // ticks
    uint32_t qty{};
};

struct TapeRow {
    char        kind{};     // 'E' exec, 'A' add, 'D' cancel
    char        side{};
    uint32_t    price{};    // ticks
    uint32_t    qty{};
    std::string when;       // HH:MM:SS.mmm
    int         dir{0};     // +1 uptick, -1 downtick, 0 flat (execs only)
};

static std::string sym_str(const std::array<char, 8>& s) {
    std::string out(s.data(), 8);
    while (!out.empty() && (out.back() == ' ' || out.back() == '\0')) out.pop_back();
    return out;
}

static std::string now_hms() {
    timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    std::tm tm{};
    localtime_r(&ts.tv_sec, &tm);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d.%03d",
                  tm.tm_hour, tm.tm_min, tm.tm_sec,
                  static_cast<int>(ts.tv_nsec / 1'000'000));
    return buf;
}

// Format ticks (4 implied decimals) as a price, trimming to >= 2 decimals.
static std::string fmt_price(uint32_t ticks) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.4f", ticks / 10000.0);
    std::string s = buf;
    const size_t dot = s.find('.');  // trim trailing zeros, keep >= 2 decimals
    while (s.size() > dot + 3 && s.back() == '0') s.pop_back();
    return s;
}

static std::string fmt_qty(uint32_t q) {  // thousands separators
    std::string d = std::to_string(q), out;
    int c = 0;
    for (auto it = d.rbegin(); it != d.rbegin() + d.size(); ++it) {
        if (c && c % 3 == 0) out.push_back(',');
        out.push_back(*it);
        ++c;
    }
    std::reverse(out.begin(), out.end());
    return out;
}

// Right/left pad plain text (no escape codes inside) to a visible width.
static std::string padr(std::string s, size_t w) {
    if (s.size() > w) s.resize(w);
    s.append(w - s.size(), ' ');
    return s;
}
static std::string padl(std::string s, size_t w) {
    if (s.size() > w) s.resize(w);
    return std::string(w - s.size(), ' ') + s;
}

class Feed {
public:
    explicit Feed(std::string focus) : focus_(std::move(focus)) {}

    void on_datagram(std::span<const std::byte> dg) {
        ++packets_;
        auto fv = itch::unframe(dg);
        if (!fv.ok()) { ++bad_; return; }
        const uint64_t seq = fv.value().sequence_number;
        if (seq == 0) return;  // heartbeat

        auto st = seq_.observe(seq);
        last_seq_ = seq;
        if (st.kind == hft::protocol::SeqStatus::Kind::Gap) ++gaps_;

        auto msg = itch::decode_message(fv.value());
        if (!msg.ok()) { ++bad_; return; }

        std::visit([&](auto& m) { apply(m); }, msg.value());
    }

    // Aggregate resting orders for the focus symbol into price -> qty levels.
    void levels(std::map<uint32_t, uint32_t>& bids,
                std::map<uint32_t, uint32_t>& asks) const {
        for (auto& [ref, o] : orders_) {
            if (sym_str(o.stock) != focus_) continue;
            if (o.side == 'B') bids[o.price] += o.qty;
            else               asks[o.price] += o.qty;
        }
    }

    const std::string& focus() const { return focus_; }
    const std::deque<TapeRow>& tape() const { return tape_; }
    uint64_t last_seq() const { return last_seq_; }
    uint64_t gaps()  const { return gaps_; }
    uint64_t packets() const { return packets_; }
    uint64_t bad() const { return bad_; }
    uint32_t last_trade() const { return last_trade_; }

private:
    void note(TapeRow row) {
        row.when = now_hms();
        tape_.push_front(std::move(row));
        while (tape_.size() > 256) tape_.pop_back();
    }

    void apply(const itch::AddOrderMessage& m) {
        RestingOrder o{};
        std::memcpy(o.stock.data(), m.stock, 8);
        o.side  = m.buy_sell_indicator;
        o.price = swap32(m.price);
        o.qty   = swap32(m.shares);
        if (focus_.empty()) focus_ = sym_str(o.stock);
        orders_[swap64(m.order_reference_number)] = o;
        if (sym_str(o.stock) == focus_)
            note({'A', o.side, o.price, o.qty, {}, 0});
    }

    void apply(const itch::OrderExecutedMessage& m) {
        const uint64_t ref = swap64(m.order_reference_number);
        const uint32_t fill = swap32(m.executed_shares);
        auto it = orders_.find(ref);
        if (it == orders_.end()) return;
        RestingOrder& o = it->second;
        const uint32_t price = o.price;
        const bool focus = (sym_str(o.stock) == focus_);
        o.qty = (fill >= o.qty) ? 0 : o.qty - fill;
        if (focus) {
            int dir = 0;
            if (last_trade_) dir = (price > last_trade_) ? +1 : (price < last_trade_) ? -1 : 0;
            last_trade_ = price;
            note({'E', o.side, price, std::min(fill, fill), {}, dir});
        }
        if (o.qty == 0) orders_.erase(it);
    }

    void apply(const itch::OrderReplaceMessage &m)
    {
        const uint64_t orig_ref = swap64(m.original_order_reference_number);
        const uint64_t new_ref = swap64(m.new_order_reference_number);
        auto it = orders_.find(orig_ref);
        if (it == orders_.end())
            return;
        RestingOrder o = it->second;
        orders_.erase(it);
        o.qty = swap32(m.shares);
        o.price = swap32(m.price);
        orders_[new_ref] = o;
        if (sym_str(o.stock) == focus_)
            note({'U', o.side, o.price, o.qty, {}, 0});
    }

    void apply(const itch::OrderCancelMessage& m) {
        const uint64_t ref = swap64(m.order_reference_number);
        auto it = orders_.find(ref);
        if (it == orders_.end()) return;
        RestingOrder& o = it->second;
        const uint32_t cxl = swap32(m.canceled_shares);
        const bool focus = (sym_str(o.stock) == focus_);
        if (focus) note({'D', o.side, o.price, std::min(cxl, o.qty), {}, 0});
        o.qty = (cxl >= o.qty) ? 0 : o.qty - cxl;
        if (o.qty == 0) orders_.erase(it);
    }

    std::string focus_;
    std::unordered_map<uint64_t, RestingOrder> orders_;
    std::deque<TapeRow> tape_;
    hft::protocol::SequenceTracker seq_;
    uint64_t last_seq_{0}, gaps_{0}, packets_{0}, bad_{0};
    uint32_t last_trade_{0};
};

// ── rendering ────────────────────────────────────────────────────────────────
static std::string bar(uint32_t qty, uint32_t max_qty, int width) {
    if (max_qty == 0 || width <= 0) return "";
    int n = static_cast<int>((static_cast<double>(qty) / max_qty) * width + 0.5);
    if (n < 1 && qty > 0) n = 1;
    std::string s;
    for (int i = 0; i < n; ++i) s += "█";  // full block
    return s;
}

static void render(const Feed& feed, int frame_tick) {
    const WinSize ws = win_size();
    const int cols = std::clamp(ws.cols, 60, 160);
    const int rows = std::max(ws.rows, 18);

    std::map<uint32_t, uint32_t> bids, asks;
    feed.levels(bids, asks);

    constexpr int kLevels = 7;
    // Best asks: lowest kLevels, displayed highest-on-top.
    std::vector<std::pair<uint32_t, uint32_t>> ask_v(asks.begin(), asks.end());
    if (static_cast<int>(ask_v.size()) > kLevels) ask_v.resize(kLevels);
    // Best bids: highest kLevels, displayed highest-on-top.
    std::vector<std::pair<uint32_t, uint32_t>> bid_v(bids.rbegin(), bids.rend());
    if (static_cast<int>(bid_v.size()) > kLevels) bid_v.resize(kLevels);

    uint32_t max_q = 1;
    for (auto& [p, q] : ask_v) max_q = std::max(max_q, q);
    for (auto& [p, q] : bid_v) max_q = std::max(max_q, q);

    const uint32_t best_bid = bid_v.empty() ? 0 : bid_v.front().first;
    const uint32_t best_ask = ask_v.empty() ? 0 : ask_v.front().first;

    const int price_w = 11, qty_w = 9;
    const int bar_w = std::max(6, cols - 4 - price_w - qty_w - 4);

    std::string o;
    o.reserve(static_cast<size_t>(cols) * rows + 256);
    o += "\033[H";  // home

    // Clear each line *before* drawing so a shrinking depth bar leaves no stale
    // block characters behind it.
    auto line = [&](const std::string& s) { o += ansi::kClrEol; o += s; o += "\r\n"; };
    auto hr = [&](const char* l, const char* m, const char* r) {
        std::string s = ansi::kGreen; s += l;
        for (int i = 0; i < cols - 2; ++i) s += "─";
        s += r; s += ansi::kReset;
        (void)m; line(s);
    };

    // Header marquee.
    {
        bool gap = feed.gaps() > 0;
        std::string title = " TINKER EXCHANGE  ";
        std::string sym = feed.focus().empty() ? "(waiting)" : feed.focus();
        std::string mid = "SYM " + sym + "   SEQ " + std::to_string(feed.last_seq()) +
                          "   PKTS " + std::to_string(feed.packets());
        std::string status = gap ? "  GAPS " + std::to_string(feed.gaps()) + " " : "  LINK OK ";
        std::string left = title + mid;
        int pad = cols - static_cast<int>(left.size()) - static_cast<int>(status.size());
        if (pad < 1) pad = 1;
        std::string bar_s = ansi::kRev; bar_s += ansi::kBold; bar_s += ansi::kGreen;
        bar_s += padr(left, left.size());
        bar_s += std::string(pad, ' ');
        // blink the status when a gap is present
        if (gap && (frame_tick / 5) % 2) { bar_s += ansi::kBRed; }
        else if (gap) { bar_s += ansi::kRed; }
        bar_s += status;
        bar_s += ansi::kReset;
        line(bar_s);
    }

    hr("┌", "", "┐");

    // Asks (top, red), highest first.
    for (int i = static_cast<int>(ask_v.size()) - 1; i >= 0; --i) {
        auto [p, q] = ask_v[i];
        std::string row = ansi::kGreen; row += "│ ";
        row += ansi::kBRed;
        row += padl(fmt_price(p), price_w) + "  " + padl(fmt_qty(q), qty_w) + " ";
        row += ansi::kRed; row += bar(q, max_q, bar_w);
        row += ansi::kGreen;
        row += "\033[" + std::to_string(cols) + "G│";  // right rail
        row += ansi::kReset;
        line(row);
    }

    // Spread rail.
    {
        std::string label = " SPREAD ";
        if (best_bid && best_ask && best_ask >= best_bid)
            label += fmt_price(best_ask - best_bid);
        else
            label += "--";
        if (best_ask && best_bid)
            label += "   MID " + fmt_price((best_ask + best_bid) / 2);
        std::string s = ansi::kAmber; s += "├";
        int fill = cols - 2 - static_cast<int>(label.size());
        int lead = 2;
        for (int i = 0; i < lead; ++i) s += "─";
        s += ansi::kBold; s += label; s += ansi::kReset; s += ansi::kAmber;
        for (int i = 0; i < fill - lead; ++i) s += "─";
        s += "┤"; s += ansi::kReset;
        line(s);
    }

    // Bids (bottom, green), highest first.
    for (size_t i = 0; i < bid_v.size(); ++i) {
        auto [p, q] = bid_v[i];
        std::string row = ansi::kGreen; row += "│ ";
        row += ansi::kBGreen;
        row += padl(fmt_price(p), price_w) + "  " + padl(fmt_qty(q), qty_w) + " ";
        row += ansi::kGreen; row += bar(q, max_q, bar_w);
        row += "\033[" + std::to_string(cols) + "G│";
        row += ansi::kReset;
        line(row);
    }

    hr("├", "", "┤");

    // Tape header.
    {
        std::string s = ansi::kDim; s += ansi::kGreen;
        s += "│ " + padr("TIME", 12) + "  " + padr("EVT", 5) + " " +
             padr("SIDE", 4) + " " + padl("QTY", 9) + "   " + padl("PRICE", 11);
        s += "\033[" + std::to_string(cols) + "G│";
        s += ansi::kReset;
        line(s);
    }

    // Remaining rows for the tape.
    const int used = 1 /*hdr*/ + 1 /*top*/ + static_cast<int>(ask_v.size()) + 1 /*spread*/ +
                     static_cast<int>(bid_v.size()) + 1 /*sep*/ + 1 /*tape hdr*/;
    int tape_rows = rows - used - 2;  // leave room for bottom border + help
    if (tape_rows < 1) tape_rows = 1;

    const auto& tp = feed.tape();
    for (int i = 0; i < tape_rows; ++i) {
        std::string row = ansi::kGreen; row += "│ ";
        if (i < static_cast<int>(tp.size())) {
            const TapeRow& t = tp[i];
            const char* evt = (t.kind == 'E') ? "EXEC" : (t.kind == 'A') ? "ADD " : "CXL ";
            const char* sidecol = (t.side == 'B') ? ansi::kBGreen : ansi::kBRed;
            const char* evtcol = (t.kind == 'E') ? ansi::kBold : ansi::kDim;
            std::string arrow = (t.dir > 0) ? " ▲" : (t.dir < 0) ? " ▼" : "  ";
            const char* arrcol = (t.dir > 0) ? ansi::kBGreen : (t.dir < 0) ? ansi::kBRed : ansi::kDim;

            row += ansi::kDim; row += padr(t.when, 12); row += ansi::kReset;
            row += "  "; row += evtcol; row += ansi::kGreen; row += padr(evt, 5); row += ansi::kReset;
            row += " "; row += sidecol;
            row += padr(std::string(1, t.side), 4); row += ansi::kReset;
            row += " "; row += ansi::kGreen; row += padl(fmt_qty(t.qty), 9);
            row += "   "; row += padl(fmt_price(t.price), 11);
            row += arrcol; row += arrow; row += ansi::kReset; row += ansi::kGreen;
        }
        row += "\033[" + std::to_string(cols) + "G│";
        row += ansi::kReset;
        line(row);
    }

    hr("└", "", "┘");

    // Help line.
    {
        std::string s = ansi::kDim; s += ansi::kGreen;
        s += " feed_tui  •  Ctrl-C to quit  •  depth bars scaled to top-of-book";
        s += ansi::kReset;
        line(s);
    }

    o += ansi::kReset;
    std::fputs(o.c_str(), stdout);
    std::fflush(stdout);
}

int main(int argc, char** argv) {
    uint16_t port = 12345;
    std::string symbol;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if      (a == "--port"   && i + 1 < argc) port   = static_cast<uint16_t>(std::stoi(argv[++i]));
        else if (a == "--symbol" && i + 1 < argc) symbol = argv[++i];
        else if (a == "-h" || a == "--help") {
            std::printf("Usage: feed_tui [--port 12345] [--symbol ABC]\n");
            return 0;
        }
    }

    hft::net::UdpReceiver rx(port);
    if (!rx.is_valid()) {
        std::fprintf(stderr, "feed_tui: failed to bind UDP port %u\n", port);
        return 1;
    }
    rx.set_timeout_ms(100);  // wake periodically so the clock/animation tick

    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    enter_screen();

    Feed feed(symbol);
    std::array<std::byte, 2048> buf{};
    int tick = 0;
    render(feed, tick);

    while (!g_stop) {
        auto r = rx.recv(buf);
        if (r.ok() && r.value() > 0) {
            feed.on_datagram(std::span{buf.data(), r.value()});
        }
        render(feed, tick++);
    }

    leave_screen();
    std::printf("feed_tui: received %llu packet(s), %llu gap(s), %llu bad.\n",
                static_cast<unsigned long long>(feed.packets()),
                static_cast<unsigned long long>(feed.gaps()),
                static_cast<unsigned long long>(feed.bad()));
    return 0;
}

#pragma once

#include <cstddef>
#include "hft/event.hpp"

namespace hft {

// ! added by grp1
class IVenueState
{
public:#pragma once

#include <cstddef>
#include "hft/event.hpp"
#include "hft/symbol.hpp"

namespace hft {


// Live view of one venue's L3 book, owned by FeedHandler.
// SE holds const IVenueState* - read-only access.
// FH holds non-const IVenueState* - drives mutations via write methods.
// Symbol args are raw 8-byte ITCH wire values; never strip trailing spaces.
// Derived analytics (rolling windows, flow, etc.) are SE's responsibility.
class IVenueState
{
public:
    virtual ~IVenueState() = default;

    // ---- identity / staleness (read, SE + FH) ---------------------------
    virtual VenueId  venue_id() const noexcept = 0;
    virtual bool is_stale() const noexcept = 0; // true while seq gap unrecovered (K=3 rule) or last update too old

    // Lookup a symbol interned by FH on add_order. Returns INVALID_SYMBOL_ID
    // if not yet seen. SE must call this (not its own SymbolTable) to guarantee
    // consistent SymbolId values for book_index(vid, sid).
    virtual SymbolId lookup_symbol(const Symbol &) const noexcept = 0;

    // ---- book read (SE calls these via const ptr) -----------------------
    // Returns fully-stamped BookUpdate. FH calls once per mutation:
    //   sink.on_book_update(slot->build_update(sym, hft::now(), flow));
    virtual BookUpdate build_update(const Symbol &, uint64_t recv_ns, const ExecutionFill &) const = 0;

    // level 0 = top of book. Empty level returns 0 qty / Price{}.
    virtual Quantity depth_qty(const Symbol &, Side, int level) const = 0;
    virtual Price    depth_price(const Symbol &, Side, int level) const = 0;

    // ---- book write (FH calls these via non-const ptr; SE cannot) -------
    // add_order: intern symbol on first sight; register order in lookup table.
    // Returns false if book or order table is full.
    virtual bool     add_order(const Symbol &, Side, OrderId, Price, Quantity) = 0;

    // execute_order: resolve symbol via internal order table, reduce qty,
    // recompute BBO. Returns FlowInfo capturing price/side BEFORE reduction.
    // valid==false if order_id unknown.
    virtual ExecutionFill execute_order(OrderId, Quantity) = 0;

    // cancel_order: reduce qty (partial cancel) or remove order entirely.
    // Returns false if order_id unknown.
    virtual bool     cancel_order(OrderId, Quantity) = 0;

    // set_stale: FH calls on seq gap (true) and after K=3 recovery (false).
    virtual void     set_stale(bool) = 0;
};


class IFeedHandler {
public:
    virtual ~IFeedHandler() = default;

    virtual void handle_packet(const char *data, size_t len, VenueId) = 0;
    virtual const IVenueState *get_venue_state(VenueId) const = 0;
};

}  // namespace hft

    virtual ~IVenueState() = default;

    virtual VenueId venue_id() const = 0;

    virtual bool is_stale() const = 0;

    virtual const BookUpdate &bbo(const Symbol &) const = 0;

    // level 0 is top of book. An empty level returns 0 qty / 0 price.
    virtual Quantity depth_qty(const Symbol &, Side, int level) const = 0;
    virtual Price depth_price(const Symbol &, Side, int level) const = 0;
};

class IFeedHandler {
public:
    virtual ~IFeedHandler() = default;

    virtual void handle_packet(const char *data, size_t len, VenueId) = 0;
    virtual const IVenueState *get_venue_state(VenueId) const = 0;
};

}  // namespace hft

// TODO (multi-venue refactor):
// 1. Define VenueSlot : public hft::IVenueState (see FeedHandler.hpp for field list).
//    Implement all IVenueState methods:
//      add_order    — intern symbol via shared SymbolTable; push Order; register in
//                     order lookup table {SymbolId, Side, Price}; recompute BBO.
//      execute_order — lookup OrderId → capture FlowInfo BEFORE reduce; recompute BBO.
//      cancel_order  — lookup OrderId → reduce; recompute BBO.
//      set_stale     — set/clear stale flag.
//      build_update  — compute BBO, stamp venue_id/has_gap/recv_ns/flow; return BookUpdate.
//      lookup_symbol — delegate to shared SymbolTable (read-only).
//      depth_qty/depth_price — walk Book for Nth price level.
// 2. Replace Impl's flat fields with FixedVector<VenueSlot, MAX_VENUES>.
//    Add get_or_create_slot(VenueId) → VenueSlot* helper.
//    Impl owns one SymbolTable; passes ref to each VenueSlot at creation.
// 3. handle_packet: get_or_create_slot → seq check → set_stale →
//    dispatch ITCH → sink.on_book_update(slot->build_update(sym, hft::now(), flow)).
// 4. get_venue_state: find active slot by id, return &slot (or nullptr).

#include "FeedHandler.hpp"

#include "hft/endian.hpp"
#include "hft/fixed_vector.hpp"
#include "hft/protocol/itch_codec.hpp"
#include "hft/protocol/sequence.hpp"
#include "hft/timestamp.hpp"
#include "hft/interfaces/order_book.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include <span>
#include <type_traits>
#include <variant>
#include <iterator>

namespace trading::feed {

// ---- VenueSlot ----------------------------------------------------------

VenueId VenueSlot::venue_id() const noexcept { return id_; }
bool VenueSlot::is_stale() const noexcept { return stale_; }
SymbolId VenueSlot::lookup_symbol(const Symbol &sym) const noexcept { return symtab_.lookup(sym); }
void VenueSlot::set_stale(bool s) { stale_ = s; }

BookUpdate VenueSlot::build_update(const Symbol &sym, uint64_t recv_ns,
                                   const ExecutionFill &ei) const {
    const SymbolId sid = symtab_.lookup(sym);
    hft::BBO bbo{};
    // get_bbo() is non-const on IOrderBook — requires const_castExecutionFill
    if (sid != hft::INVALID_SYMBOL_ID && (std::size_t)sid < books_.size())
        bbo = const_cast<OrderBook &>(books_[sid]).get_bbo();

    BookUpdate u{};
    u.symbol    = sym;
    u.bid_price = bbo.bid_price;  u.bid_size = bbo.bid_size;
    u.ask_price = bbo.ask_price;  u.ask_size = bbo.ask_size;
    u.venue_id  = id_;
    u.has_gap   = stale_;
    u.recv_ns   = recv_ns;
    if (ei.valid) {
        u.last_trade_price = ei.price;
        u.last_trade_qty   = ei.qty;
        u.aggressor_side   = ei.aggressor;
    } else {
        u.last_trade_qty = 0; // indicate no trade (add/cancel/replace)
    }
    return u;
}

/**
 * Returns {Price, Quantity} at a particular depth in order book.
 * Returns {0, 0} if level out of range (<0 or >depth).
 */
DepthEntry VenueSlot::depth_at(const Symbol &sym, Side side, int level) const {
    const SymbolId sid = symtab_.lookup(sym);
    if (sid == hft::INVALID_SYMBOL_ID || (std::size_t)sid >= books_.size() || level < 0) return {0, 0};
    auto find = [&level](const auto& tree) -> DepthEntry {
        auto it = tree.begin();
        if (it == tree.end()) return {0, 0};
        while (level--) {
            it = std::next(it);
            if (it == tree.end()) return {0, 0};
        }
        return {it->second.price, it->second.qty};
    };
    return (side == Side::Buy) ? find(books_[sid].bids_) : find(books_[sid].asks_);
}

bool VenueSlot::add_order(const Symbol &sym, Side side,
                          OrderId id, Price price, Quantity qty) {
    const SymbolId sid = symtab_.intern(sym);
    if (sid == hft::INVALID_SYMBOL_ID) return false;
    while (books_.size() <= (std::size_t)sid)
        if (!books_.emplace_back()) return false;

    books_[sid].add_order(side, id, price, qty);
    orders_syms_[id] = sid;
    
    return true;
}

ExecutionFill VenueSlot::execute_order(OrderId id, Quantity qty)
{
    // do i need any checks?
    return books_[orders_syms_[id]].execute_order(id, qty);
}

bool VenueSlot::cancel_order(OrderId id) {
    return books_[orders_syms_[id]].cancel_order(id);
}

bool VenueSlot::replace_order(OrderId old_id, OrderId new_id,
                               Price price, Quantity qty) {
    return books_[orders_syms_[old_id]].replace_order(old_id, new_id, price, qty);
}

// ---- FeedHandler --------------------------------------------------------

FeedHandler::FeedHandler(hft::IMarketDataSink &sink) : sink_(sink) {}
FeedHandler::~FeedHandler() = default;

const hft::IVenueState *FeedHandler::get_venue_state(hft::VenueId id) const {
    for (std::size_t i = 0; i < states_.size(); ++i)
        if (states_[i].venue_id() == id) return &states_[i];
    return nullptr;
}

// ! AI GEN STUB FOR NOW
void FeedHandler::handle_packet(const char *data, size_t len,
                                hft::VenueId venue_id) {
    if (!data || len == 0) return;

    // TODO: find or create VenueSlot — blocked on VenueSlot having a VenueId id_ field
    VenueSlot *slot = nullptr;
    if (!slot) return;

    auto frame = itch::unframe(std::span<const std::byte>{
        reinterpret_cast<const std::byte *>(data), len});
    if (!frame.ok()) return;

    // TODO: seq check — seq_ is private on VenueSlot; expose via method or make public
    // const auto status = slot->seq_.observe(frame.value().sequence_number);
    // if (status.kind == Gap)      { slot->set_stale(true); }
    // else if (status.kind == Dup) { return; }
    // else if (slot->is_stale())   { /* tick good_after_gap, clear at K=3 */ }

    auto decoded = itch::decode_message(frame.value());
    if (!decoded.ok()) return;

    Symbol        changed_sym{};
    ExecutionFill flow{};
    bool          changed = false;

    std::visit([&](const auto &msg) {
        using Msg = std::decay_t<decltype(msg)>;
        if constexpr (std::is_same_v<Msg, itch::AddOrderMessage>) {
            const Side side = msg.buy_sell_indicator == 'B' ? Side::Buy : Side::Sell;
            changed_sym = hft::make_symbol(msg.stock);
            changed = slot->add_order(changed_sym, side,
                          hft::common::swap64(msg.order_reference_number),
                          hft::common::swap32(msg.price),
                          hft::common::swap32(msg.shares));
        } else if constexpr (std::is_same_v<Msg, itch::OrderExecutedMessage>) {
            flow    = slot->execute_order(
                          hft::common::swap64(msg.order_reference_number),
                          hft::common::swap32(msg.executed_shares));
            changed = flow.valid;
            // TODO: set changed_sym from OrderRecord once execute_order is wired
        } else if constexpr (std::is_same_v<Msg, itch::OrderCancelMessage>) {
            changed = slot->cancel_order(
                          hft::common::swap64(msg.order_reference_number)
                          );
            // TODO: set changed_sym from OrderRecord once cancel_order is wired
        }
    }, decoded.value());

    if (changed)
        sink_.on_book_update(slot->build_update(changed_sym, hft::now(), flow));
}

} // namespace trading::feed

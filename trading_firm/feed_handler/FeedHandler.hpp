#pragma once

// TODO (multi-venue refactor — FeedHandler.cpp):
// 1. Define VenueSlot : public hft::IVenueState inside FeedHandler.cpp.
//    It owns: SymbolTable ref, order lookup table, FixedVector<Book>,
//    SequenceTracker, stale flag. Implements all IVenueState methods.
// 2. Replace Impl's flat fields with FixedVector<VenueSlot, MAX_VENUES>.
//    Add get_or_create_slot(VenueId) helper.
// 3. handle_packet dispatches ITCH messages to slot->add/execute/cancel_order,
//    then calls sink.on_book_update(slot->build_update(sym, hft::now(), flow)).
// 4. get_venue_state returns &slot (or nullptr). No more returning `this`.

#include "hft/fixed_vector.hpp"
#include "hft/interfaces/feed_handler.hpp"
#include "hft/interfaces/market_data_sink.hpp"
#include "hft/order_book.hpp"
#include "hft/protocol/itch_codec.hpp"
#include "hft/protocol/sequence.hpp"
#include "hft/symbol.hpp"
#include <unordered_map>

#include <memory>

namespace trading::feed {

namespace itch = hft::protocol::itch50;
using hft::BookUpdate, hft::IVenueState, hft::Price, hft::Quantity, hft::Symbol, hft::Side, hft::SymbolId,
    hft::ExecutionFill, hft::VenueId, hft::OrderId, hft::DepthEntry;
using OrderBook = hft::OrderBook<>;

class VenueSlot : public hft::IVenueState
{
  public:
    VenueSlot(hft::SymbolTable &symtab, VenueId id)
        : symtab_(symtab), id_(id), stale_(false), seq_{}, books_{}
    {
    }
    ~VenueSlot() override
    {
    }

    virtual VenueId venue_id() const noexcept override;
    virtual bool is_stale() const noexcept; // true while seq gap unrecovered (K=3 rule) or last update too ol overrided

    virtual SymbolId lookup_symbol(const Symbol &) const noexcept override;

    virtual BookUpdate build_update(const Symbol &, uint64_t recv_ns, const ExecutionFill &) const override;

    virtual DepthEntry depth_at(const Symbol &, Side, int level) const override; // ! custom impl coz implementation is book-specific

    virtual bool add_order(const Symbol &, Side, OrderId, Price, Quantity) override;

    virtual ExecutionFill execute_order(OrderId, Quantity) override;

    virtual bool cancel_order(OrderId) override;
    virtual bool replace_order(OrderId, OrderId, Price, Quantity) override;

    virtual void set_stale(bool) override;

  private:
    hft::SymbolTable &symtab_;
    VenueId id_;
    hft::FixedVector<OrderBook, hft::MAX_SYMBOLS> books_{};
    std::unordered_map<OrderId, SymbolId> orders_syms_{}; // ! optimize?
    bool stale_{};
    hft::protocol::SequenceTracker seq_{};
};

// FeedHandler owns one shared SymbolTable (passed to every VenueSlot).
// SE calls get_venue_state(vid)->lookup_symbol(sym) — never interns independently.
class FeedHandler final : public hft::IFeedHandler {
public:
  explicit FeedHandler(hft::IMarketDataSink &sink);
  ~FeedHandler() override;

  FeedHandler(const FeedHandler &) = delete;
  FeedHandler &operator=(const FeedHandler &) = delete;

  void handle_packet(const char *data, size_t len,
                     hft::VenueId venue_id = 0) override;
  const hft::IVenueState *get_venue_state(hft::VenueId venue_id) const override;

private:
  hft::IMarketDataSink &sink_;
  hft::SymbolTable syms_{};
  hft::FixedVector<VenueSlot, hft::MAX_VENUES> states_{};
};

} // namespace trading::feed

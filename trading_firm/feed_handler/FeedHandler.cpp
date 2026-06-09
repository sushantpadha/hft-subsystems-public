#include "FeedHandler.hpp"

namespace trading::feed {

void LimitOrderBook::add_order(hft::Side side, hft::OrderId order_id, hft::Price price, hft::Quantity qty) {
    // TODO(group1): Insert a resting order into the correct side of the L3 book.
    // Find or create the price level (bids sorted high->low, asks low->high),
    // append the order, and keep a running total_qty for fast BBO reads.
    (void)side;
    (void)order_id;
    (void)price;
    (void)qty;
    (void)bids;
    (void)asks;
}

void LimitOrderBook::execute_order(uint64_t order_id, hft::Quantity qty) {
    // TODO(group1): Find the resting order by id, reduce its quantity (and the
    // level's total_qty) by the executed amount, and remove it when it reaches 0.
    (void)order_id;
    (void)qty;
}

hft::BookUpdate LimitOrderBook::get_bbo() const { //! BboUpdate → BookUpdate
    // TODO(group1): Return the current best bid / best ask (price + aggregate
    // size) for this book. The top of `bids` / `asks` is the BBO once the book
    // is correctly sorted.
    hft::BookUpdate bbo{}; //! BboUpdate → BookUpdate
    bbo.symbol = symbol_;
    (void)bids;
    (void)asks;
    return bbo;
}

FeedHandler::FeedHandler(hft::IMarketDataSink& sink)
    : books_(std::make_unique<hft::FixedVector<LimitOrderBook, 16>>()), sink_(sink) {}

void FeedHandler::handle_packet(const char* data, size_t len, hft::VenueId venue_id) { //! added VenueId param
    // TODO(group1): Parse one MoldUDP-lite framed ITCH 5.0 datagram and update
    // the book (see README §1, subsystem 1).
    //
    // Provided helpers to use (all in common/ — no need to implement these):
    //
    //   #include "hft/protocol/itch_codec.hpp"
    //   #include "hft/protocol/sequence.hpp"
    //
    //   auto span = std::span{reinterpret_cast<const std::byte*>(data), len};
    //
    //   1. UNFRAME: auto fv = hft::protocol::itch50::unframe(span);
    //              if (!fv.ok()) return;  // malformed datagram, drop
    //              // fv.value() → FrameView { .sequence_number, .message_type, .body }
    //
    //   2. GAP DETECTION (your work — required):
    //              auto status = seq_tracker_.observe(fv.value().sequence_number);
    //              if (status.kind == SeqStatus::Kind::Gap) {
    //                  // Log the gap, flag the book stale — YOUR policy goes here.
    //                  std::cerr << "GAP: expected " << status.expected << "\n";
    //              }
    //              (Keep a hft::protocol::SequenceTracker seq_tracker_ member.)
    //
    //   3. DISPATCH: auto msg = hft::protocol::itch50::decode_message(fv.value());
    //              if (!msg.ok()) return;
    //              std::visit([&](auto& m) { /* handle AddOrderMessage / etc */ },
    //                         msg.value());
    //
    //   4. BOOK UPDATE (your work — the core lesson):
    //              For AddOrderMessage 'A':  call add_order(...) on the right book.
    //              For OrderExecutedMessage 'E': call execute_order(...).
    //              Use hft::common::load_be<uint32_t>(ptr) or swap32() to read fields.
    //
    //   5. PUBLISH BBO: sink_.on_book_update(book.get_bbo()); //! on_bbo_update → on_book_update

    (void)data;
    (void)len;
    (void)venue_id; //! suppress unused warning until group1 implements routing
    (void)books_;
    (void)sink_;
}

const hft::IVenueState* FeedHandler::get_venue_state(hft::VenueId) const {
    // TODO(group1): Return the IVenueState for the given venue (LimitOrderBook
    // should implement IVenueState so SE can pull depth during the callback).
    return nullptr;
}

const hft::BookUpdate& FeedHandler::get_bbo(const hft::Symbol& symbol) const { //! BboUpdate → BookUpdate; internal helper
    // TODO(group1): Return a reference to the latest BBO for `symbol`.
    (void)symbol;
    return empty_bbo_;
}

}  // namespace trading::feed

#include "FeedHandler.hpp"

#include "hft/endian.hpp"
#include "hft/fixed_vector.hpp"
#include "hft/protocol/itch_codec.hpp"
#include "hft/protocol/sequence.hpp"
#include "hft/timestamp.hpp"

#include <algorithm>
#include <cstring>
#include <limits>
#include <span>
#include <type_traits>
#include <variant>

namespace trading::feed {
namespace itch = hft::protocol::itch50;

namespace {

struct Order {
  hft::OrderId id{};
  hft::Side side{};
  hft::Price price{};
  hft::Quantity qty{};
};

struct Book {
  hft::Symbol symbol{};
  hft::FixedVector<Order, 4096> orders{};
};

hft::Symbol symbol_from(const char raw[8]) {
  hft::Symbol out{};
  std::memcpy(out.data(), raw, out.size());
  return out;
}

bool add(Book &book, hft::Side side, hft::OrderId id, hft::Price price,
         hft::Quantity qty) {
  return qty != 0 && book.orders.push_back(Order{id, side, price, qty});
}

const Order *find_order(const Book &book, hft::OrderId id) {
  for (const auto &o : book.orders)
    if (o.id == id) return &o;
  return nullptr;
}

bool reduce(Book &book, hft::OrderId id, hft::Quantity qty) {
  for (std::size_t i = 0; i < book.orders.size(); ++i) {
    Order &order = book.orders[i];
    if (order.id != id) continue;
    const hft::Quantity removed = std::min(order.qty, qty);
    order.qty -= removed;
    if (order.qty == 0) book.orders.erase_unstable(i);
    return true;
  }
  return false;
}

hft::BookUpdate quote(const Book &book) {
  hft::BookUpdate out{};
  out.symbol = book.symbol;
  hft::Price best_bid = std::numeric_limits<hft::Price>::min();
  hft::Price best_ask = std::numeric_limits<hft::Price>::max();

  for (const Order &order : book.orders) {
    if (order.side == hft::Side::Buy && order.price > best_bid) best_bid = order.price;
    if (order.side == hft::Side::Sell && order.price < best_ask) best_ask = order.price;
  }
  for (const Order &order : book.orders) {
    if (order.side == hft::Side::Buy && order.price == best_bid) out.bid_size += order.qty;
    if (order.side == hft::Side::Sell && order.price == best_ask) out.ask_size += order.qty;
  }
  if (out.bid_size != 0) out.bid_price = best_bid;
  if (out.ask_size != 0) out.ask_price = best_ask;
  return out;
}

// Nth price level (0=top) bids descending, asks ascending
// ! terrible naive impl :forgive me:
std::pair<hft::Price, hft::Quantity> depth_at(const Book &book, hft::Side side,
                                               int level) noexcept {
  hft::FixedVector<hft::Price, 64> prices;
  for (const auto &o : book.orders) {
    if (o.side != side || o.qty == 0) continue;
    bool seen = false;
    for (size_t i = 0; i < prices.size(); ++i)
      if (prices[i] == o.price) { seen = true; break; }
    if (!seen && !prices.full()) prices.push_back(o.price);
  }
  for (size_t i = 1; i < prices.size(); ++i) {
    hft::Price key = prices[i];
    int j = (int)i - 1;
    const bool asc = (side == hft::Side::Sell);
    while (j >= 0 && (asc ? prices[j] > key : prices[j] < key)) {
      prices[j + 1] = prices[j];
      --j;
    }
    prices[j + 1] = key;
  }
  if (level < 0 || (size_t)level >= prices.size()) return {hft::Price{}, 0u};
  const hft::Price target = prices[level];
  hft::Quantity total = 0;
  for (const auto &o : book.orders)
    if (o.side == side && o.price == target) total += o.qty;
  return {target, total};
}

} // namespace

class FeedHandler::Impl {
public:
  explicit Impl(hft::IMarketDataSink &s) : sink(s) {}

  Book *find(const hft::Symbol &symbol) {
    for (auto &book : books) if (book.symbol == symbol) return &book;
    return nullptr;
  }

  const Book *find(const hft::Symbol &symbol) const {
    for (const auto &book : books) if (book.symbol == symbol) return &book;
    return nullptr;
  }

  Book *get(const hft::Symbol &symbol) {
    if (Book *book = find(symbol)) return book;
    Book *book = books.emplace_back();
    if (book != nullptr) book->symbol = symbol;
    return book;
  }

  void mark_stale() {
    stale = true;
    good_after_gap = 0;
  }

  void cache(const hft::BookUpdate &update) {
    for (auto &old : latest) {
      if (old.symbol == update.symbol) {
        old = update;
        return;
      }
    }
    if (!latest.full()) latest.push_back(update);
  }

  hft::IMarketDataSink &sink;
  hft::FixedVector<Book, 16> books{};
  hft::FixedVector<hft::BookUpdate, 16> latest{};
  hft::protocol::SequenceTracker seq{};
  hft::BookUpdate empty{};
  hft::VenueId venue_id{0};
  bool has_venue{false};
  bool stale{false};
  uint8_t good_after_gap{0};
};

FeedHandler::FeedHandler(hft::IMarketDataSink &sink)
    : impl_(std::make_unique<Impl>(sink)) {}

FeedHandler::~FeedHandler() = default;

void FeedHandler::handle_packet(const char *data, size_t len, hft::VenueId venue_id) {
  if (data == nullptr || len == 0) return;
  impl_->venue_id = venue_id;
  impl_->has_venue = true;

  auto frame = itch::unframe(std::span<const std::byte>{
      reinterpret_cast<const std::byte *>(data), len});
  if (!frame.ok()) return;

  const auto seq = impl_->seq.observe(frame.value().sequence_number);
  if (seq.kind == hft::protocol::SeqStatus::Kind::Gap) impl_->mark_stale();
  else if (seq.kind == hft::protocol::SeqStatus::Kind::Duplicate) return;
  else if (impl_->stale && ++impl_->good_after_gap >= 3) impl_->stale = false;

  auto decoded = itch::decode_message(frame.value());
  if (!decoded.ok()) return;

  Book *changed = nullptr;
  hft::Price    flow_price{};
  hft::Quantity flow_qty{0};
  hft::Side     flow_aggressor{hft::Side::Buy};

  std::visit([&](const auto &msg) {
    using Msg = std::decay_t<decltype(msg)>;
    if constexpr (std::is_same_v<Msg, itch::AddOrderMessage>) {
      Book *book = impl_->get(symbol_from(msg.stock));
      if (book == nullptr) { impl_->mark_stale(); return; }
      const hft::Side side = msg.buy_sell_indicator == 'B' ? hft::Side::Buy
                                                           : hft::Side::Sell;
      const bool ok = add(*book, side,
                          hft::common::swap64(msg.order_reference_number),
                          hft::common::swap32(msg.price),
                          hft::common::swap32(msg.shares));
      if (!ok) impl_->mark_stale();
      changed = book;
    } else if constexpr (std::is_same_v<Msg, itch::OrderExecutedMessage>) {
      const auto id  = hft::common::swap64(msg.order_reference_number);
      const auto qty = hft::common::swap32(msg.executed_shares);
      for (auto &book : impl_->books) {
        const Order *o = find_order(book, id);
        if (!o) continue;
        flow_price     = o->price;
        flow_qty       = qty;
        // aggressor is the side that crossed the spread (opposite of resting)
        flow_aggressor = (o->side == hft::Side::Buy) ? hft::Side::Sell
                                                      : hft::Side::Buy;
        reduce(book, id, qty);
        changed = &book;
        break;
      }
    } else if constexpr (std::is_same_v<Msg, itch::OrderCancelMessage>) {
      const auto id  = hft::common::swap64(msg.order_reference_number);
      const auto qty = hft::common::swap32(msg.canceled_shares);
      for (auto &book : impl_->books)
        if (reduce(book, id, qty)) { changed = &book; break; }
    }
  }, decoded.value());

  if (changed == nullptr) return;
  hft::BookUpdate update  = quote(*changed);
  update.venue_id         = impl_->venue_id;
  update.has_gap          = impl_->stale;
  update.recv_ns          = hft::now();
  update.last_trade_price = flow_price;
  update.last_trade_qty   = flow_qty;
  if (flow_qty > 0)
    update.aggressor_side = flow_aggressor;
  impl_->cache(update);
  impl_->sink.on_book_update(update);
}

const hft::IVenueState *FeedHandler::get_venue_state(hft::VenueId venue_id) const {
  return !impl_->has_venue || venue_id == impl_->venue_id ? this : nullptr;
}

hft::VenueId FeedHandler::venue_id() const { return impl_->venue_id; }
bool FeedHandler::is_stale() const { return impl_->stale; }

const hft::BookUpdate &FeedHandler::bbo(const hft::Symbol &symbol) const {
  for (const auto &update : impl_->latest) if (update.symbol == symbol) return update;
  return impl_->empty;
}

hft::Quantity FeedHandler::depth_qty(const hft::Symbol &symbol, hft::Side side,
                                     int level) const {
  const Book *book = impl_->find(symbol);
  return book ? depth_at(*book, side, level).second : 0u;
}

hft::Price FeedHandler::depth_price(const hft::Symbol &symbol, hft::Side side,
                                    int level) const {
  const Book *book = impl_->find(symbol);
  return book ? depth_at(*book, side, level).first : hft::Price{};
}

} // namespace trading::feed

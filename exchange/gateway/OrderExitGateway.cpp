#include "OrderExitGateway.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <variant>

#include "hft/net/tcp.hpp"
#include "hft/protocol/ouch_codec.hpp"
#include "hft/endian.hpp"

namespace exchange::gateway {

namespace ouch42 = hft::protocol::ouch42;

namespace {
size_t encode_one(const Accept& acc, std::span<std::byte> out) {
    ouch42::OrderAcceptedMessage m{};
    m.message_type = 'A';
    m.timestamp = hft::common::swap64(static_cast<uint64_t>(acc.timestamp));
    std::copy(acc.user_order_token.begin(), acc.user_order_token.end(), m.user_order_token);
    m.buy_sell_indicator = ouch42::to_char(acc.buy_sell_indicator);
    m.shares = hft::common::swap32(acc.order_quantity);
    std::copy(acc.symbol.begin(), acc.symbol.end(), m.stock);
    m.price = hft::common::swap32(static_cast<uint32_t>(acc.price));
    m.time_in_force = hft::common::swap32((acc.tif == hft::TimeInForce::Ioc) ? 0u : 99999u);
    m.display = acc.is_displayed ? 'Y' : 'N';
    m.order_reference_number = hft::common::swap64(acc.order_reference_number);
    m.capacity = ouch42::to_char(acc.capacity);
    m.intermarket_sweep = 'N';
    m.minimum_quantity = hft::common::swap32(acc.minimum_quantity);
    m.cross_type = 'N';
    m.order_state = 'L';
    m.bbo_weight_indicator  = ' ';
    return ouch42::encode_accepted(m, out);
}

size_t encode_one(const Fill& f, std::span<std::byte> out) {
    ouch42::OrderExecutedMessage m{};
    m.message_type = 'E';
    m.timestamp = hft::common::swap64(static_cast<uint64_t>(f.timestamp));
    std::copy(f.user_order_token.begin(), f.user_order_token.end(), m.user_order_token);
    m.executed_shares = hft::common::swap32(f.shares);
    m.executed_price = hft::common::swap32(static_cast<uint32_t>(f.price));
    m.liquidity_flag = ouch42::to_char(f.role);
    m.match_number = hft::common::swap64(f.match_id);
    return ouch42::encode_executed(m, out);
}

size_t encode_one(const Cancel& c, std::span<std::byte> out) {
    ouch42::OrderCancelledMessage m{};
    m.message_type = 'C';
    m.timestamp = hft::common::swap64(static_cast<uint64_t>(c.timestamp));
    std::copy(c.user_order_token.begin(), c.user_order_token.end(), m.user_order_token);
    m.canceled_shares = hft::common::swap32(c.canceled_shares);
    m.cancel_reason = ouch42::to_char(c.reason);
    return ouch42::encode_cancelled(m, out);
}

size_t encode_one(const Reject& r, std::span<std::byte> out) {
    ouch42::OrderRejectedMessage m{};
    m.message_type  = 'J';
    m.timestamp     = hft::common::swap64(static_cast<uint64_t>(r.timestamp));
    std::copy(r.user_order_token.begin(), r.user_order_token.end(), m.user_order_token);
    m.reject_reason = ouch42::to_char(r.reason);
    return ouch42::encode_rejected(m, out);
}

size_t encode_ouch(const hft::ResponseItem& item, std::span<std::byte> out) {
    return std::visit([&](const auto& msg) { 
        return encode_one(msg, out); 
    }, item.msg);
}
}

OrderExitGateway::OrderExitGateway(hft::OuchRing* ouch, std::size_t n, ConnRegistry& reg, std::atomic<bool>& running):
    ouch_(ouch), 
    n_(n), 
    reg_(reg), 
    running_(running) {}

void OrderExitGateway::run() {
    hft::ResponseItem item;
    std::array<std::byte, 256> buf{};
    while (running_.load(std::memory_order_relaxed)) {
        for (std::size_t p = 0; p < n_; ++p) {
            if (!ouch_[p].try_pop(item)) continue;
            int fd;
            if (!reg_.fd_for(item.conn_id, fd)) continue;
            const size_t len = encode_ouch(item, buf);
            if (len == 0) continue;
            hft::net::write_all(fd, std::span<const std::byte>(buf.data(), len));
        }
    }
}

} // namespace exchange::gateway

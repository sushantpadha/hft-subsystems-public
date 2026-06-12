#pragma once
// OUCH 4.2 codec — encode and decode for TCP-framed order messages.
//
// OUCH over TCP has no MoldUDP-lite wrapper; the first byte of each message
// is the message_type, followed directly by the struct body. Use the TCP
// helpers in hft/net/tcp.hpp (read_exact / write_all) for socket I/O, then
// call these functions on the bytes you receive.
//
// Same byte-order convention as itch_codec.hpp: structs are wire-format
// (big-endian fields). Use hft::common::swap*/load_be to read host-order values.

#include <cstring>
#include <span>
#include <variant>
#include "hft/ouch_42.hpp"
#include "hft/result.hpp"
#include "hft/types.hpp"

namespace hft::protocol::ouch42 {

// ── decode (body span → struct) ───────────────────────────────────────────────
// "body" means the bytes AFTER the one-byte message_type has been consumed.

inline Result<EnterOrderMessage> decode_enter_order(std::span<const std::byte> body) {
    if (body.size() < sizeof(EnterOrderMessage) - 1)  // -1: message_type already consumed
        return Error{"EnterOrderMessage body too short"};
    EnterOrderMessage msg{};
    msg.message_type = 'O';
    std::memcpy(reinterpret_cast<char*>(&msg) + 1, body.data(), sizeof(msg) - 1);
    return msg;
}

inline Result<CancelOrderMessage> decode_cancel_order(std::span<const std::byte> body) {
    if (body.size() < sizeof(CancelOrderMessage) - 1)  // -1: message_type already consumed
        return Error{"CancelOrderMessage body too short"};
    CancelOrderMessage msg{};
    msg.message_type = 'X';
    std::memcpy(reinterpret_cast<char*>(&msg) + 1, body.data(), sizeof(msg) - 1);
    return msg;
}

inline Result<OrderAcceptedMessage> decode_accepted(std::span<const std::byte> body) {
    if (body.size() < sizeof(OrderAcceptedMessage) - 1)
        return Error{"OrderAcceptedMessage body too short"};
    OrderAcceptedMessage msg{};
    msg.message_type = 'A';
    std::memcpy(reinterpret_cast<char*>(&msg) + 1, body.data(), sizeof(msg) - 1);
    return msg;
}

inline Result<OrderExecutedMessage> decode_executed(std::span<const std::byte> body) {
    if (body.size() < sizeof(OrderExecutedMessage) - 1) return Error{"OrderExecutedMessage body too short"};
    OrderExecutedMessage msg{};
    msg.message_type = 'E';
    std::memcpy(reinterpret_cast<char*>(&msg) + 1, body.data(), sizeof(msg) - 1);
    return msg;
}

inline Result<OrderCancelledMessage> decode_cancelled(std::span<const std::byte> body) {
    if (body.size() < sizeof(OrderCancelledMessage) - 1)
        return Error{"OrderCancelledMessage body too short"};
    OrderCancelledMessage msg{};
    msg.message_type = 'C';
    std::memcpy(reinterpret_cast<char*>(&msg) + 1, body.data(), sizeof(msg) - 1);
    return msg;
}

inline Result<OrderRejectedMessage> decode_rejected(std::span<const std::byte> body) {
    if (body.size() < sizeof(OrderRejectedMessage) - 1)
        return Error{"OrderRejectedMessage body too short"};
    OrderRejectedMessage msg{};
    msg.message_type = 'J';
    std::memcpy(reinterpret_cast<char*>(&msg) + 1, body.data(), sizeof(msg) - 1);
    return msg;
}

// ── encode (struct → wire bytes, message_type byte included) ──────────────────

inline size_t encode_enter_order(const EnterOrderMessage& msg, std::span<std::byte> out) {
    if (out.size() < sizeof(msg)) return 0;
    std::memcpy(out.data(), &msg, sizeof(msg));
    return sizeof(msg);
}

inline size_t encode_cancel_order(const CancelOrderMessage& msg, std::span<std::byte> out){
    if (out.size() < sizeof(msg)) return 0;
    std::memcpy(out.data(), &msg, sizeof(msg));
    return sizeof(msg);
}

inline size_t encode_replace_order(const ReplaceOrderMessage& msg, std::span<std::byte> out) {
    if (out.size() < sizeof(msg)) return 0;
    std::memcpy(out.data(), &msg, sizeof(msg));
    return sizeof(msg);
}


inline size_t encode_accepted(const OrderAcceptedMessage& msg, std::span<std::byte> out) {
    if (out.size() < sizeof(msg)) return 0;
    std::memcpy(out.data(), &msg, sizeof(msg));
    return sizeof(msg);
}

inline size_t encode_executed(const OrderExecutedMessage& msg, std::span<std::byte> out) {
    if (out.size() < sizeof(msg)) return 0;
    std::memcpy(out.data(), &msg, sizeof(msg));
    return sizeof(msg);
}

inline size_t encode_cancelled(const OrderCancelledMessage& msg, std::span<std::byte> out) {
    if (out.size() < sizeof(msg)) return 0;
    std::memcpy(out.data(), &msg, sizeof(msg));
    return sizeof(msg);
}

inline size_t encode_rejected(const OrderRejectedMessage& msg, std::span<std::byte> out) {
    if (out.size() < sizeof(msg)) return 0;
    std::memcpy(out.data(), &msg, sizeof(msg));
    return sizeof(msg);
}

// ── dispatch variant ─────────────────────────────────────────────────────────

using AnyOuchMessage = std::variant<
    EnterOrderMessage,
    OrderAcceptedMessage,
    OrderExecutedMessage,
    OrderCancelledMessage,
    OrderRejectedMessage
>;

// Dispatch on message_type (the first byte of the full wire struct).
// body must include the message_type byte as body[0].
inline Result<AnyOuchMessage> decode_message(std::span<const std::byte> wire) {
    if (wire.empty()) return Error{"empty OUCH message"};
    const char type = static_cast<char>(wire[0]);
    const auto body = wire.subspan(1);
    switch (type) {
        case 'O': { auto r = decode_enter_order(body); if (!r.ok()) return r.error(); return AnyOuchMessage{r.value()}; }
        case 'A': { auto r = decode_accepted(body);    if (!r.ok()) return r.error(); return AnyOuchMessage{r.value()}; }
        case 'E': { auto r = decode_executed(body);    if (!r.ok()) return r.error(); return AnyOuchMessage{r.value()}; }
        case 'C': { auto r = decode_cancelled(body);   if (!r.ok()) return r.error(); return AnyOuchMessage{r.value()}; }
        case 'J': { auto r = decode_rejected(body);    if (!r.ok()) return r.error(); return AnyOuchMessage{r.value()}; }
        default: return Error{"unknown OUCH message_type"};
    }
}

constexpr char to_char(hft::Side s) noexcept {
    switch (s) {
        case hft::Side::Buy:  return 'B';
        case hft::Side::Sell: return 'S';
    }
    return '?';
}

constexpr char to_char(hft::CancelReason r) noexcept {
    switch (r) {
        case hft::CancelReason::UserRequest: return 'U';
        case hft::CancelReason::IocExpiry:   return 'I';
    }
    return '?';
}

constexpr char to_char(hft::RejectReason r) noexcept {
    switch (r) {
        case hft::RejectReason::BadPrice:     return 'B';
        case hft::RejectReason::SizeLimit:    return 'S';
        case hft::RejectReason::MarketClosed: return 'C';
        case hft::RejectReason::UnknownOrder: return 'N';
    }
    return '?';
}

constexpr char to_char(hft::LiquidityRole l) noexcept {
    switch (l) {
        case hft::LiquidityRole::Maker: return 'A';  
        case hft::LiquidityRole::Taker: return 'R'; 
    }
    return '?';
}

constexpr char to_char(hft::Capacity c) noexcept {
    switch (c) {
        case hft::Capacity::Agency: return 'A';  
        case hft::Capacity::Principal: return 'P';
        case hft::Capacity::Other: return 'O'; 
    }
    return '?';
}

}  // namespace hft::protocol::ouch42

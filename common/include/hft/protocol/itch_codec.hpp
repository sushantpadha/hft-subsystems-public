#pragma once
// ITCH 5.0 codec — encode, decode, and MoldUDP-lite framing.
//
// SCOPE: pure functions over bytes and POD structs. No book updates, no BBO
// computation, no gap-reaction policy — those stay in the subsystems.
//
// FIELD BYTE ORDER: the structs in itch_50.hpp are wire-format (big-endian).
// These functions copy bytes faithfully; callers use hft::common::swap*/load_be
// to read individual fields in host order. This is consistent with the rest of
// the codebase and keeps the codec free of per-field knowledge.

#include <cstring>
#include <span>
#include <variant>
#include "hft/itch_50.hpp"
#include "hft/result.hpp"
#include "hft/endian.hpp"
#include "hft/types.hpp"

namespace hft::protocol::itch50 {

// ── framing ──────────────────────────────────────────────────────────────────

// View into a received datagram: no copies, points into the caller's buffer.
struct FrameView {
    uint64_t                   sequence_number;  // host byte order
    uint16_t                   message_count;    // host byte order
    char                       message_type;
    std::span<const std::byte> body;             // bytes after MessageHeader
};

// Unframe one MoldUDP-lite datagram.
// Returns Error if the datagram is shorter than the combined headers.
inline Result<FrameView> unframe(std::span<const std::byte> datagram) {
    constexpr size_t kMinLen = sizeof(MoldUdpLiteHeader) + sizeof(MessageHeader);
    if (datagram.size() < kMinLen)
        return Error{"datagram too short for MoldUdpLiteHeader+MessageHeader"};

    const auto* mold = reinterpret_cast<const MoldUdpLiteHeader*>(datagram.data());
    const auto* hdr  = reinterpret_cast<const MessageHeader*>(
                           datagram.data() + sizeof(MoldUdpLiteHeader));

    return FrameView{
        common::swap64(mold->sequence_number),
        common::swap16(mold->message_count),
        hdr->message_type,
        datagram.subspan(kMinLen)
    };
}

// Frame one message into a caller-supplied buffer.
// Layout: [MoldUdpLiteHeader][MessageHeader][body]
// Returns bytes written, or 0 if out is too small.
inline size_t frame(char message_type,
                    std::span<const std::byte> body,
                    uint64_t sequence_number,
                    std::span<std::byte> out) {
    const size_t total = sizeof(MoldUdpLiteHeader) + sizeof(MessageHeader) + body.size();
    if (out.size() < total) return 0;

    auto* mold              = reinterpret_cast<MoldUdpLiteHeader*>(out.data());
    mold->sequence_number   = common::swap64(sequence_number);
    mold->message_count     = common::swap16(1);

    auto* hdr               = reinterpret_cast<MessageHeader*>(out.data() + sizeof(MoldUdpLiteHeader));
    hdr->length             = common::swap16(static_cast<uint16_t>(body.size() + 1));
    hdr->message_type       = message_type;

    std::memcpy(out.data() + sizeof(MoldUdpLiteHeader) + sizeof(MessageHeader),
                body.data(), body.size());
    return total;
}

// ── per-type decode (body span → struct) ─────────────────────────────────────

inline Result<AddOrderMessage> decode_add_order(std::span<const std::byte> body) {
    if (body.size() < sizeof(AddOrderMessage))
        return Error{"AddOrderMessage body too short"};
    AddOrderMessage msg{};
    std::memcpy(&msg, body.data(), sizeof(msg));
    return msg;
}

inline Result<OrderExecutedMessage> decode_executed(std::span<const std::byte> body) {
    if (body.size() < sizeof(OrderExecutedMessage))
        return Error{"OrderExecutedMessage body too short"};
    OrderExecutedMessage msg{};
    std::memcpy(&msg, body.data(), sizeof(msg));
    return msg;
}

inline Result<OrderCancelMessage> decode_cancel(std::span<const std::byte> body) {
    if (body.size() < sizeof(OrderCancelMessage))
        return Error{"OrderCancelMessage body too short"};
    OrderCancelMessage msg{};
    std::memcpy(&msg, body.data(), sizeof(msg));
    return msg;
}

inline Result<OrderReplaceMessage> decode_replace(std::span<const std::byte> body) {
    if (body.size() < sizeof(OrderReplaceMessage))
        return Error{"OrderReplaceMessage body too short"};
    OrderReplaceMessage msg{};
    std::memcpy(&msg, body.data(), sizeof(msg));
    return msg;
}

// ── per-type encode (struct → body bytes) ────────────────────────────────────
template <typename T>
concept OrderMessage = std::is_same_v<T, AddOrderMessage>
                        || std::is_same_v<T, OrderExecutedMessage>
                        || std::is_same_v<T, OrderCancelMessage>
                        || std::is_same_v<T, OrderExecutedWithPriceMessage>
                        || std::is_same_v<T, OrderReplaceMessage>;

template<OrderMessage T>
inline size_t encode_order(const T& msg, std::span<std::byte> out) {
    if (out.size() < sizeof(msg)) return 0;
    std::memcpy(out.data(), &msg, sizeof(msg));
    return sizeof(msg);
}

inline size_t encode_add_order(const AddOrderMessage& msg, std::span<std::byte> out) {
    return encode_order(msg, out);
}
inline size_t encode_executed(const OrderExecutedMessage& msg, std::span<std::byte> out) {
    return encode_order(msg, out);
}


// ── dispatch variant ─────────────────────────────────────────────────────────

using AnyItchMessage = std::variant<
    AddOrderMessage,
    OrderExecutedMessage,
    OrderCancelMessage,
    OrderReplaceMessage
>;

// Decode a FrameView all the way to a typed message.
// Returns Error for unknown message_type or a body that is too short.
inline Result<AnyItchMessage> decode_message(const FrameView& frame) {
    switch (frame.message_type) {
        case 'A': {
            auto r = decode_add_order(frame.body);
            if (!r.ok()) return r.error();
            return AnyItchMessage{r.value()};
        }
        case 'E': {
            auto r = decode_executed(frame.body);
            if (!r.ok()) return r.error();
            return AnyItchMessage{r.value()};
        }
        case 'D': {
            auto r = decode_cancel(frame.body);
            if (!r.ok()) return r.error();
            return AnyItchMessage{r.value()};
        }
        case 'U': {
            auto r = decode_replace(frame.body);
            if (!r.ok()) return r.error();
            return AnyItchMessage{r.value()};
        }
        default:
            return Error{"unknown ITCH message_type"};
    }
}

constexpr char to_char(hft::Side s) noexcept {
    switch (s) {
        case hft::Side::Buy:  return 'B';
        case hft::Side::Sell: return 'S';
    }
    return '?';
}

}  // namespace hft::protocol::itch50

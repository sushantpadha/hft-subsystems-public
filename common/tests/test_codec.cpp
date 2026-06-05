#include <gtest/gtest.h>
#include <cstring>
#include <array>
#include "hft/protocol/itch_codec.hpp"
#include "hft/protocol/ouch_codec.hpp"
#include "hft/protocol/sequence.hpp"
#include "hft/endian.hpp"

using namespace hft::protocol;
using namespace hft::common;

// ── helpers ───────────────────────────────────────────────────────────────────

// ── ITCH framing ──────────────────────────────────────────────────────────────

TEST(ItchCodec, UnframeRejectsShortDatagram) {
    std::array<std::byte, 4> tiny{};
    auto r = itch50::unframe(tiny);
    EXPECT_FALSE(r.ok());
}

TEST(ItchCodec, FrameUnframeRoundTrip) {
    // Build a body (fake 4-byte payload)
    std::array<std::byte, 4> body{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}};

    std::array<std::byte, 256> buf{};
    size_t written = itch50::frame('A', body, /*seq=*/7, buf);

    ASSERT_GT(written, 0u);

    auto r = itch50::unframe({buf.data(), written});
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value().sequence_number, 7u);
    EXPECT_EQ(r.value().message_type, 'A');
    ASSERT_EQ(r.value().body.size(), body.size());
    EXPECT_EQ(std::memcmp(r.value().body.data(), body.data(), body.size()), 0);
}

TEST(ItchCodec, FrameFailsIfBufferTooSmall) {
    std::array<std::byte, 2> body{};
    std::array<std::byte, 1> tiny{};  // way too small
    EXPECT_EQ(itch50::frame('A', body, 1, tiny), 0u);
}

// ── ITCH AddOrder round-trip ──────────────────────────────────────────────────

TEST(ItchCodec, AddOrderRoundTrip) {
    itch50::AddOrderMessage orig{};
    orig.order_reference_number = swap64(42);
    orig.buy_sell_indicator     = 'B';
    orig.shares                 = swap32(100);
    std::memcpy(orig.stock, "AAPL    ", 8);
    orig.price                  = swap32(15000);

    std::array<std::byte, sizeof(orig)> buf{};
    size_t written = itch50::encode_add_order(orig, buf);
    ASSERT_EQ(written, sizeof(orig));

    auto r = itch50::decode_add_order({buf.data(), written});
    ASSERT_TRUE(r.ok());
    const auto& dec = r.value();
    EXPECT_EQ(dec.buy_sell_indicator, 'B');
    EXPECT_EQ(swap32(dec.shares), 100u);
    EXPECT_EQ(swap32(dec.price), 15000u);
    EXPECT_EQ(swap64(dec.order_reference_number), 42u);
    EXPECT_EQ(std::string(dec.stock, 8), "AAPL    ");
}

TEST(ItchCodec, AddOrderRejectsShortBody) {
    std::array<std::byte, 2> tiny{};
    EXPECT_FALSE(itch50::decode_add_order(tiny).ok());
}

// ── ITCH OrderExecuted round-trip ─────────────────────────────────────────────

TEST(ItchCodec, OrderExecutedRoundTrip) {
    itch50::OrderExecutedMessage orig{};
    orig.order_reference_number = swap64(99);
    orig.executed_shares        = swap32(50);
    orig.match_number           = swap64(777);

    std::array<std::byte, sizeof(orig)> buf{};
    ASSERT_GT(itch50::encode_executed(orig, buf), 0u);

    auto r = itch50::decode_executed({buf.data(), buf.size()});
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(swap64(r.value().order_reference_number), 99u);
    EXPECT_EQ(swap32(r.value().executed_shares), 50u);
    EXPECT_EQ(swap64(r.value().match_number), 777u);
}

// ── ITCH dispatch variant ─────────────────────────────────────────────────────

TEST(ItchCodec, DispatchAddOrder) {
    itch50::AddOrderMessage msg{};
    msg.buy_sell_indicator = 'S';
    msg.shares             = swap32(25);

    std::array<std::byte, 256> datagram{};
    std::array<std::byte, sizeof(msg)> body{};
    itch50::encode_add_order(msg, body);
    itch50::frame('A', body, /*seq=*/1, datagram);

    auto fv = itch50::unframe(datagram);
    ASSERT_TRUE(fv.ok());

    auto r = itch50::decode_message(fv.value());
    ASSERT_TRUE(r.ok());
    ASSERT_TRUE(std::holds_alternative<itch50::AddOrderMessage>(r.value()));
    EXPECT_EQ(swap32(std::get<itch50::AddOrderMessage>(r.value()).shares), 25u);
}

TEST(ItchCodec, DispatchUnknownTypeReturnsError) {
    itch50::FrameView fv{1, 1, 'Z', {}};
    EXPECT_FALSE(itch50::decode_message(fv).ok());
}

// ── OUCH round-trips ─────────────────────────────────────────────────────────

TEST(OuchCodec, EnterOrderRoundTrip) {
    ouch42::EnterOrderMessage orig{};
    orig.message_type      = 'O';
    orig.buy_sell_indicator = 'B';
    orig.shares             = swap32(200);
    orig.price              = swap32(10000);
    std::memcpy(orig.user_order_token, "TOKEN000000001", 14);

    std::array<std::byte, sizeof(orig)> buf{};
    ASSERT_GT(ouch42::encode_enter_order(orig, buf), 0u);

    // dispatch from wire bytes
    auto r = ouch42::decode_message({buf.data(), buf.size()});
    ASSERT_TRUE(r.ok());
    ASSERT_TRUE(std::holds_alternative<ouch42::EnterOrderMessage>(r.value()));
    const auto& dec = std::get<ouch42::EnterOrderMessage>(r.value());
    EXPECT_EQ(dec.buy_sell_indicator, 'B');
    EXPECT_EQ(swap32(dec.shares), 200u);
    EXPECT_EQ(swap32(dec.price), 10000u);
}

TEST(OuchCodec, OrderAcceptedRoundTrip) {
    ouch42::OrderAcceptedMessage orig{};
    orig.message_type            = 'A';
    orig.order_reference_number  = swap64(12345);
    orig.order_state             = 'L';

    std::array<std::byte, sizeof(orig)> buf{};
    ASSERT_GT(ouch42::encode_accepted(orig, buf), 0u);

    auto r = ouch42::decode_message({buf.data(), buf.size()});
    ASSERT_TRUE(r.ok());
    ASSERT_TRUE(std::holds_alternative<ouch42::OrderAcceptedMessage>(r.value()));
    EXPECT_EQ(swap64(std::get<ouch42::OrderAcceptedMessage>(r.value()).order_reference_number), 12345u);
}

TEST(OuchCodec, DispatchUnknownTypeReturnsError) {
    std::array<std::byte, 4> wire{std::byte{'Z'}, std::byte{0}, std::byte{0}, std::byte{0}};
    EXPECT_FALSE(ouch42::decode_message(wire).ok());
}

TEST(OuchCodec, EmptyWireReturnsError) {
    EXPECT_FALSE(ouch42::decode_message({}).ok());
}

// ── Sequence tracker ─────────────────────────────────────────────────────────

TEST(SequenceTracker, FirstObserveIsAlwaysOk) {
    SequenceTracker t;
    auto s = t.observe(42);
    EXPECT_EQ(s.kind, SeqStatus::Kind::Ok);
}

TEST(SequenceTracker, ConsecutiveIsOk) {
    SequenceTracker t;
    t.observe(1);
    auto s = t.observe(2);
    EXPECT_EQ(s.kind, SeqStatus::Kind::Ok);
}

TEST(SequenceTracker, GapDetected) {
    SequenceTracker t;
    t.observe(1);
    auto s = t.observe(4);  // skipped 2 and 3
    EXPECT_EQ(s.kind, SeqStatus::Kind::Gap);
    EXPECT_EQ(s.expected, 2u);
}

TEST(SequenceTracker, DuplicateDetected) {
    SequenceTracker t;
    t.observe(5);
    auto s = t.observe(5);
    EXPECT_EQ(s.kind, SeqStatus::Kind::Duplicate);
}

TEST(SequenceTracker, ResetClearsState) {
    SequenceTracker t;
    t.observe(10);
    t.reset();
    // After reset, first observe is always Ok regardless of value
    auto s = t.observe(1);
    EXPECT_EQ(s.kind, SeqStatus::Kind::Ok);
}

// ── endian load_be / store_be ─────────────────────────────────────────────────

TEST(Endian, LoadStoreU32RoundTrip) {
    const uint32_t val = 0xDEADBEEF;
    std::array<std::byte, 4> buf{};
    hft::common::store_be<uint32_t>(buf.data(), val);
    EXPECT_EQ(hft::common::load_be<uint32_t>(buf.data()), val);
}

TEST(Endian, StoreU16BigEndian) {
    // 0x0102 stored big-endian should be {0x01, 0x02}
    std::array<std::byte, 2> buf{};
    hft::common::store_be<uint16_t>(buf.data(), 0x0102u);
    EXPECT_EQ(static_cast<uint8_t>(buf[0]), 0x01u);
    EXPECT_EQ(static_cast<uint8_t>(buf[1]), 0x02u);
}

TEST(Endian, LoadU64BigEndian) {
    // {0x00,...,0x01} in big-endian is 1
    std::array<std::byte, 8> buf{};
    buf[7] = std::byte{0x01};
    EXPECT_EQ(hft::common::load_be<uint64_t>(buf.data()), 1u);
}

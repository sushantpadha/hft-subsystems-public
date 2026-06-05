#pragma once
#include <cstdint>

namespace hft::protocol::itch50 {

#pragma pack(push, 1)

    // MoldUDP-lite outer frame (Decision 2 — Option B).
    // Every UDP datagram begins with this header, followed by message_count
    // ITCH 5.0 (MessageHeader + body) pairs. All fields big-endian.
    //
    // Groups 1 and 4 depend on this struct — do not change it after the
    // interface freeze without Group 5 sign-off.
    struct MoldUdpLiteHeader {
        uint64_t sequence_number;  // monotonic per-datagram counter; 0 = heartbeat
        uint16_t message_count;    // number of ITCH messages in this datagram
    };

    // Message Header
    // NASDAQ ITCH 5.0 messages on the wire are prefixed with a 2-byte message length
    struct MessageHeader {
        uint16_t length;        // Length of message (excluding this length field)
        char message_type;      // e.g. 'S', 'R', 'A', 'E', 'D', 'U'
    };

    // System Event Message ('S')
    struct SystemEventMessage {
        uint16_t stock_locate;
        uint16_t tracking_number;
        uint8_t timestamp[6];   // 48-bit nanoseconds since midnight
        char event_code;        // 'O' = Start of Messages, 'S' = Start of System hours, etc.
    };

    // Stock Directory Message ('R')
    struct StockDirectoryMessage {
        uint16_t stock_locate;
        uint16_t tracking_number;
        uint8_t timestamp[6];
        char stock[8];          // Stock symbol, right-padded with spaces
        char market_category;   // 'Q' = Nasdaq Global Select, etc.
        char financial_status_indicator;
        uint32_t round_lot_size;
        char round_lots_only;
        char issue_classification;
        char issue_sub_type[2];
        char authenticity;      // 'P' = Production, 'T' = Test
        char short_sale_threshold_indicator;
        char ipo_flag;
        char luld_reference_price_tier;
        char etp_flag;
        uint32_t etp_leverage_factor;
        char inverse_indicator;
    };

    // Add Order - No MPID Attribution ('A')
    struct AddOrderMessage {
        uint16_t stock_locate;
        uint16_t tracking_number;
        uint8_t timestamp[6];
        uint64_t order_reference_number;
        char buy_sell_indicator; // 'B' = Buy, 'S' = Sell
        uint32_t shares;
        char stock[8];
        uint32_t price;          // Price with 4 implied decimal places (divide by 10000.0)
    };

    // Order Executed Message ('E')
    struct OrderExecutedMessage {
        uint16_t stock_locate;
        uint16_t tracking_number;
        uint8_t timestamp[6];
        uint64_t order_reference_number;
        uint32_t executed_shares;
        uint64_t match_number;
    };

    // Order Executed With Price Message ('C')
    struct OrderExecutedWithPriceMessage {
        uint16_t stock_locate;
        uint16_t tracking_number;
        uint8_t timestamp[6];
        uint64_t order_reference_number;
        uint32_t executed_shares;
        uint64_t match_number;
        char printable;          // 'Y' = Yes, 'N' = No
        uint32_t execution_price;
    };

    // Order Cancel Message ('D')
    struct OrderCancelMessage {
        uint16_t stock_locate;
        uint16_t tracking_number;
        uint8_t timestamp[6];
        uint64_t order_reference_number;
        uint32_t canceled_shares;
    };

    // Order Replace Message ('U')
    struct OrderReplaceMessage {
        uint16_t stock_locate;
        uint16_t tracking_number;
        uint8_t timestamp[6];
        uint64_t original_order_reference_number;
        uint64_t new_order_reference_number;
        uint32_t shares;
        uint32_t price;
    };

#pragma pack(pop)

}

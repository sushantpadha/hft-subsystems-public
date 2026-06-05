#pragma once
#include <cstdint>

namespace hft::protocol::ouch42 {

#pragma pack(push, 1)

    // OUCH Inbound (Client -> Exchange) Messages

    // Enter Order ('O')
    struct EnterOrderMessage {
        char message_type;          // 'O'
        char user_order_token[14];  // Unique order token (ASCII, space padded)
        char buy_sell_indicator;    // 'B' = Buy, 'S' = Sell
        uint32_t shares;
        char stock[8];              // Stock ticker symbol (ASCII, space padded)
        uint32_t price;             // Price with 4 implied decimal places
        uint32_t time_in_force;     // SECONDS, or 99999 for Good-till-Cancel
        char display;               // 'Y' = Display, 'N' = Anonymous
        char capacity;              // 'O' = Other, 'A' = Agency, 'P' = Principal
        char intermarket_sweep;     // 'Y' = Yes, 'N' = No
        uint32_t minimum_quantity;
        char cross_type;            // 'N' = Continuous Market, 'O' = Opening Cross, 'C' = Closing Cross
        char customer_type;         // 'R' = Retail, 'N' = Non-Retail
    };

    // Cancel Order ('X')
    struct CancelOrderMessage {
        char message_type;          // 'X'
        char user_order_token[14];  // Match token of original order
        uint32_t shares;            // Quantity to cancel, 0 = cancel entire remaining quantity
    };

    // Replace Order ('U')
    struct ReplaceOrderMessage {
        char message_type;          // 'U'
        char existing_token[14];    // Original user order token
        char replacement_token[14]; // New user order token
        uint32_t shares;
        uint32_t price;
        uint32_t time_in_force;
        char display;
        uint32_t minimum_quantity;
    };

    // OUCH Outbound (Exchange -> Client) Messages

    // System Event ('S')
    struct SystemEventMessage {
        char message_type;          // 'S'
        uint64_t timestamp;         // Nanoseconds since midnight (big-endian)
        char event_code;            // 'S' = Start of Day, 'E' = End of Day
    };

    // Order Accepted ('A')
    struct OrderAcceptedMessage {
        char message_type;          // 'A'
        uint64_t timestamp;
        char user_order_token[14];
        char buy_sell_indicator;
        uint32_t shares;
        char stock[8];
        uint32_t price;
        uint32_t time_in_force;
        char display;
        uint64_t order_reference_number; // Exchange assigned order ID
        char capacity;
        char intermarket_sweep;
        uint32_t minimum_quantity;
        char cross_type;
        char order_state;           // 'L' = Live
        char bbo_weight_indicator;  // Weighting info for exchanges
    };

    // Order Executed ('E')
    struct OrderExecutedMessage {
        char message_type;          // 'E'
        uint64_t timestamp;
        char user_order_token[14];
        uint32_t executed_shares;
        uint32_t executed_price;
        char liquidity_flag;        // 'A' = Added, 'R' = Removed, etc.
        uint64_t match_number;      // Exchange match execution ID
    };

    // Order Cancelled ('C')
    struct OrderCancelledMessage {
        char message_type;          // 'C'
        uint64_t timestamp;
        char user_order_token[14];
        uint32_t canceled_shares;
        char cancel_reason;         // 'U' = User requested, 'I' = IOC expiry, etc.
    };

    // Order Rejected ('J')
    struct OrderRejectedMessage {
        char message_type;          // 'J'
        uint64_t timestamp;
        char user_order_token[14];
        char reject_reason;         // 'B' = Bad price, 'S' = Size limit, 'C' = Closed, etc.
    };

#pragma pack(pop)

}

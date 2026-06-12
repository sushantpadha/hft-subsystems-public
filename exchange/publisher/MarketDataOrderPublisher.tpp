template <typename T>
void publish_order(char type, const T& msg) {
    std::array<std::byte, sizeof(msg)> body{};
    encode_order(msg, body);   // struct → bytes
    
    std::array<std::byte, 512> datagram{};
    const uint64_t seq = next_seq_.fetch_add(1UL, std::memory_order_relaxed);
    size_t n = hft::protocol::itch50::frame(type, body, seq, datagram);
    //   // datagram[0..n] is: [MoldUdpLiteHeader][MessageHeader][AddOrderMessage]
    
    // sendto is atomic!
    const ssize_t sent = sendto(socket_fd_, datagram.data(), n, 0,
        reinterpret_cast<sockaddr*>(&dest_addr_), sizeof(dest_addr_));

    std::cout << "[md_publisher] publish type=" << type
              << " seq=" << seq
              << " bytes=" << n
              << " sent=" << sent;

    if constexpr (std::is_same_v<T, hft::protocol::itch50::AddOrderMessage>) {
        std::string symbol;
        symbol.reserve(8);
        for (char c : msg.stock) {
            symbol.push_back(c == '\0' ? '.' : c);
        }
        std::cout << " ref=" << hft::common::swap64(msg.order_reference_number)
                  << " side=" << msg.buy_sell_indicator
                  << " qty=" << hft::common::swap32(msg.shares)
                  << " symbol=" << symbol
                  << " price=" << hft::common::swap32(msg.price) / 10000.0;
    } else if constexpr (std::is_same_v<T, hft::protocol::itch50::OrderExecutedMessage>) {
        std::cout << " ref=" << hft::common::swap64(msg.order_reference_number)
                  << " qty=" << hft::common::swap32(msg.executed_shares)
                  << " match=" << hft::common::swap64(msg.match_number);
    } else if constexpr (std::is_same_v<T, hft::protocol::itch50::OrderCancelMessage>) {
        std::cout << " ref=" << hft::common::swap64(msg.order_reference_number)
                  << " canceled=" << hft::common::swap32(msg.canceled_shares);
    } else if constexpr (std::is_same_v<T, hft::protocol::itch50::OrderExecutedWithPriceMessage>) {
        std::cout << " ref=" << hft::common::swap64(msg.order_reference_number)
                  << " qty=" << hft::common::swap32(msg.executed_shares)
                  << " match=" << hft::common::swap64(msg.match_number)
                  << " printable=" << msg.printable
                  << " price=" << hft::common::swap32(msg.execution_price) / 10000.0;
    }

    if (sent != static_cast<ssize_t>(n)) {
        std::cout << " status=send_failed";
    }
    std::cout << "\n";
 
}

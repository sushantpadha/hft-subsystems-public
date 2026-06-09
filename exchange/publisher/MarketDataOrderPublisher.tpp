template <typename T, typename F>
void publish_order(char type, const T& msg, F encode_order) {
    std::array<std::byte, sizeof(msg)> body{};
    encode_order(msg, body);   // struct → bytes
    
    std::array<std::byte, 512> datagram{};
    size_t n = hft::protocol::itch50::frame(type, body, 
        next_seq_.fetch_add(1UL, std::memory_order_relaxed), datagram);
    //   // datagram[0..n] is: [MoldUdpLiteHeader][MessageHeader][AddOrderMessage]
    
    // sendto is atomic!
    sendto(socket_fd_, datagram.data(), n, 0,
        reinterpret_cast<sockaddr*>(&dest_addr_), sizeof(dest_addr_));
 
}
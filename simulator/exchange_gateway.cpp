#include <iostream>
#include <cstring>
#include <chrono>
#include <thread>
#include <vector>

#ifdef _WIN32
    // Windows headers
#else
    #include <sys/socket.h>
    #include <netinet/in.h>
    #include <unistd.h>
#endif

#include <atomic>
#include "hft/ouch_42.hpp"
#include "hft/endian.hpp"

using namespace hft::protocol::ouch42;
using namespace hft::common;

const int PORT = 12346;

// Global atomic ID counters to generate unique, thread-safe references across all client connections
std::atomic<uint64_t> g_next_order_ref{500000};
std::atomic<uint64_t> g_next_match_id{900000};

void handle_client(int client_fd) {
    std::cout << "[Exchange] Client connected on OUCH gateway" << std::endl;
    char buffer[1024];

    while (true) {
        // Read OUCH message.
        // OUCH messages start with a 1-byte message type.
        ssize_t bytes_read = recv(client_fd, buffer, sizeof(buffer), 0);
        if (bytes_read <= 0) {
            std::cout << "[Exchange] Client disconnected" << std::endl;
            break;
        }

        char msg_type = buffer[0];
        
        if (msg_type == 'O') { // Enter Order Request
            if (static_cast<size_t>(bytes_read) < sizeof(EnterOrderMessage)) {
                std::cerr << "[Exchange] Incomplete OUCH Order Message" << std::endl;
                continue;
            }

            EnterOrderMessage order;
            std::memcpy(&order, buffer, sizeof(EnterOrderMessage));

            // Extract token for response
            char token[14];
            std::memcpy(token, order.user_order_token, 14);

            uint32_t qty = swap32(order.shares);
            uint32_t price = swap32(order.price);
            char side = order.buy_sell_indicator;

            std::cout << "[Exchange] Received Order: Token=" << std::string_view(token, 14)
                      << ", Side=" << side << ", Qty=" << qty << ", Price=" << (price / 10000.0) << std::endl;

            // 1. Send OrderAcceptedMessage ('A')
            OrderAcceptedMessage ack{};
            ack.message_type = 'A';
            ack.timestamp = swap64(std::chrono::system_clock::now().time_since_epoch().count());
            std::memcpy(ack.user_order_token, token, 14);
            ack.buy_sell_indicator = side;
            ack.shares = swap32(qty);
            std::memcpy(ack.stock, order.stock, 8);
            ack.price = swap32(price);
            ack.time_in_force = order.time_in_force;
            ack.display = order.display;
            ack.order_reference_number = swap64(g_next_order_ref.fetch_add(1));
            ack.capacity = order.capacity;
            ack.intermarket_sweep = order.intermarket_sweep;
            ack.minimum_quantity = order.minimum_quantity;
            ack.cross_type = order.cross_type;
            ack.order_state = 'L'; // Live

            send(client_fd, &ack, sizeof(OrderAcceptedMessage), 0);
            std::cout << "[Exchange] Sent OrderAccepted for Token=" << std::string_view(token, 14) << std::endl;

            // 2. Mock a fill shortly after (for simulation purposes, fill after 50ms)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));

            OrderExecutedMessage exec{};
            exec.message_type = 'E';
            exec.timestamp = swap64(std::chrono::system_clock::now().time_since_epoch().count());
            std::memcpy(exec.user_order_token, token, 14);
            exec.executed_shares = swap32(qty); // Full fill
            exec.executed_price = swap32(price);
            exec.liquidity_flag = 'A'; // Added
            exec.match_number = swap64(g_next_match_id.fetch_add(1));

            send(client_fd, &exec, sizeof(OrderExecutedMessage), 0);
            std::cout << "[Exchange] Sent OrderExecuted (Full Fill) for Token=" << std::string_view(token, 14) << std::endl;

        } else if (msg_type == 'X') { // Cancel Order Request
            if (static_cast<size_t>(bytes_read) < sizeof(CancelOrderMessage)) {
                continue;
            }

            CancelOrderMessage cancel;
            std::memcpy(&cancel, buffer, sizeof(CancelOrderMessage));

            char token[14];
            std::memcpy(token, cancel.user_order_token, 14);
            uint32_t shares_to_cancel = swap32(cancel.shares);

            std::cout << "[Exchange] Received Cancel Request for Token=" << std::string_view(token, 14) 
                      << ", Qty=" << shares_to_cancel << std::endl;

            OrderCancelledMessage cancel_ack{};
            cancel_ack.message_type = 'C';
            cancel_ack.timestamp = swap64(std::chrono::system_clock::now().time_since_epoch().count());
            std::memcpy(cancel_ack.user_order_token, token, 14);
            cancel_ack.canceled_shares = swap32(shares_to_cancel == 0 ? 100 : shares_to_cancel); // Mock qty
            cancel_ack.cancel_reason = 'U'; // User request

            send(client_fd, &cancel_ack, sizeof(OrderCancelledMessage), 0);
            std::cout << "[Exchange] Sent OrderCancelled for Token=" << std::string_view(token, 14) << std::endl;
        } else {
            std::cout << "[Exchange] Unknown message type received: " << msg_type << std::endl;
        }
    }

    close(client_fd);
}

int main() {
    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) {
        std::cerr << "Failed to create TCP socket" << std::endl;
        return 1;
    }

    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(PORT);

    if (bind(server_fd, (struct sockaddr*)&address, sizeof(address)) < 0) {
        std::cerr << "Failed to bind to port " << PORT << std::endl;
        return 1;
    }

    if (listen(server_fd, 3) < 0) {
        std::cerr << "Listen failed" << std::endl;
        return 1;
    }

    std::cout << "[Exchange] OUCH TCP Gateway listening on port " << PORT << std::endl;

    while (true) {
        sockaddr_in client_addr{};
        socklen_t addr_len = sizeof(client_addr);
        int client_fd = accept(server_fd, (struct sockaddr*)&client_addr, &addr_len);
        if (client_fd >= 0) {
            // Spin off a thread to handle client
            std::thread(handle_client, client_fd).detach();
        }
    }

    close(server_fd);
    return 0;
}

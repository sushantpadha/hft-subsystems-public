#include <iostream>
#include <string>
#include <vector>
#include <thread>
#include <chrono>
#include <cstring>
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <arpa/inet.h>

#include "hft/ouch_42.hpp"
#include "hft/endian.hpp"

using namespace hft::protocol::ouch42;
using namespace hft::common;

/**
 * Mock OUCH 4.2 Exchange Gateway
 * Listens for TCP connections and processes order requests.
 */
class OuchExchange {
public:
    OuchExchange(std::string name, int port) : name_(std::move(name)), port_(port) {}

    void run() {
        int server_fd = socket(AF_INET, SOCK_STREAM, 0);
        int opt = 1;
        setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = INADDR_ANY;
        address.sin_port = htons(port_);

        if (bind(server_fd, (struct sockaddr*)&address, sizeof(address)) < 0) {
            perror("bind failed");
            return;
        }

        if (listen(server_fd, 3) < 0) {
            perror("listen failed");
            return;
        }

        std::cout << "Mock OUCH Exchange [" << name_ << "] listening on port " << port_ << "..." << std::endl;

        while (true) {
            int client_fd = accept(server_fd, nullptr, nullptr);
            if (client_fd < 0) continue;
            std::cout << "[" << name_ << "] Client connected!" << std::endl;
            
            // Handle client in a separate thread
            std::thread([this, client_fd]() {
                this->handle_client(client_fd);
            }).detach();
        }
    }

private:
    void handle_client(int fd) {
        uint64_t order_ref = 1000000;
        uint64_t match_num = 5000000;

        while (true) {
            char type;
            ssize_t n = recv(fd, &type, 1, MSG_WAITALL);
            if (n <= 0) break;

            if (type == 'O') { // Enter Order
                EnterOrderMessage msg;
                msg.message_type = 'O';
                recv(fd, (char*)&msg + 1, sizeof(EnterOrderMessage) - 1, MSG_WAITALL);

                std::cout << "[" << name_ << "] Received Order for " << std::string(msg.stock, 8) 
                          << " Qty: " << swap32(msg.shares) 
                          << " Price: " << swap32(msg.price) << std::endl;

                // 1. Send Accepted Message
                OrderAcceptedMessage acc{};
                acc.message_type = 'A';
                acc.timestamp = swap64(std::chrono::system_clock::now().time_since_epoch().count());
                std::memcpy(acc.user_order_token, msg.user_order_token, 14);
                acc.buy_sell_indicator = msg.buy_sell_indicator;
                acc.shares = msg.shares;
                std::memcpy(acc.stock, msg.stock, 8);
                acc.price = msg.price;
                acc.order_reference_number = swap64(++order_ref);
                acc.order_state = 'L';

                send(fd, &acc, sizeof(acc), 0);

                // 2. Simulate Matching Latency (e.g., 100 microseconds)
                std::this_thread::sleep_for(std::chrono::microseconds(100));

                // 3. Send Execution Message
                OrderExecutedMessage exe{};
                exe.message_type = 'E';
                exe.timestamp = swap64(std::chrono::system_clock::now().time_since_epoch().count());
                std::memcpy(exe.user_order_token, msg.user_order_token, 14);
                exe.executed_shares = msg.shares;
                exe.executed_price = msg.price;
                exe.match_number = swap64(++match_num);

                send(fd, &exe, sizeof(exe), 0);
            }
        }
        std::cout << "[" << name_ << "] Client disconnected." << std::endl;
        close(fd);
    }

    std::string name_;
    int port_;
};

int main(int argc, char** argv) {
    std::string name = "EXCHANGE";
    int port = 23456;
    if (argc > 1) name = argv[1];
    if (argc > 2) port = std::stoi(argv[2]);

    OuchExchange exchange(name, port);
    exchange.run();

    return 0;
}

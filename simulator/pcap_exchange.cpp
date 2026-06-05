#include <iostream>
#include <string>
#include <chrono>
#include <thread>
#include <pcap.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cstring>
#include <netinet/ip.h>
#include <netinet/udp.h>
#include <net/ethernet.h>

#include "hft/itch_50.hpp"
#include "hft/endian.hpp"

// Simple MoldUDP64 Header (Simplified for Mock)
#pragma pack(push, 1)
struct MoldHeader {
    char session[10];       // Session ID
    uint64_t sequence;      // Sequence number of the first message in this packet
    uint16_t count;         // Number of messages in this packet
};
#pragma pack(pop)

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: pcap_exchange <file.pcap>" << std::endl;
        return 1;
    }

    std::string pcap_file = argv[1];
    const char* DEST_IP = "127.0.0.1";
    const int PORT = 12345;

    // Setup UDP Socket
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in dest_addr{};
    dest_addr.sin_family = AF_INET;
    dest_addr.sin_port = htons(PORT);
    inet_pton(AF_INET, DEST_IP, &dest_addr.sin_addr);

    char errbuf[PCAP_ERRBUF_SIZE];
    pcap_t* handle = pcap_open_offline(pcap_file.c_str(), errbuf);
    if (!handle) {
        std::cerr << "Error opening PCAP: " << errbuf << std::endl;
        return 1;
    }

    std::cout << "Mock NASDAQ Exchange: Replaying " << pcap_file << " to " << DEST_IP << ":" << PORT << "..." << std::endl;

    struct pcap_pkthdr* header;
    const u_char* packet;
    uint64_t seq = 1;
    uint64_t first_pcap_ns = 0;
    uint64_t start_wall_ns = 0;

    char send_buffer[1500]; // Standard MTU size

    while (pcap_next_ex(handle, &header, &packet) >= 0) {
        // --- 1. Extract Payload (Eth/IP/UDP) ---
        const struct ether_header* eth = (const struct ether_header*)packet;
        if (ntohs(eth->ether_type) != ETHERTYPE_IP) continue;
        const struct ip* ip = (const struct ip*)(packet + sizeof(struct ether_header));
        if (ip->ip_p != IPPROTO_UDP) continue;
        const struct udphdr* udp = (const struct udphdr*)(packet + sizeof(struct ether_header) + ip->ip_hl * 4);
        const char* payload = (const char*)udp + sizeof(struct udphdr);
        uint16_t payload_len = ntohs(udp->uh_ulen) - sizeof(struct udphdr);

        // --- 2. Precise Timing ---
        uint64_t pcap_ns = (uint64_t)header->ts.tv_sec * 1000000000ULL + (uint64_t)header->ts.tv_usec * 1000ULL;
        if (first_pcap_ns == 0) {
            first_pcap_ns = pcap_ns;
            start_wall_ns = std::chrono::steady_clock::now().time_since_epoch().count();
        }
        uint64_t target_ns = start_wall_ns + (pcap_ns - first_pcap_ns);
        while (static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()) < target_ns) {
            #if defined(__x86_64__)
                __builtin_ia32_pause();
            #endif
        }

        // --- 3. Wrap in MoldUDP64 and Send ---
        MoldHeader mold;
        std::memcpy(mold.session, "SESS000001", 10);
        mold.sequence = hft::common::swap64(seq++);
        mold.count = hft::common::swap16(1); // One ITCH message per packet for simplicity

        std::memcpy(send_buffer, &mold, sizeof(mold));
        std::memcpy(send_buffer + sizeof(mold), payload, payload_len);

        sendto(sock, send_buffer, sizeof(mold) + payload_len, 0, (struct sockaddr*)&dest_addr, sizeof(dest_addr));
    }

    std::cout << "Replay finished." << std::endl;
    pcap_close(handle);
    close(sock);
    return 0;
}

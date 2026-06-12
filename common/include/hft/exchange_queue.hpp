#pragma once
#include <variant>
#include "ouch_42.hpp"
#include "spsc_ring_buffer.hpp"
#include "interfaces/matching_engine.hpp"
#include "types.hpp"

namespace hft{

struct WorkItem{
    ConnId conn_id{};
    SeqNo seq{};
    char kind{};
    char route_stock[8]{};      // 8-byte symbol for partition routing; producer fills it
                                // for BOTH enters and cancels (CancelOrderMessage has no stock)

    union{
        protocol::ouch42::EnterOrderMessage enter;
        protocol::ouch42::CancelOrderMessage cancel;
    };

    WorkItem(): conn_id(0), seq(0), kind(0), route_stock{}, enter{} {}


};

struct ResponseItem{
    ConnId conn_id{};
    std::variant<Accept,Fill,Cancel,Reject> msg{};
};

inline constexpr size_t kIngressDepth = 1024;
inline constexpr size_t kPartitionDepth = 1024;
inline constexpr size_t kEgressDepth = 4096;

using IngressRing = SpscRingBuffer<WorkItem, kIngressDepth>;
using PartitionRing = SpscRingBuffer<WorkItem,kPartitionDepth>;
using OuchRing = SpscRingBuffer<ResponseItem,kEgressDepth>;
}
#pragma once

#include "hft/interfaces/strategy.hpp"
#include "hft/interfaces/execution_listener.hpp"
#include "hft/event.hpp"
#include "hft/types.hpp"
#include "../SEContext.hpp"
#include <array>
#include <cstdint>

namespace trading::strategy {

class CrossVenueStrategy : public hft::IStrategy, public hft::IExecutionListener {
private:
    const SEContext& ctx_;
    hft::ISmartOrderRouter* router_{nullptr};

    struct ArbState { int persist_count{0}; bool has_pending{false}; };
    std::array<std::array<ArbState, MAX_VENUES>, MAX_BOOKS> st_{};
    std::array<hft::BookUpdate, MAX_BOOKS> latest_updates_{};

    static constexpr int      PERSIST_MIN   = 2;
    static constexpr uint32_t SIZE_MIN      = 5;
    static constexpr uint64_t FRESHNESS_NS  = 1000000;
    static constexpr int64_t  MAX_LONG      = 50;

    static bool is_stale(const hft::BookUpdate& bu) noexcept {
        return bu.recv_ns == 0 || hft::is_fresh(bu.recv_ns, FRESHNESS_NS) == false;
    }

public:
    CrossVenueStrategy(const SEContext& ctx) : ctx_(ctx) {}
    void set_router(hft::ISmartOrderRouter* r) override { router_ = r; }
    void on_update(const hft::BookUpdate& u) override;

    void on_order_accepted (const hft::protocol::ouch42::OrderAcceptedMessage&)  override {}
    void on_order_executed (const hft::protocol::ouch42::OrderExecutedMessage&)  override { clear_all_pending(); }
    void on_order_cancelled(const hft::protocol::ouch42::OrderCancelledMessage&) override { clear_all_pending(); }
    void on_order_rejected (const hft::protocol::ouch42::OrderRejectedMessage&)  override { clear_all_pending(); }

private:
    void clear_all_pending() noexcept {
        for (auto& row : st_) for (auto& s : row) s.has_pending = false;
    }
};

}  // namespace trading::strategy
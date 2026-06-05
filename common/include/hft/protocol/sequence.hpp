#pragma once
// MoldUDP-lite sequence tracker — detect gaps and duplicates.
//
// SCOPE: detection only. This class tells you *that* a gap occurred and how
// large it was. What to *do* about it (flag the book stale, request a
// retransmit, etc.) is the Feed Handler's graded responsibility.

#include <cstdint>

namespace hft::protocol {

struct SeqStatus {
    enum class Kind { Ok, Gap, Duplicate } kind{Kind::Ok};
    uint64_t expected{};  // on Gap: the sequence number we expected to see
};

class SequenceTracker {
public:
    // Call once per received datagram, passing the sequence_number from the
    // MoldUdpLiteHeader (already in host byte order).
    //
    // First call always returns Ok — there is no prior value to compare against.
    SeqStatus observe(uint64_t seq) noexcept {
        if (!initialized_) {
            last_seq_   = seq;
            initialized_ = true;
            return {SeqStatus::Kind::Ok, seq};
        }
        if (seq == last_seq_ + 1) {
            last_seq_ = seq;
            return {SeqStatus::Kind::Ok, seq};
        }
        if (seq <= last_seq_) {
            return {SeqStatus::Kind::Duplicate, last_seq_ + 1};
        }
        // Gap: seq > last_seq_ + 1
        const uint64_t expected = last_seq_ + 1;
        last_seq_ = seq;
        return {SeqStatus::Kind::Gap, expected};
    }

    uint64_t last() const noexcept { return last_seq_; }

    void reset() noexcept {
        last_seq_    = 0;
        initialized_ = false;
    }

private:
    uint64_t last_seq_{0};
    bool     initialized_{false};
};

}  // namespace hft::protocol

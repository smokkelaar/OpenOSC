#pragma once
#include "openosc/decode/protocols/cp.hpp"
#include <cstdint>

namespace openosc::decoding {
struct CpHistoryEntry {
    uint64_t timestampUs = 0; // Scope uptime (monotonic), not wall-clock time.
    int16_t positiveMv = 0, negativeMv = 0;
    uint32_t frequencyMilliHz = 0;
    uint16_t dutyPermille = 0;
    protocols::CpState state = protocols::CpState::Unknown;
    bool hasPwm = false;
};

// Small, volatile log of confirmed CP state transitions. Two consecutive records must agree, so a
// single noisy capture cannot add a false state. Entries are exposed oldest-to-newest for scrolling.
class CpHistory {
public:
    static constexpr unsigned Capacity = 10;
    static constexpr unsigned Confirmations = 2;

    bool observe(const CpHistoryEntry &sample) {
        if (!candidateValid_ || sample.state != candidate_) {
            candidate_ = sample.state;
            candidateCount_ = 1;
            candidateValid_ = true;
            return false;
        }
        if (candidateCount_ < Confirmations) ++candidateCount_;
        if (candidateCount_ < Confirmations || (count_ && at(count_ - 1).state == candidate_)) return false;
        entries_[next_] = sample;
        next_ = (next_ + 1) % Capacity;
        if (count_ < Capacity) ++count_;
        ++revision_;
        return true;
    }
    void reset() { count_ = next_ = candidateCount_ = 0; candidateValid_ = false; ++revision_; }
    unsigned size() const { return count_; }
    uint32_t revision() const { return revision_; }
    const CpHistoryEntry &at(unsigned chronologicalIndex) const {
        const unsigned oldest = (next_ + Capacity - count_) % Capacity;
        return entries_[(oldest + chronologicalIndex) % Capacity];
    }
    const CpHistoryEntry *latest() const { return count_ ? &at(count_ - 1) : nullptr; }
private:
    CpHistoryEntry entries_[Capacity]{};
    uint32_t revision_ = 0;
    unsigned count_ = 0, next_ = 0;
    protocols::CpState candidate_ = protocols::CpState::Unknown;
    uint8_t candidateCount_ = 0;
    bool candidateValid_ = false;
};
} // namespace openosc::decoding

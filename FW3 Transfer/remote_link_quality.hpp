#pragma once

namespace fw3::transfer::remote {

inline constexpr int weakRoundTripMs = 100;

// One delayed acknowledgement is not enough to suggest changing networks.
class LinkQuality {
public:
    bool sample(int roundTripMs) noexcept {
        if (roundTripMs < 0) {
            weakSamples_ = goodSamples_ = 0;
            return false;
        }
        if (roundTripMs < weakRoundTripMs) {
            weakSamples_ = 0;
            if (++goodSamples_ == 3) {
                warned_ = false;
                goodSamples_ = 0;
            }
            return false;
        }
        goodSamples_ = 0;
        if (warned_ || ++weakSamples_ < 3) return false;
        warned_ = true;
        return true;
    }

private:
    unsigned weakSamples_{}, goodSamples_{};
    bool warned_{};
};

}

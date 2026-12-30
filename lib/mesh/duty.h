// duty.h — a cap on the share of time this node transmits (`duty`, CTRL_SET_DUTY).
//
// The node earns airtime at `percent` of real time and spends it on every frame it sends.
// Up to DUTY_WINDOW_MS × percent can be saved up, so a node that has been quiet may send
// a burst. A frame may go out while the balance is not negative; link ACKs always go (the
// sender is waiting for them) and are paid for afterwards, so the balance can go below
// zero and the next frames wait until it is made up. 100 % = no limit, nothing is held.
// No I/O and no clock of its own: the caller passes millis().
#pragma once

#include <stdint.h>

namespace mesh {

constexpr uint32_t DUTY_WINDOW_MS = 600000;   // airtime is averaged over ten minutes
constexpr uint8_t  DUTY_NO_LIMIT  = 100;

class DutyLimit {
public:
    // 1..100; anything else is refused.
    bool set(uint8_t percent, uint32_t now_ms) {
        if (percent < 1 || percent > 100) return false;
        pct_ = percent; last_ = now_ms; bal_ = cap();    // a new limit starts with a full balance
        return true;
    }
    uint8_t percent() const { return pct_; }
    bool    limited() const { return pct_ < DUTY_NO_LIMIT; }

    // May a frame that is not a link ACK go out now?
    bool may_send(uint32_t now_ms) {
        if (!limited()) return true;
        earn(now_ms);
        if (bal_ >= 0) return true;
        if (!holding_) { holding_ = true; held_++; }
        return false;
    }
    // A frame of this airtime was handed to the radio.
    void spent(uint32_t now_ms, uint32_t air_ms) {
        holding_ = false;
        if (!limited()) return;
        earn(now_ms);
        if (air_ms > DUTY_WINDOW_MS) air_ms = DUTY_WINDOW_MS;
        bal_ -= (int32_t)(air_ms * 100);
        if (bal_ < -cap()) bal_ = -cap();
    }
    // Milliseconds until a frame may go out; 0 = now.
    uint32_t wait_ms(uint32_t now_ms) {
        if (!limited()) return 0;
        earn(now_ms);
        return bal_ >= 0 ? 0 : (uint32_t)((-bal_ + pct_ - 1) / pct_);
    }
    uint32_t held() const { return held_; }    // times a frame had to wait

private:
    // The balance is kept in hundredths of a millisecond of airtime, so 1 % earns whole units.
    int32_t cap() const { return (int32_t)(DUTY_WINDOW_MS * pct_); }
    void earn(uint32_t now_ms) {
        uint32_t el = now_ms - last_;
        last_ = now_ms;
        if (el > DUTY_WINDOW_MS) el = DUTY_WINDOW_MS;
        bal_ += (int32_t)(el * pct_);
        if (bal_ > cap()) bal_ = cap();
    }
    uint8_t  pct_ = DUTY_NO_LIMIT;
    int32_t  bal_ = 0;
    uint32_t last_ = 0;
    uint32_t held_ = 0;
    bool     holding_ = false;
};

} // namespace mesh

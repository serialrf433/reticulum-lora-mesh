#pragma once
#include <stdint.h>

namespace mesh {

// Watches a transmission or channel scan whose end the radio reports by an interrupt. If that
// never comes the radio waits for ever: deaf and mute, while the rest of the node runs on and
// the hardware watchdog sees nothing wrong. Seen on hardware: the chip had lost its settings
// (it answered, but refused commands), as after a dip in its supply.
enum class RadioWatch : uint8_t {
    WAIT,      // not overdue
    SERVICE,   // overdue, but the radio's interrupt line is up: only the edge was missed
    RECOVER    // overdue and silent, or a command was refused: set the radio up again
};

inline RadioWatch radio_watch(bool waiting, uint32_t started_ms, uint32_t limit_ms,
                              uint32_t now_ms, bool irq_line, bool refused) {
    if (refused) return RadioWatch::RECOVER;
    if (!waiting || (uint32_t)(now_ms - started_ms) < limit_ms) return RadioWatch::WAIT;
    return irq_line ? RadioWatch::SERVICE : RadioWatch::RECOVER;
}

// Limits with room to spare: one that is too short would cut off a frame on the air.
inline uint32_t radio_tx_limit_ms(uint32_t airtime_ms) { return airtime_ms + airtime_ms / 2 + 200; }
inline uint32_t radio_cad_limit_ms(uint8_t sf, uint32_t bw_hz) {       // a scan takes 2 to 8 symbols
    return (uint32_t)((32ull * 1000u << sf) / bw_hz) + 100;
}

// A transmitter whose transmissions do not end keeps its amplifier on until the watch above gives
// up. Retried for ever, one faulty node covers the channel for the whole mesh (seen: every node
// in range read -20 to -50 dBm of noise and heard nobody). After FAILS_MAX failures in a row the
// node keeps quiet, then tries one frame; each further failure doubles the pause, up to QUIET_MAX_MS.
// One transmission that ends clears it all.
class TxGuard {
public:
    static constexpr uint8_t  FAILS_MAX    = 4;
    static constexpr uint32_t QUIET_MIN_MS = 60000, QUIET_MAX_MS = 960000;
    void failed(uint32_t now_ms) {
        if (fails_ < 255) fails_++;
        if (fails_ < FAILS_MAX) return;
        pause_ms_ = !pause_ms_ ? QUIET_MIN_MS : pause_ms_ >= QUIET_MAX_MS / 2 ? QUIET_MAX_MS : pause_ms_ * 2;
        until_ms_ = now_ms + pause_ms_; quiet_ = true; holds_++;
    }
    void sent() { fails_ = 0; pause_ms_ = 0; quiet_ = false; }
    // May a frame go out now? After a pause: one, and its failure starts the next, longer pause.
    bool may_send(uint32_t now_ms) {
        if (!quiet_) return true;
        if ((int32_t)(now_ms - until_ms_) < 0) return false;
        quiet_ = false; fails_ = FAILS_MAX - 1;
        return true;
    }
    bool     quiet() const    { return quiet_; }
    uint32_t pause_ms() const { return quiet_ ? pause_ms_ : 0; }
    uint8_t  fails() const    { return fails_; }
    uint32_t holds() const    { return holds_; }      // times it went quiet
private:
    uint8_t  fails_ = 0;
    bool     quiet_ = false;
    uint32_t pause_ms_ = 0, until_ms_ = 0, holds_ = 0;
};

}  // namespace mesh

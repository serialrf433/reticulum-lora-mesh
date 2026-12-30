// noise_floor.h: the noise a node hears, from the radio's signal meter while it listens.
// MeshCore averages 64 readings below a limit that follows its last result. The quietest
// quarter of 64 needs no limit, which could stick, and holds with frames on the air for up to
// three quarters of the time (seen on hardware just after a start, when every neighbour answers).
// That gives one figure per 6.4 s. A single figure can still be off: a loud neighbour on the
// air for most of those seconds reads as noise. So the node keeps the last 32 figures (about
// three and a half minutes) and reports their median, which a few such windows do not move
// and which follows a real change within two minutes. The highest of the 32 is kept beside it
// (`peak`): noise that comes in bursts shows there and not in the median.
// Unit-tested in test/test_noise_floor.
#pragma once
#include <stdint.h>

namespace mesh {

class NoiseFloor {
public:
    static const uint8_t  SAMPLES   = 64;
    static const uint8_t  FIGURES   = 32;     // 6.4 s each: the median covers about 3.5 minutes
    static const uint32_t PERIOD_MS = 100;    // so a figure covers at least 6 seconds

    bool due(uint32_t now_ms) const { return (uint32_t)(now_ms - last_ms_) >= PERIOD_MS; }
    void add(float dbm, uint32_t now_ms) {
        last_ms_ = now_ms;
        if (!(dbm > -127.0f && dbm < 0.0f)) return;      // the meter has no reading yet
        const int8_t v = (int8_t)(dbm - 0.5f);
        uint8_t i = n_++;                                // kept sorted
        for (; i && s_[i - 1] > v; i--) s_[i] = s_[i - 1];
        s_[i] = v;
        if (n_ == SAMPLES) { figure(s_[SAMPLES / 4]); n_ = 0; }
    }
    // The receiver was set up again (every five minutes): the readings of the figure in
    // progress straddle that and are dropped. The figures already made stay.
    void restart() { n_ = 0; }
    // Forget everything, as after a start.
    void clear() { n_ = 0; fn_ = 0; fat_ = 0; dbm_ = 0; peak_ = 0; }
    int8_t dbm() const { return dbm_; }                  // the median; 0 = not known yet
    int8_t peak() const { return peak_; }                // the highest figure; 0 = not known yet
    int8_t last() const { return fn_ ? f_[(uint8_t)(fat_ + FIGURES - 1) % FIGURES] : 0; }   // the newest figure

private:
    void figure(int8_t v) {
        f_[fat_] = v; fat_ = (uint8_t)((fat_ + 1) % FIGURES);
        if (fn_ < FIGURES) fn_++;
        int8_t t[FIGURES];                               // the kept figures, sorted
        for (uint8_t k = 0; k < fn_; k++) {
            uint8_t i = k;
            for (; i && t[i - 1] > f_[k]; i--) t[i] = t[i - 1];
            t[i] = f_[k];
        }
        dbm_ = t[(fn_ - 1) / 2]; peak_ = t[fn_ - 1];     // of an even number, the lower middle one
    }
    int8_t   s_[SAMPLES] = {};
    int8_t   f_[FIGURES] = {};
    uint8_t  n_ = 0, fn_ = 0, fat_ = 0;
    int8_t   dbm_ = 0, peak_ = 0;
    uint32_t last_ms_ = 0;
};

}  // namespace mesh

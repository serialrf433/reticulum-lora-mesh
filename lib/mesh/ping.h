// ping.h — ask a node to answer, and learn the route both ways.
//
// A PING travels to its target as ordinary routed unicast. Every node that takes it in on
// the way, and the target itself, adds one entry: who it is and how well it heard the
// frame. The target answers with a PONG that carries those entries back, and the nodes on
// the way back add theirs the same way. The node that asked ends up with both routes, hop
// by hop, each with the signal the hop was received at.
//
// An entry is added when a frame is received, so a detour, a second try by another route
// and a hop sent blind (lib/mesh/blind.h) all show as they happened.
//
// Wire layout inside a PKT_PING payload:
//   u8 op (1 = PING, 2 = PONG) | u16 seq (LE) | u8 n_out | u8 n_back |
//   (n_out + n_back) x { id[4], u8 sig, i8 snr }
// id: the first four bytes of the node id. sig: bits 0-6 = signal as -dBm (0..127),
//   bit 7 = the frame arrived as a blind frame. snr: whole dB.
// A PING has n_back = 0. Firmware that does not know PKT_PING passes nothing on.
//
// Portable: no radio, no clock of its own.
#pragma once
#include <stdint.h>
#include <string.h>
#include "mesh_types.h"

namespace mesh {

enum PingOp : uint8_t { PING_ASK = 1, PING_ANSWER = 2 };

constexpr uint8_t  PING_HEAD       = 5;
constexpr uint8_t  PING_ENTRY      = 6;
constexpr uint8_t  PING_MAX_HOPS   = 16;      // entries one way: DEFAULT_TTL
constexpr uint16_t PING_MAX_BYTES  = PING_HEAD + 2 * PING_MAX_HOPS * PING_ENTRY;   // 197
constexpr uint16_t PING_WAY_TEXT   = 344;     // room for one way as text (ping_way_text)
constexpr uint8_t  PING_PENDING    = 4;       // pings one node waits for at a time
constexpr uint32_t PING_TIMEOUT_MS = 30000;
constexpr uint32_t PING_ANSWER_GAP_MS = 2000; // a node answers one ping in this time, whoever asks

struct PingHop {
    uint8_t id[4];
    int16_t rssi;      // dBm, -127..0
    int8_t  snr;       // dB
    bool    blind;
};

struct PingMsg {
    uint8_t  op = 0;
    uint16_t seq = 0;
    uint8_t  n_out = 0, n_back = 0;
    PingHop  out[PING_MAX_HOPS];
    PingHop  back[PING_MAX_HOPS];
};

inline uint16_t ping_build_ask(uint16_t seq, uint8_t* o, uint16_t cap) {
    if (cap < PING_HEAD) return 0;
    o[0] = PING_ASK; o[1] = (uint8_t)seq; o[2] = (uint8_t)(seq >> 8); o[3] = 0; o[4] = 0;
    return PING_HEAD;
}

// Length of a well-formed message, 0 if `m` is not one.
inline uint16_t ping_len(const uint8_t* m, uint16_t len) {
    if (len < PING_HEAD || (m[0] != PING_ASK && m[0] != PING_ANSWER)) return 0;
    if (m[3] > PING_MAX_HOPS || m[4] > PING_MAX_HOPS || (m[0] == PING_ASK && m[4] != 0)) return 0;
    uint16_t want = (uint16_t)(PING_HEAD + (m[3] + m[4]) * PING_ENTRY);
    return want == len ? want : 0;
}

// Add this node's entry to the message in `m` (`len` bytes, room for `cap`): to the way out
// of a PING, to the way back of a PONG. Returns the new length; `len` unchanged when the
// list is full (the message still travels), 0 when `m` is not a ping message.
uint16_t ping_add(uint8_t* m, uint16_t len, uint16_t cap, node_id_t me, float rssi, float snr, bool blind);

// Turn a received PING (this node's entry already added) into the PONG for it, in place.
inline bool ping_answer(uint8_t* m, uint16_t len) {
    if (!ping_len(m, len) || m[0] != PING_ASK) return false;
    m[0] = PING_ANSWER;
    return true;
}

inline bool ping_parse(const uint8_t* m, uint16_t len, PingMsg* p) {
    if (!ping_len(m, len)) return false;
    p->op = m[0]; p->seq = (uint16_t)(m[1] | (m[2] << 8)); p->n_out = m[3]; p->n_back = m[4];
    const uint8_t* e = m + PING_HEAD;
    for (uint8_t i = 0; i < p->n_out + p->n_back; i++, e += PING_ENTRY) {
        PingHop& h = i < p->n_out ? p->out[i] : p->back[i - p->n_out];
        memcpy(h.id, e, 4); h.rssi = (int16_t)-(e[4] & 0x7F); h.blind = (e[4] & 0x80) != 0; h.snr = (int8_t)e[5];
    }
    return true;
}

// The pings a node has sent and still waits for.
class PingWait {
public:
    // A ping goes out. Returns its sequence number, 0 when too many are waiting.
    uint16_t sent(node_id_t to, uint32_t now_ms) {
        for (uint8_t i = 0; i < PING_PENDING; i++) {
            Slot& s = w_[i];
            if (s.used) continue;
            if (!++seq_) ++seq_;
            s.used = true; s.to = to; s.seq = seq_; s.at = now_ms;
            return seq_;
        }
        return 0;
    }
    // An answer came. True if it was waited for; `*took_ms` is then the time it took.
    bool answered(node_id_t from, uint16_t seq, uint32_t now_ms, uint32_t* took_ms) {
        for (uint8_t i = 0; i < PING_PENDING; i++)
            if (w_[i].used && w_[i].seq == seq && w_[i].to == from) { *took_ms = now_ms - w_[i].at; w_[i].used = false; return true; }
        return false;
    }
    // One ping that has waited too long: removed and reported. False when there is none.
    bool expired(uint32_t now_ms, node_id_t* to, uint16_t* seq) {
        for (uint8_t i = 0; i < PING_PENDING; i++)
            if (w_[i].used && (uint32_t)(now_ms - w_[i].at) >= PING_TIMEOUT_MS) { *to = w_[i].to; *seq = w_[i].seq; w_[i].used = false; return true; }
        return false;
    }

private:
    struct Slot { bool used = false; node_id_t to = {}; uint16_t seq = 0; uint32_t at = 0; };
    Slot w_[PING_PENDING];
    uint16_t seq_ = 0;
};

// One way of a well-formed message as text: "AABBCCDD/-97/-4" for each hop, "," between,
// "b" after a hop that arrived blind; "-" for none. `back` picks the way back.
int ping_way_text(const uint8_t* m, bool back, char* out, int cap);

} // namespace mesh

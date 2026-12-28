// blind.h — frames for hops that work one way only.
//
// A hop is confirmed by the next node (link_arq.h), so it carries traffic only if both ends
// hear each other. Where that fails, a frame goes out BLIND: to everyone in reach, with no
// confirmation asked. A node that hears a blind frame for somebody else
//   - carries it on by its own confirmed route, if it has a good one (CARRY), or
//   - repeats it blind, while the frame's blind budget lasts (REPEAT).
// So a frame travels blind only until it meets a node that knows the way. Delivery is
// confirmed end to end by what rides on the mesh (Reticulum), not here.
//
// A blind frame is a link-broadcast frame with LINK_FLAG_BLIND. Its link header is reused:
//   prev_hop = blind_tag() of the node that sent this copy,
//   link_seq = blind budget left (how many more nodes may send it blind, this one included).
// Firmware without this delivers such a frame when it is the destination and passes
// nothing on.
//
// Pure logic, no radio and no clock of its own. Tested in test/test_blind and in the mesh
// simulation of test/test_mesh.
#pragma once
#include <stdint.h>
#include <string.h>
#include "mesh_types.h"
#include "router.h"

namespace mesh {

constexpr uint8_t  BLIND_BUDGET     = 2;       // blind transmissions a frame may make in one stretch
constexpr float    BLIND_GOOD_COST  = 25.0f;   // a route cheaper than this has every hop confirmed (an unconfirmed hop costs 50)
constexpr uint8_t  BLIND_SLOTS      = 4;       // frames waiting for their turn
constexpr uint8_t  BLIND_RECENT     = 12;      // packets already dealt with
constexpr uint16_t BLIND_FRAME_MAX  = 255;
constexpr uint8_t  BLIND_HEARD_STOP = 2;       // a repeat is dropped after this many other copies were heard
constexpr uint16_t BLIND_SHARE_PERMILLE = 50;  // share of time spent repeating other nodes' frames (5 %)
constexpr uint32_t BLIND_BURST_MS   = 4000;    // most airtime that can be saved up

// One byte that names a node well enough to tell "this came from my own next hop".
inline uint8_t blind_tag(node_id_t id) {
    uint8_t t = 0x5A;
    for (uint8_t i = 0; i < sizeof(id.b); i++) t = (uint8_t)((t << 1 | t >> 7) ^ id.b[i]);
    return t;
}

// Must a frame for next hop `nh` go blind? Yes without a next hop, without an alias to
// address it by (it has never named us: it does not hear us), or while it leaves frames
// unanswered.
inline bool blind_needed(const Router& r, node_id_t nh) {
    return nh.is_zero() || r.link_addr_for(nh) == ALIAS_NONE || r.link_distrusted(nh);
}

enum class BlindAct : uint8_t { NONE, CARRY, REPEAT };
struct BlindPlan { BlindAct act; node_id_t next_hop; };

// What to do with a blind frame for `dst` heard from the node tagged `from_tag`, with
// `budget` blind sends and `ttl` hops left.
inline BlindPlan blind_plan(const Router& r, node_id_t dst, uint8_t from_tag, uint8_t budget, uint8_t ttl) {
    if (ttl <= 1) return {BlindAct::NONE, {}};
    const Route* rt = r.routes().find(dst);
    // Our route is no use if it leads back to the sender (it just failed there), or is
    // not confirmed hop by hop: then we know no more than the sender did.
    if (rt && rt->cost < BLIND_GOOD_COST && blind_tag(rt->next_hop) != from_tag && !blind_needed(r, rt->next_hop))
        return {BlindAct::CARRY, rt->next_hop};
    if (budget > 1) return {BlindAct::REPEAT, {}};
    return {BlindAct::NONE, {}};
}

// Frames waiting a random moment before they are carried on or repeated, so that several
// nodes that heard the same blind frame do not all answer it.
class BlindQueue {
public:
    enum Offer : uint8_t { QUEUED, KNOWN, FULL };

    // A blind frame was heard. KNOWN: already dealt with, or it is waiting here and this
    // was one more copy of it.
    Offer offer(node_id_t src, uint16_t pkt_id, BlindAct act, const uint8_t* frame, uint16_t len, uint32_t due_ms) {
        if (recent(src, pkt_id)) return KNOWN;
        Slot* s = find(src, pkt_id);
        if (s) { copy_heard(s); return KNOWN; }
        if (len > BLIND_FRAME_MAX) return FULL;
        for (uint8_t i = 0; i < BLIND_SLOTS; i++) {
            if (slots_[i].used) continue;
            Slot& n = slots_[i];
            n.used = true; n.src = src; n.pkt_id = pkt_id; n.act = act; n.heard = 0; n.due_ms = due_ms; n.len = len;
            memcpy(n.frame, frame, len);
            return QUEUED;
        }
        return FULL;
    }
    // Somebody was heard sending this packet on by a confirmed hop: it is in good hands.
    // True if a waiting frame was dropped for it.
    bool carried(node_id_t src, uint16_t pkt_id) {
        Slot* s = find(src, pkt_id);
        if (!s) return false;
        done(s);
        return true;
    }
    // The next frame whose time has come: copied to `out` (BLIND_FRAME_MAX bytes), removed
    // and remembered. Returns its length, 0 when none is due.
    uint16_t due(uint32_t now_ms, uint8_t* out, BlindAct* act) {
        for (uint8_t i = 0; i < BLIND_SLOTS; i++) {
            Slot& s = slots_[i];
            if (!s.used || (int32_t)(now_ms - s.due_ms) < 0) continue;
            uint16_t n = s.len; memcpy(out, s.frame, n); *act = s.act;
            done(&s);
            return n;
        }
        return 0;
    }
    uint8_t waiting() const { uint8_t n = 0; for (uint8_t i = 0; i < BLIND_SLOTS; i++) n += slots_[i].used; return n; }
    uint32_t stood_down() const { return stood_; }

    // Airtime for repeating other nodes' frames: a share of time, saved up to a limit.
    // True if `airtime_ms` may be spent now (and is then taken).
    bool spend(uint32_t now_ms, uint32_t airtime_ms) {
        if (!started_) { started_ = true; last_ms_ = now_ms; credit_ms_ = BLIND_BURST_MS; }
        uint32_t gained = (uint32_t)(((uint64_t)(now_ms - last_ms_) * BLIND_SHARE_PERMILLE) / 1000);
        if (gained) { last_ms_ = now_ms; credit_ms_ = credit_ms_ + gained > BLIND_BURST_MS ? BLIND_BURST_MS : credit_ms_ + gained; }
        if (credit_ms_ < airtime_ms) return false;
        credit_ms_ -= airtime_ms;
        return true;
    }

private:
    struct Slot {
        bool used = false; node_id_t src = {}; uint16_t pkt_id = 0; BlindAct act = BlindAct::NONE;
        uint8_t heard = 0; uint32_t due_ms = 0; uint16_t len = 0; uint8_t frame[BLIND_FRAME_MAX];
    };
    struct Key { bool used = false; node_id_t src = {}; uint16_t pkt_id = 0; };

    Slot* find(node_id_t src, uint16_t pkt_id) {
        for (uint8_t i = 0; i < BLIND_SLOTS; i++)
            if (slots_[i].used && slots_[i].src == src && slots_[i].pkt_id == pkt_id) return &slots_[i];
        return nullptr;
    }
    bool recent(node_id_t src, uint16_t pkt_id) const {
        for (uint8_t i = 0; i < BLIND_RECENT; i++)
            if (recent_[i].used && recent_[i].src == src && recent_[i].pkt_id == pkt_id) return true;
        return false;
    }
    void done(Slot* s) {
        recent_[recent_i_].used = true; recent_[recent_i_].src = s->src; recent_[recent_i_].pkt_id = s->pkt_id;
        recent_i_ = (uint8_t)((recent_i_ + 1) % BLIND_RECENT);
        s->used = false;
    }
    // Another blind copy of a waiting frame. A frame we would carry by a confirmed route
    // stays: nobody else has done that yet. A repeat is given up once enough others repeated it.
    void copy_heard(Slot* s) {
        if (s->act != BlindAct::REPEAT) return;
        if (++s->heard >= BLIND_HEARD_STOP) { stood_++; done(s); }
    }

    Slot     slots_[BLIND_SLOTS];
    Key      recent_[BLIND_RECENT];
    uint8_t  recent_i_ = 0;
    uint32_t stood_ = 0;
    bool     started_ = false;
    uint32_t last_ms_ = 0, credit_ms_ = 0;
};

}  // namespace mesh

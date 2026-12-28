// neighbor_table.h — direct neighbours and their per-direction link quality.
//
// The asymmetry model: for each neighbour we track TWO qualities,
// independently:
//   q_rx  — how well *I hear them*  (learned locally from frames I receive)
//   q_tx  — how well *they hear me*  (learned from their report back to me)
// A link is flagged `asym` when the two differ by more than a threshold. One-way
// links (good in one direction, dead in the other) are first-class citizens —
// they get *used*, not discarded.
//
// Fixed-capacity, no heap: routing state lives in RAM and rebuilds from announces
// on boot (nothing here is ever persisted to flash).
#pragma once

#include <stdint.h>
#include "mesh_types.h"

namespace mesh {

constexpr uint8_t MAX_NEIGHBORS = 32;

// |q_tx - q_rx| above this marks the link asymmetric.
constexpr float ASYM_THRESHOLD = 0.35f;

// Reserved link-alias values. Real aliases are 1..254.
constexpr link_addr_t ALIAS_NONE      = 0x00;
constexpr link_addr_t ALIAS_BROADCAST = 0xFF;

// A new neighbour's report goes ahead of the rotation in this many beacons: the second one
// covers for the first being lost on the air.
constexpr uint8_t TOLD_ENOUGH = 2;

// The rotation period assumed for a neighbour's reports until two of them were seen.
constexpr uint8_t REPORT_GAP_START = 4;

// `live` falls to this share with the third beacon in a row that did not come, and again
// with each further one; a beacon that does come takes it this far back towards 1. One or
// two lost beacons change nothing: on a busy channel one in ten is lost, and routes must
// not move for that. (Simulated on random 8-node meshes at 10 % loss: from the third miss,
// one route change per node and hour and the same route quality as without; from the
// second, ten to fifteen changes.)
constexpr float   LIVE_MISS      = 0.35f;
constexpr float   LIVE_GAIN      = 0.5f;
constexpr uint8_t LIVE_FREE      = 2;      // misses in a row that cost nothing
// Beacon periods for which a neighbour's reports of us are not believed after a frame to it
// failed: by then it has missed three of our beacons, if it no longer hears us, and says so.
constexpr uint8_t DISTRUST_PERIODS = 4;

struct Neighbor {
    node_id_t id        = {};
    float     q_rx      = -1.0f;  // <0 = unknown
    float     q_tx      = -1.0f;  // <0 = unknown (no report received yet)
    // Link-local aliases (1 byte each):
    //   my_alias    — the alias I assigned to this neighbour. I advertise it; the
    //                 neighbour stamps it as next_hop when sending to me.
    //   their_alias — the alias this neighbour assigned to me. I stamp it as
    //                 next_hop when sending to them. 0 until learned from their announce.
    link_addr_t my_alias    = ALIAS_NONE;
    link_addr_t their_alias = ALIAS_NONE;
    uint32_t  last_heard_ms = 0;
    uint16_t  caps      = 0;      // capability bits from this neighbour's last announce (Task 2)
    uint8_t   told      = 0;      // beacons of ours that reported it since we met or it restarted (stops at TOLD_ENOUGH)
    // A neighbour that stops hearing us stops reporting us, and nothing else would tell us.
    // Reports rotate, so a beacon without ours is normal; too many in a row is not.
    uint8_t   unreported = 0;     // its beacons in a row that did not report us
    uint8_t   gap_last  = REPORT_GAP_START;   // beacons from one report of us to the next, last two
    uint8_t   gap_prev  = REPORT_GAP_START;
    bool      reported  = false;  // it has reported us at least once
    uint16_t  up_s      = 0;      // uptime in its last beacon (16 bits, wraps after 18 h) ...
    bool      has_up    = false;  // ... if that beacon carried one
    // A frame to it went unanswered through all its retries: the link counts as nearly unusable
    // until `hold_ms` has passed and this many of its beacons have reported us after that.
    // More each time (`strikes`) until it answers. The wait is there because its reports of us
    // stay good for a while after it has stopped hearing us (see `live`).
    uint8_t   distrust  = 0;
    uint8_t   strikes   = 0;
    uint32_t  hold_ms   = 0;
    // Share of its recent beacons that arrived, 1 = all. `q_rx` says how well a beacon was
    // heard, this says whether they still come. Both go into what we report to it and into
    // what a frame to it costs (its ACK has to come back). Without it, a neighbour that
    // went out of earshot was reported and used at its last good value until it timed out.
    float     live      = 1.0f;
    uint32_t  due_ms    = 0;      // the wait for its next beacon started here
    uint8_t   missed    = 0;      // beacons in a row that did not come
    bool      used      = false;

    float report_q() const { return q_rx * live; }

    bool asymmetric() const {
        if (q_rx < 0.0f || q_tx < 0.0f) return false;
        float d = q_rx - q_tx;
        if (d < 0) d = -d;
        return d > ASYM_THRESHOLD;
    }
};

class NeighborTable {
public:
    // Record that we heard `id` with instantaneous quality `q` (EWMA-folded into
    // q_rx). Inserts the neighbour if new. Returns nullptr if the table is full.
    Neighbor* heard(node_id_t id, float q, uint32_t now_ms);

    // Record a neighbour's report of how well it hears us (sets q_tx). No-op if
    // we don't know the neighbour yet.
    void set_tx_report(node_id_t id, float q);

    // A beacon of `id` arrived; `named` = it carries a report about us. When it has left us
    // out for more than twice its usual rotation, it no longer hears us: q_tx goes back to
    // unknown, which makes the link expensive, and the next report brings it straight back.
    // True if this beacon made the link go silent.
    bool note_report(node_id_t id, bool named, uint32_t now_ms = 0);

    // Count the beacons of `id` that are overdue (one every `period_ms`, a quarter more at
    // most). True if that changed `live`.
    bool age(node_id_t id, uint32_t now_ms, uint32_t period_ms);
    // A frame addressed to us came from `id`: it is there, whatever its beacons do (a node
    // holds them back during a transfer).
    void frame_heard(node_id_t id, uint32_t now_ms) { Neighbor* n = find(id); if (n) { n->due_ms = now_ms; n->missed = 0; } }

    // A frame to `id` was given up / was acknowledged. True if that changed what the link costs.
    // Without the first, a link that is gone stays in use until the neighbour times out: six
    // minutes at the default settings, however many frames are lost on it.
    // `hold_ms`: how long its reports of us are not believed.
    bool failed(node_id_t id, uint32_t now_ms, uint32_t hold_ms);
    bool answered(node_id_t id);

    // Record the alias this neighbour assigned to us (their_alias), learned when
    // their announce reports us. No-op if we don't know the neighbour yet.
    void set_their_alias(node_id_t id, link_addr_t alias);

    // Record the capability bits from a neighbour's announce. No-op if unknown.
    void set_caps(node_id_t id, uint16_t caps);

    // Does neighbour `id` advertise capability `cap` (a mesh::Capability bit)?
    // False for an unknown neighbour or one that advertised no such bit — so a
    // feature that gates on this degrades safely on a mixed-version mesh.
    bool supports(node_id_t id, uint16_t cap) const;

    // --- link addressing resolvers ---
    // Alias to stamp as next_hop to reach `id` (their_alias), 0 if not negotiated.
    link_addr_t their_alias_for(node_id_t id) const;
    // Alias I assigned to `id` (my_alias / what I stamp as prev_hop), 0 if unknown.
    link_addr_t my_alias_for(node_id_t id) const;
    // Is `a` one of the aliases I assigned? (i.e. a frame with next_hop==a is for me)
    bool is_my_alias(link_addr_t a) const;
    // Which neighbour did I assign alias `a` to? 0 if none.
    node_id_t neighbor_by_my_alias(link_addr_t a) const;
    // STRICT directed-frame match: the neighbour for which next_hop is the alias
    // I assigned AND prev_hop is the alias it assigned to me — both fields must
    // agree on the same entry, or 0. is_my_alias() alone is ambiguous on a
    // broadcast medium once 3+ nodes each run their own alias space.
    node_id_t neighbor_by_link(link_addr_t next_hop, link_addr_t prev_hop) const;

    // Seed for id-derived alias allocation (call once, before any heard()):
    // spreads each node's alias range so different assigners rarely hand out
    // numerically identical aliases. See alloc_alias().
    void set_alias_seed(node_id_t my_id) { alias_base_ = (uint16_t)(nid_fold(my_id) % 254); }

    Neighbor* find(node_id_t id);
    const Neighbor* find(node_id_t id) const;

    // Cost of sending TO `id` (a frame travelling me -> id), = 1 / (q_tx * live): how
    // well *they* hear *me*, and whether their beacons still reach me. Returns a large
    // finite cost when q_tx is unknown/zero so the link is usable-but-expensive, never infinite.
    float tx_cost(node_id_t id) const;

    // Drop neighbours not heard within `timeout_ms`. Removed IDs are written to
    // `removed` (up to `cap`); returns how many were removed.
    uint8_t prune(uint32_t now_ms, uint32_t timeout_ms, node_id_t* removed, uint8_t cap);

    uint8_t count() const;
    // Neighbours no beacon of ours has reported yet: they have no alias to address us by.
    uint8_t untold() const { return told_below(1); }
    // Neighbours reported in fewer than `times` beacons.
    uint8_t told_below(uint8_t times) const;
    void set_told(node_id_t id) { Neighbor* n = find(id); if (n && n->told < TOLD_ENOUGH) n->told++; }

    // `id` sends a beacon stating it has been up for `up_s`. Does that fit its previous
    // beacon, or has it restarted in between? A restart empties its tables, so the alias it
    // gave us is void and it has to be told ours again; both are reset here.
    bool restarted(node_id_t id, uint16_t up_s, uint32_t now_ms);
    void set_uptime(node_id_t id, uint16_t up_s) {
        Neighbor* n = find(id); if (n) { n->up_s = up_s; n->has_up = true; }
    }
    const Neighbor* at(uint8_t i) const { return &slots_[i]; }  // iterate 0..MAX_NEIGHBORS, check .used

private:
    // First free alias in 1..254 walking cyclically from the id-derived base
    // (unique among current neighbours).
    link_addr_t alloc_alias() const;

    Neighbor slots_[MAX_NEIGHBORS];
    uint16_t  alias_base_ = 0;   // id-derived start of this node's alias range
};

} // namespace mesh

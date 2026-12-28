// routing_table.h — distance-vector routes with per-direction cost.
//
// Babel-inspired DV (Babel is proven on exactly this kind of lossy/asymmetric
// link). The key to independent forward/return paths is that the link
// cost used to reach a neighbour is DIRECTIONAL — it's the cost of frames
// travelling *toward* that neighbour (1/q_tx). Because each node computes its own
// routes using its own directional costs, the path A->C and the path C->A fall
// out independently; they are never required to match.
//
// Loop avoidance for this first cut: split horizon (a receiver ignores an
// advertised route whose next hop is the receiver itself — see Router) plus a
// hop-count ceiling that bounds count-to-infinity. Babel's full feasibility /
// sequence-number machinery is the documented follow-up.
#pragma once

#include <stdint.h>
#include "mesh_types.h"

namespace mesh {

constexpr uint8_t MAX_ROUTES = 64;
constexpr uint8_t MAX_HOPS   = 16;     // hop ceiling == "infinity" for this DV
constexpr float   COST_INF   = 1.0e6f; // unreachable
constexpr uint8_t MAX_GONE   = 8;      // destinations remembered as lost at one time

struct Route {
    node_id_t dst        = {};
    node_id_t next_hop   = {};
    float     cost       = COST_INF;
    uint8_t   hops       = 0;
    uint32_t  updated_ms = 0;
    bool      used       = false;
    // The best route to `dst` by another neighbour, taken when the first one fails.
    // alt_hop all zero = none.
    node_id_t alt_hop    = {};
    float     alt_cost   = COST_INF;
    uint32_t  alt_ms     = 0;
    uint8_t   alt_hops   = 0;
    bool      spare_ok   = false;   // the route in use would itself do as a spare

    bool has_alt() const { return !alt_hop.is_zero(); }
};

// A destination we just lost every route to. While it is remembered we say so in our beacons, so
// nodes that route to it through us drop it too, and we take no second-hand route to it: that
// would be our own old route on its way back. Without this, a node that is switched off goes
// round between the others, one hop longer each time, until the hop ceiling.
struct Gone {
    node_id_t dst     = {};
    float     cost    = COST_INF;   // the least it cost us: a neighbour that is nearer cannot be routing through us
    uint32_t  at_ms   = 0;
    bool      used    = false;
};

class RoutingTable {
public:
    // Pin the self-route (dst == me, cost 0). Never overwritten by offers.
    void set_self(node_id_t me, uint32_t now_ms);

    // Offer a candidate route to `dst` via `next_hop`. Taken if it's strictly
    // better, OR if it comes from the current next hop (so worsening/withdrawal of
    // the in-use path is honoured); otherwise the best of the rest is kept as the spare.
    // Rejected if it exceeds the hop/cost ceiling.
    // `spare_ok` = this offer may be kept as the spare. A spare is used without asking anyone,
    // so it must not be a path that leads back through us: see Router::on_beacon.
    // Returns true if the route in use changed or was refreshed.
    // `trusted` = may be taken although `dst` was just lost: see Gone and Router::on_beacon.
    bool offer(node_id_t dst, node_id_t next_hop, float cost, uint8_t hops, uint32_t now_ms,
               bool spare_ok = true, bool trusted = true);

    const Route* find(node_id_t dst) const;

    // Next hop to reach `dst`, or 0 if no route.
    node_id_t next_hop(node_id_t dst) const;

    // Drop routes older than `timeout_ms` (self-route exempt), spares after a third of it.
    // A lost destination is remembered for `hold_ms`.
    void prune(uint32_t now_ms, uint32_t timeout_ms, uint32_t hold_ms = 0);

    // What `dst` cost us before we lost it; COST_INF when it is not remembered as lost.
    float lost_cost(node_id_t dst) const;
    // `dst` was heard itself: it is not lost.
    void alive(node_id_t dst);
    const Gone* gone_at(uint8_t i) const { return &gone_[i]; }   // iterate 0..MAX_GONE, check .used

    // `via` no longer offers a way to `dst` (it goes through us now).
    void withdraw(node_id_t dst, node_id_t via);

    // The link to `via` became dearer or cheaper by `delta`: every route over it does too,
    // and a spare that is now better takes over at once.
    void shift_via(node_id_t via, float delta);

    // Drop every route whose next hop is `via` (used when a neighbour dies, for
    // immediate reroute instead of waiting for the timeout). The spare takes over, except
    // for the route to `via` itself.
    void drop_via(node_id_t via);

    uint8_t count() const;
    const Route* at(uint8_t i) const { return &slots_[i]; }  // iterate 0..MAX_ROUTES, check .used

private:
    Route*   find_mut(node_id_t dst);
    Route*   alloc(node_id_t dst);
    static void drop_alt(Route& r);
    void promote(Route& r);             // the spare replaces the route; without one it is gone
    bool settle(Route& r);              // swap the two if the spare is better
    void lose(Route& r);                // no way left to r.dst: forget it and remember that

    node_id_t self_ = {};
    Route     slots_[MAX_ROUTES];
    Gone      gone_[MAX_GONE];
    uint32_t  now_ms_ = 0;              // the latest time any caller gave
};

} // namespace mesh

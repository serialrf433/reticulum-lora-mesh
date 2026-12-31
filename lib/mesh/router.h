// router.h — the routing brain: neighbours + per-direction DV, driven by beacons.
//
// This is the genuinely novel part: asymmetric routing is ours to build, not
// inherited. It is deliberately transport- and
// platform-agnostic: it consumes an Announce (whatever carried it — a LoRa beacon
// on-device, a synthetic topology in a host test) and answers "what's the next hop
// to D". It performs no I/O and knows nothing about RadioLib, BLE, or MeshCore;
// the firmware feeds it and the MeshCore-fork seam will call next_hop() to forward.
#pragma once

#include <stdint.h>
#include "mesh_types.h"
#include "neighbor_table.h"
#include "routing_table.h"

namespace mesh {

// Default liveness windows. A neighbour/route unseen for this long is dropped.
constexpr uint32_t NEIGHBOR_TIMEOUT_MS = 90000;   // ~9 missed 10 s beacons
constexpr uint32_t ROUTE_TIMEOUT_MS    = 90000;
// Beacon periods a lost destination is announced as unreachable.
constexpr uint8_t  GONE_PERIODS        = 4;
// Beacon periods the best count and cost of a lost destination are remembered (see Gone).
constexpr uint8_t  FD_PERIODS          = 60;

// Max links a node can have administratively blocked at once.
constexpr uint8_t MAX_BLOCKED = 8;

// What a node tells its neighbours each beacon: how well it hears each of them
// (so they can learn their reverse/TX quality) plus its current routing table
// (so distance-vector can propagate). Fixed-size; serialised into the beacon
// payload on-air (serialisation is the next integration step).
struct Announce {
    // `alias` is the alias the sender assigned to this neighbour (my_alias). The
    // neighbour reads its own entry to learn the alias to address the sender by.
    struct Report { node_id_t id; float q; link_addr_t alias; };
    // `seq` is the destination's own count as this route carries it.
    struct RouteAdv { node_id_t dst; float cost; uint8_t hops; uint16_t seq = 0; };
    // The origin's own count, one up with every beacon it sends. Every route to a node carries
    // that node's count from the moment the news left it, so two offers can be told apart:
    // the higher count is the newer news. Compared as a circle (see RoutingTable).
    uint16_t  seq = 0;
    bool      has_seq = false;   // false: no announce came with the beacon (it did not parse)

    node_id_t origin = {};
    Report    reports[MAX_NEIGHBORS];
    uint8_t   n_reports = 0;
    RouteAdv  routes[MAX_ROUTES];
    uint8_t   n_routes = 0;
    // Capability bits the origin advertises (mesh::Capability). 0 for a legacy
    // announce that carried no capability field; the codec fills this in.
    uint16_t  caps = 0;
    // Whether the capability field is present on the wire. Defaults true (every
    // announce this firmware builds carries it); the decoder clears it for a
    // legacy announce so announce_body_len() locates the signature tail exactly.
    bool      has_caps = true;
};

class Router {
public:
    explicit Router(node_id_t my_id);

    node_id_t id() const { return my_id_; }

    // Process a received beacon: update the sender's link quality (both
    // directions), then relax routes from its advertised table.
    // `uptime_s` is the uptime stated in the beacon (-1 = none). True if the sender is new
    // to us or has restarted since its last beacon: it is waiting for our report.
    bool on_beacon(node_id_t from, float instant_q_rx, const Announce& a, uint32_t now_ms,
                   int32_t uptime_s = -1);

    // Produce this node's outgoing announce.
    // A beacon has room for only a few reports and routes, so both lists rotate. `rotate`
    // advances each beacon; at most `max_reports` neighbour reports are written, and the
    // routes start `rotate * routes_fit` places into the table (`routes_fit` = how many
    // the caller's frame has room for; 0 = no rotation). The defaults give everything in
    // table order, for callers with no size limit.
    // Neighbours not yet told (see announced()) come first whatever the rotation:
    // until it has its report, a neighbour has no alias to address us by and drops what we
    // address to it.
    void build_announce(Announce& out, uint16_t rotate = 0, uint8_t max_reports = MAX_NEIGHBORS,
                        uint8_t routes_fit = 0) const;

    // How many reports to put in a beacon with `room` bytes for reports and routes. Normally
    // three routes keep their space; while neighbours wait for their first report (after our
    // own restart, all of them do) reports may take all of it.
    uint8_t reports_for(uint16_t room) const;

    // The first `n` reports of `a` went out in a beacon: those neighbours have been told once more.
    uint16_t seq() const { return seq_; }

    void announced(const Announce& a, uint8_t n) {
        seq_++;                       // every beacon is newer news about us than the last
        tell_first_ = node_id_t{};
        for (uint8_t i = 0; i < n && i < a.n_reports; i++) neighbors_.set_told(a.reports[i].id);
    }

    // Relaying off: the announce names every route as unreachable, so neighbours take their
    // routes through this node away at once and learn none (they keep the direct one, which
    // they take from the beacon itself). The node still learns routes for its own traffic.
    // Whoever holds the router must also refuse to pass frames on.
    void set_relay(bool on) { relay_ = on; }
    bool relay() const { return relay_; }

    // Age out dead neighbours and the routes that depended on them.
    void tick(uint32_t now_ms,
              uint32_t neighbor_timeout_ms = NEIGHBOR_TIMEOUT_MS,
              uint32_t route_timeout_ms    = ROUTE_TIMEOUT_MS);

    // Forwarding decision: next hop toward `dst`, or 0 if unknown.
    node_id_t next_hop(node_id_t dst) const { return routes_.next_hop(dst); }

    // A frame to neighbour `id` went unanswered through all its retries, or was acknowledged.
    // The first moves every route over that link to its spare at once. True if anything changed.
    bool link_failed(node_id_t id, uint32_t now_ms);
    // A frame addressed to us came from neighbour `id` (any kind, ACKs included).
    void frame_heard(node_id_t id, uint32_t now_ms) { neighbors_.frame_heard(id, now_ms); }
    bool link_answered(node_id_t id);
    // Is neighbour `id` leaving our frames unanswered at the moment?
    bool link_distrusted(node_id_t id) const { const Neighbor* n = neighbors_.find(id); return n && n->distrust > 0; }

    // --- administrative link blocking (Tier-1 "block a bad link") ---
    // Block the link to neighbour `id`: its beacons are ignored and existing routes
    // through it are torn down, so the node routes *around* it. This is the node-local
    // half of the controller's "block a bad/asymmetric link" command; the same API is
    // driven now by local config and later by an authenticated control packet. Also
    // used on the bench to force a multi-hop path between in-range nodes.
    bool block(node_id_t id);
    void unblock(node_id_t id);
    bool is_blocked(node_id_t id) const;
    uint8_t blocked_count() const { return n_blocked_; }
    // Enumerate the blocked ids (i in 0..blocked_count()). Lets the console/map report
    // the authoritative block list — a blocked neighbour is dropped from the neighbour
    // table, so "blocked" can't be inferred from the `nbr` lines.
    node_id_t blocked_at(uint8_t i) const { return i < n_blocked_ ? blocked_[i] : node_id_t{}; }

    // Link addressing: resolve aliases for directed sends.
    link_addr_t link_addr_for(node_id_t dst) const { return neighbors_.their_alias_for(dst); }
    link_addr_t my_alias_for(node_id_t dst)  const { return neighbors_.my_alias_for(dst); }
    bool        is_my_alias(link_addr_t a)   const { return neighbors_.is_my_alias(a); }
    // Strict directed-frame ownership: the neighbour matching BOTH header fields
    // (next_hop = my alias for the link, prev_hop = its alias for me), else 0.
    node_id_t   link_sender(link_addr_t next_hop, link_addr_t prev_hop) const {
        return neighbors_.neighbor_by_link(next_hop, prev_hop);
    }

    const NeighborTable& neighbors() const { return neighbors_; }

    // Capability negotiation (Task 2): does neighbour `dst` advertise `cap`
    // (a mesh::Capability bit)? A feature can gate on this so it only engages
    // with peers that understand it, keeping a mixed-version mesh working.
    bool neighbor_supports(node_id_t dst, uint16_t cap) const {
        return neighbors_.supports(dst, cap);
    }
    const RoutingTable&  routes()    const { return routes_; }

private:
    node_id_t     my_id_;
    NeighborTable neighbors_;
    RoutingTable  routes_;
    node_id_t     blocked_[MAX_BLOCKED] = {};
    uint8_t       n_blocked_ = 0;
    bool          relay_ = true;
    uint32_t      period_ms_ = NEIGHBOR_TIMEOUT_MS / 9;   // the beacon period, from tick()
    uint16_t      seq_ = 1;           // our own count: see Announce::seq
    node_id_t     tell_first_ = {};   // a neighbour that restarted: its route leads our next beacon
};

} // namespace mesh

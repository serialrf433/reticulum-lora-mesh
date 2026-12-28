#include "routing_table.h"

namespace mesh {

Route* RoutingTable::find_mut(node_id_t dst) {
    for (uint8_t i = 0; i < MAX_ROUTES; i++) {
        if (slots_[i].used && slots_[i].dst == dst) return &slots_[i];
    }
    return nullptr;
}

const Route* RoutingTable::find(node_id_t dst) const {
    for (uint8_t i = 0; i < MAX_ROUTES; i++) {
        if (slots_[i].used && slots_[i].dst == dst) return &slots_[i];
    }
    return nullptr;
}

Route* RoutingTable::alloc(node_id_t dst) {
    for (uint8_t i = 0; i < MAX_ROUTES; i++) {
        if (!slots_[i].used) {
            slots_[i] = Route{};
            slots_[i].used = true;
            slots_[i].dst  = dst;
            return &slots_[i];
        }
    }
    return nullptr;  // table full
}

void RoutingTable::set_self(node_id_t me, uint32_t now_ms) {
    self_ = me;
    now_ms_ = now_ms;
    Route* r = find_mut(me);
    if (!r) r = alloc(me);
    if (!r) return;
    r->dst        = me;
    r->next_hop   = me;
    r->cost       = 0.0f;
    r->hops       = 0;
    r->updated_ms = now_ms;
}

static const float EPS = 1e-4f;

void RoutingTable::drop_alt(Route& r) { r.alt_hop = node_id_t{}; r.alt_cost = COST_INF; }

void RoutingTable::lose(Route& r) {
    r.used = false;
    Gone* g = nullptr;
    for (uint8_t i = 0; i < MAX_GONE; i++) if (gone_[i].used && gone_[i].dst == r.dst) g = &gone_[i];
    if (!g) {
        g = &gone_[0];                                   // a free place, else the oldest
        for (uint8_t i = 0; i < MAX_GONE; i++) {
            if (!gone_[i].used) { g = &gone_[i]; break; }
            if ((int32_t)(gone_[i].at_ms - g->at_ms) < 0) g = &gone_[i];
        }
        *g = Gone{};
        g->used = true;
        g->dst  = r.dst;
    }
    if (r.cost < g->cost) g->cost = r.cost;
    g->at_ms = now_ms_;
}

float RoutingTable::lost_cost(node_id_t dst) const {
    for (uint8_t i = 0; i < MAX_GONE; i++) if (gone_[i].used && gone_[i].dst == dst) return gone_[i].cost;
    return COST_INF;
}

void RoutingTable::alive(node_id_t dst) {
    for (uint8_t i = 0; i < MAX_GONE; i++) if (gone_[i].used && gone_[i].dst == dst) gone_[i].used = false;
}

void RoutingTable::promote(Route& r) {
    if (!r.has_alt()) { lose(r); return; }
    r.next_hop = r.alt_hop; r.cost = r.alt_cost; r.hops = r.alt_hops; r.updated_ms = r.alt_ms;
    drop_alt(r);
}

bool RoutingTable::settle(Route& r) {
    if (!r.has_alt() || r.alt_cost >= r.cost - EPS) return false;
    const Route old = r;
    promote(r);
    r.spare_ok = true;
    if (!old.spare_ok) return true;
    r.alt_hop = old.next_hop; r.alt_cost = old.cost; r.alt_hops = old.hops; r.alt_ms = old.updated_ms;
    return true;
}

bool RoutingTable::offer(node_id_t dst, node_id_t next_hop, float cost,
                         uint8_t hops, uint32_t now_ms, bool spare_ok, bool trusted) {
    if (dst == self_) return false;            // never override the self-route
    now_ms_ = now_ms;
    Route* r = find_mut(dst);
    if (hops > MAX_HOPS || cost >= COST_INF) {
        // Unreachable advertisement: a withdrawal, if we had the route from there.
        const bool in_use = r && r->next_hop == next_hop;
        withdraw(dst, next_hop);
        return in_use;
    }

    // Just lost, and this is hearsay: only the neighbour our route already goes by may speak.
    if (!trusted && !(r && r->next_hop == next_hop)) {
        if (r && r->alt_hop == next_hop) drop_alt(*r);
        return false;
    }

    if (!r) {
        r = alloc(dst);
        if (!r) return false;                  // table full
        r->next_hop = next_hop;
        r->cost     = cost;
        r->hops     = hops;
        r->updated_ms = now_ms;
        r->spare_ok = spare_ok;
        return true;
    }

    if (r->next_hop == next_hop) {
        // Refresh from the in-use next hop, even if cost got worse.
        r->cost = cost;
        r->hops = hops;
        r->updated_ms = now_ms;
        r->spare_ok = spare_ok;
        // If this made it dearer than the spare, the next offer from there decides: the spare's
        // cost may be out of date, and jumping to it makes routes to a dead node circulate.
        return true;
    }
    if (!spare_ok && cost >= r->cost - EPS) {
        if (r->alt_hop == next_hop) drop_alt(*r);
        return false;
    }
    if (r->alt_hop == next_hop || !r->has_alt() || cost < r->alt_cost - EPS || cost < r->cost - EPS) {
        r->alt_hop  = next_hop;
        r->alt_cost = cost;
        r->alt_hops = hops;
        r->alt_ms   = now_ms;
        return settle(*r);
    }
    return false;
}

void RoutingTable::withdraw(node_id_t dst, node_id_t via) {
    Route* r = find_mut(dst);
    if (!r || dst == self_) return;
    if (r->alt_hop == via) drop_alt(*r);
    if (r->next_hop == via) promote(*r);
}

void RoutingTable::shift_via(node_id_t via, float delta) {
    for (uint8_t i = 0; i < MAX_ROUTES; i++) {
        Route& r = slots_[i];
        if (!r.used || r.dst == self_) continue;
        if (r.next_hop == via)     { r.cost += delta;     if (r.cost < 0.0f) r.cost = 0.0f; }
        else if (r.alt_hop == via) { r.alt_cost += delta; if (r.alt_cost < 0.0f) r.alt_cost = 0.0f; }
        else continue;
        settle(r);
    }
}

node_id_t RoutingTable::next_hop(node_id_t dst) const {
    const Route* r = find(dst);
    return r ? r->next_hop : node_id_t{};
}

void RoutingTable::prune(uint32_t now_ms, uint32_t timeout_ms, uint32_t hold_ms) {
    now_ms_ = now_ms;
    for (uint8_t i = 0; i < MAX_GONE; i++) {
        if (gone_[i].used && now_ms - gone_[i].at_ms > hold_ms) gone_[i].used = false;
    }
    for (uint8_t i = 0; i < MAX_ROUTES; i++) {
        if (!slots_[i].used) continue;
        if (slots_[i].dst == self_) continue;
        if (slots_[i].has_alt() && now_ms - slots_[i].alt_ms > timeout_ms / 3) drop_alt(slots_[i]);
        if (now_ms - slots_[i].updated_ms > timeout_ms) lose(slots_[i]);
    }
}

void RoutingTable::drop_via(node_id_t via) {
    for (uint8_t i = 0; i < MAX_ROUTES; i++) {
        if (!slots_[i].used || slots_[i].dst == self_) continue;
        if (slots_[i].alt_hop == via) drop_alt(slots_[i]);
        if (slots_[i].next_hop != via) continue;
        // The neighbour itself: whoever else claims to reach it has probably lost it as well.
        if (slots_[i].dst == via) lose(slots_[i]);
        else promote(slots_[i]);
    }
}

uint8_t RoutingTable::count() const {
    uint8_t c = 0;
    for (uint8_t i = 0; i < MAX_ROUTES; i++) if (slots_[i].used) c++;
    return c;
}

} // namespace mesh

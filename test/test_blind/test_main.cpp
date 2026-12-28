// Hops that work one way only (lib/mesh/blind.h): the rules, the waiting queue, and whole
// meshes in which some nodes hear others that do not hear them.
//
//   pio test -e native -f test_blind
#include <unity.h>
#include <vector>
#include <set>
#include <functional>
#include <random>
#include "router.h"
#include "blind.h"

using namespace mesh;

void setUp() {}
void tearDown() {}

static node_id_t N(uint32_t v) { return nid_from_u32(v); }

// --- a mesh on the air ----------------------------------------------------------------
// q(from, to) is how well `to` hears `from`; 0 = not at all. Beacons every 45 s. A packet
// travels as in the firmware: a confirmed hop needs the frame to arrive and its ACK to come
// back; a blind frame reaches every node that hears the sender.
struct Air {
    std::vector<Router*> nodes;
    std::function<float(node_id_t, node_id_t)> q;
    std::set<Router*> old;                 // nodes on firmware without blind frames
    bool blind_on = true;                  // false: the whole mesh as before this change
    uint32_t now = 1000;
    static constexpr uint32_t P = 45000;
    long tx = 0, blind_tx = 0, lost = 0;   // transmissions, blind ones among them, hops given up

    Router* get(node_id_t id) { for (Router* n : nodes) if (n->id() == id) return n; return nullptr; }
    bool hears(Router* from, Router* to) { return from != to && q(from->id(), to->id()) > 0.0f; }
    void tick() { for (Router* n : nodes) n->tick(now, P * 9, P * 27); }
    void beacons() {
        std::vector<Announce> ann(nodes.size());
        for (size_t i = 0; i < nodes.size(); i++) { nodes[i]->build_announce(ann[i]); nodes[i]->announced(ann[i], ann[i].n_reports); }
        for (size_t i = 0; i < nodes.size(); i++)
            for (Router* r : nodes) {
                float k = r == nodes[i] ? 0.0f : q(nodes[i]->id(), r->id());
                if (k > 0.0f) r->on_beacon(nodes[i]->id(), k, ann[i], now);
            }
    }
    void run(int periods) { for (int i = 0; i < periods; i++) { beacons(); for (int k = 0; k < 3; k++) { now += P / 3; tick(); } } }

    struct Pkt { std::set<Router*> seen; bool arrived = false; };

    bool can_blind(Router* x) { return blind_on && !old.count(x); }

    // `x` holds the packet and sends it toward `dst`.
    void send(Router* x, node_id_t dst, int ttl, Pkt& p, bool second = false) {
        if (ttl <= 0) return;
        node_id_t nh = x->next_hop(dst);
        if (blind_needed(*x, nh)) {
            if (can_blind(x)) blind(x, dst, BLIND_BUDGET, ttl, p);
            else if (!nh.is_zero() && x->link_addr_for(nh) != ALIAS_NONE) directed(x, nh, dst, ttl, p, true);   // old: tries anyway
            else { tx++; if (get(dst) && hears(x, get(dst))) take(get(dst), dst, ttl - 1, p); }   // old: one hop, to everyone
            return;
        }
        directed(x, nh, dst, ttl, p, second);
    }
    void directed(Router* x, node_id_t nh, node_id_t dst, int ttl, Pkt& p, bool second) {
        Router* n = get(nh);
        tx++;
        const bool there = hears(x, n), back = hears(n, x);
        if (there) take(n, dst, ttl - 1, p);
        if (there && back) { x->link_answered(nh); x->frame_heard(nh, now); return; }
        lost++;
        x->link_failed(nh, now);
        if (!second) send(x, dst, ttl, p, true);             // once more, by whatever is left
    }
    void take(Router* r, node_id_t dst, int ttl, Pkt& p) {
        if (p.seen.count(r)) return;
        p.seen.insert(r);
        if (r->id() == dst) { p.arrived = true; return; }
        send(r, dst, ttl, p);
    }
    void blind(Router* x, node_id_t dst, uint8_t budget, int ttl, Pkt& p) {
        tx++; blind_tx++;
        std::vector<Router*> carry, repeat;
        for (Router* r : nodes) {
            if (!hears(x, r) || p.seen.count(r)) continue;
            if (r->id() == dst) { p.seen.insert(r); p.arrived = true; continue; }
            if (!can_blind(r)) continue;
            BlindPlan plan = blind_plan(*r, dst, blind_tag(x->id()), budget, (uint8_t)ttl);
            if (plan.act == BlindAct::CARRY) carry.push_back(r);
            else if (plan.act == BlindAct::REPEAT) repeat.push_back(r);
        }
        // Nodes with a route answer first. One that hears another carry it stands down.
        std::vector<Router*> carried;
        for (Router* c : carry) {
            if (p.seen.count(c)) continue;
            bool heard = false; for (Router* k : carried) if (hears(k, c)) heard = true;
            if (heard) continue;
            p.seen.insert(c); carried.push_back(c);
            send(c, dst, ttl - 1, p);
        }
        // Then the repeats: given up after hearing a carrier, or BLIND_HEARD_STOP other repeats.
        std::vector<Router*> repeated;
        for (Router* r : repeat) {
            if (p.seen.count(r)) continue;
            int copies = 0; bool heard = false;
            for (Router* k : carried) if (hears(k, r)) heard = true;
            for (Router* k : repeated) if (hears(k, r)) copies++;
            if (heard || copies >= BLIND_HEARD_STOP) continue;
            p.seen.insert(r); repeated.push_back(r);
            blind(r, dst, (uint8_t)(budget - 1), ttl - 1, p);
        }
    }

    bool packet(node_id_t from, node_id_t to) {
        Pkt p; p.seen.insert(get(from));
        send(get(from), to, 8, p);
        return p.arrived;
    }
    bool message(node_id_t from, node_id_t to) { return packet(from, to) && packet(to, from); }   // and its receipt
};

// --- the rules ------------------------------------------------------------------------

static void test_tag_tells_nodes_apart() {
    std::set<uint8_t> tags;
    for (uint32_t i = 1; i <= 40; i++) tags.insert(blind_tag(N(i)));
    TEST_ASSERT_TRUE(tags.size() >= 36);                     // one byte: a few may collide
    TEST_ASSERT_EQUAL(blind_tag(N(7)), blind_tag(N(7)));
}

// A, B and C hear each other; D is heard by nobody but hears B.
struct Four {
    Router A{N(0xA)}, B{N(0xB)}, C{N(0xC)}, D{N(0xD)};
    Air air;
    Four() {
        air.nodes = {&A, &B, &C, &D};
        air.q = [](node_id_t f, node_id_t t) -> float {
            if (f == N(0xD)) return 0.0f;
            if (t == N(0xD)) return f == N(0xB) ? 0.9f : 0.0f;
            return 0.9f;
        };
        air.run(10);
    }
};

static void test_blind_needed() {
    Four m;
    TEST_ASSERT_FALSE(blind_needed(m.A, N(0xB)));            // a neighbour that names us
    TEST_ASSERT_TRUE(blind_needed(m.A, node_id_t{}));        // no next hop at all
    TEST_ASSERT_TRUE(blind_needed(m.D, N(0xB)));             // D hears B, B has never named D
    m.A.link_failed(N(0xB), m.air.now);
    TEST_ASSERT_TRUE(blind_needed(m.A, N(0xB)));             // it leaves frames unanswered
    m.A.link_answered(N(0xB));
    TEST_ASSERT_FALSE(blind_needed(m.A, N(0xB)));
}

static void test_plan() {
    Four m;
    const uint8_t stranger = blind_tag(N(0x99));
    // A has a confirmed route to C: carry it there.
    BlindPlan p = blind_plan(m.A, N(0xC), stranger, 2, 8);
    TEST_ASSERT_TRUE(p.act == BlindAct::CARRY); TEST_ASSERT_TRUE(p.next_hop == N(0xC));
    // ... but not back to the node it came from.
    p = blind_plan(m.A, N(0xC), blind_tag(N(0xC)), 2, 8);
    TEST_ASSERT_TRUE(p.act == BlindAct::REPEAT);
    // No route to an unknown node: repeat while the budget lasts.
    TEST_ASSERT_TRUE(blind_plan(m.A, N(0x77), stranger, 2, 8).act == BlindAct::REPEAT);
    TEST_ASSERT_TRUE(blind_plan(m.A, N(0x77), stranger, 1, 8).act == BlindAct::NONE);
    TEST_ASSERT_TRUE(blind_plan(m.A, N(0x77), stranger, 0, 8).act == BlindAct::NONE);
    // Out of hops: nothing, whatever the route.
    TEST_ASSERT_TRUE(blind_plan(m.A, N(0xC), stranger, 2, 1).act == BlindAct::NONE);
    // A next hop that stopped answering is no route to carry by.
    m.A.link_failed(N(0xC), m.air.now);
    TEST_ASSERT_FALSE(blind_plan(m.A, N(0xC), stranger, 2, 8).act == BlindAct::CARRY && blind_plan(m.A, N(0xC), stranger, 2, 8).next_hop == N(0xC));
}

// --- the waiting queue ----------------------------------------------------------------

static void test_queue_holds_until_due() {
    BlindQueue q; uint8_t f[40] = {1, 2, 3}, out[BLIND_FRAME_MAX]; BlindAct a;
    TEST_ASSERT_EQUAL(BlindQueue::QUEUED, q.offer(N(1), 10, BlindAct::CARRY, f, 40, 500));
    TEST_ASSERT_EQUAL(1, q.waiting());
    TEST_ASSERT_EQUAL(0, q.due(499, out, &a));
    TEST_ASSERT_EQUAL(40, q.due(500, out, &a));
    TEST_ASSERT_TRUE(a == BlindAct::CARRY);
    TEST_ASSERT_EQUAL_MEMORY(f, out, 40);
    TEST_ASSERT_EQUAL(0, q.waiting());
    TEST_ASSERT_EQUAL(0, q.due(9999, out, &a));
    // done once: a late copy of the same packet is not taken again
    TEST_ASSERT_EQUAL(BlindQueue::KNOWN, q.offer(N(1), 10, BlindAct::CARRY, f, 40, 600));
    TEST_ASSERT_EQUAL(BlindQueue::QUEUED, q.offer(N(1), 11, BlindAct::CARRY, f, 40, 600));   // another packet is
    TEST_ASSERT_EQUAL(BlindQueue::QUEUED, q.offer(N(2), 10, BlindAct::CARRY, f, 40, 600));   // and another sender's
}

static void test_queue_time_wraps() {
    BlindQueue q; uint8_t f[8] = {}, out[BLIND_FRAME_MAX]; BlindAct a;
    q.offer(N(1), 1, BlindAct::REPEAT, f, 8, 100);           // due just after the clock wraps
    TEST_ASSERT_EQUAL(0, q.due(0xFFFFFF00u, out, &a));
    TEST_ASSERT_EQUAL(8, q.due(100, out, &a));
}

static void test_repeat_stands_down_carry_does_not() {
    BlindQueue q; uint8_t f[8] = {}, out[BLIND_FRAME_MAX]; BlindAct a;
    q.offer(N(1), 1, BlindAct::REPEAT, f, 8, 500);
    TEST_ASSERT_EQUAL(BlindQueue::KNOWN, q.offer(N(1), 1, BlindAct::REPEAT, f, 8, 900));   // one other copy: still waiting
    TEST_ASSERT_EQUAL(1, q.waiting());
    q.offer(N(1), 1, BlindAct::REPEAT, f, 8, 900);                                          // a second: given up
    TEST_ASSERT_EQUAL(0, q.waiting());
    TEST_ASSERT_EQUAL(1, q.stood_down());
    TEST_ASSERT_EQUAL(0, q.due(9999, out, &a));

    q.offer(N(1), 2, BlindAct::CARRY, f, 8, 500);            // a frame we can carry stays through any number of copies
    for (int i = 0; i < 5; i++) q.offer(N(1), 2, BlindAct::REPEAT, f, 8, 900);
    TEST_ASSERT_EQUAL(1, q.waiting());
    TEST_ASSERT_TRUE(q.carried(N(1), 2));                    // until someone is heard carrying it
    TEST_ASSERT_EQUAL(0, q.waiting());
    TEST_ASSERT_FALSE(q.carried(N(1), 2));
    TEST_ASSERT_EQUAL(BlindQueue::KNOWN, q.offer(N(1), 2, BlindAct::CARRY, f, 8, 900));
}

static void test_queue_full_and_too_long() {
    BlindQueue q; uint8_t f[300] = {};
    for (uint16_t i = 0; i < BLIND_SLOTS; i++) TEST_ASSERT_EQUAL(BlindQueue::QUEUED, q.offer(N(1), i, BlindAct::REPEAT, f, 50, 100));
    TEST_ASSERT_EQUAL(BlindQueue::FULL, q.offer(N(1), 99, BlindAct::REPEAT, f, 50, 100));
    BlindQueue q2;
    TEST_ASSERT_EQUAL(BlindQueue::FULL, q2.offer(N(1), 1, BlindAct::REPEAT, f, BLIND_FRAME_MAX + 1, 100));
    TEST_ASSERT_EQUAL(BlindQueue::QUEUED, q2.offer(N(1), 1, BlindAct::REPEAT, f, BLIND_FRAME_MAX, 100));
}

static void test_airtime_share() {
    BlindQueue q; uint32_t t = 1000, spent = 0;
    for (; t < 1000 + 3600u * 1000u; t += 500)               // an hour of wanting to repeat a 400 ms frame twice a second
        if (q.spend(t, 400)) spent += 400;
    const uint32_t share = 3600u * BLIND_SHARE_PERMILLE;     // ms an hour at the share
    TEST_ASSERT_TRUE(spent <= share + BLIND_BURST_MS);
    TEST_ASSERT_TRUE(spent >= share - 800);
    BlindQueue idle;                                         // a quiet node may send a short burst at once
    TEST_ASSERT_TRUE(idle.spend(5000, 400));
    TEST_ASSERT_FALSE(idle.spend(5000, BLIND_BURST_MS));
}

// --- whole meshes ---------------------------------------------------------------------

// The drive of 27 Dec. M is in the car. P (on the pole) hears M, M does not hear P.
// M hears Q, Q does not hear M. T is at home; P, Q and T hear each other.
struct Drive {
    const node_id_t NM = N(1), NP = N(2), NQ = N(3), NT = N(4);
    Router M{NM}, P{NP}, Q{NQ}, T{NT};
    Air air;
    bool m_hears_q = true;
    Drive() {
        air.nodes = {&M, &P, &Q, &T};
        air.q = [this](node_id_t f, node_id_t t) -> float {
            if (f == NM) return t == NP ? 0.8f : 0.0f;       // only P hears M
            if (t == NM) return (f == NQ && m_hears_q) ? 0.8f : 0.0f;   // M hears only Q
            return 0.9f;
        };
    }
};

static void test_drive_both_ways() {
    Drive d; d.air.run(12);
    long before = d.air.blind_tx;
    TEST_ASSERT_TRUE_MESSAGE(d.air.packet(d.NM, d.NT), "car to home");
    TEST_ASSERT_EQUAL_MESSAGE(1, d.air.blind_tx - before, "one blind frame, then P's confirmed route");
    before = d.air.blind_tx;
    TEST_ASSERT_TRUE_MESSAGE(d.air.packet(d.NT, d.NM), "home to car");
    TEST_ASSERT_TRUE_MESSAGE(d.air.blind_tx - before <= 2, "P sends blind, Q repeats it once");
    for (int i = 0; i < 20; i++) {                           // and it keeps working, both ways, for 15 minutes
        d.air.run(1);
        TEST_ASSERT_TRUE(d.air.message(i % 2 ? d.NM : d.NT, i % 2 ? d.NT : d.NM));
    }
}

static void test_drive_fails_without_blind_frames() {       // the same mesh as it behaves before this change
    Drive d; d.air.blind_on = false; d.air.run(12);
    TEST_ASSERT_FALSE(d.air.message(d.NM, d.NT));
    TEST_ASSERT_FALSE(d.air.message(d.NT, d.NM));
}

static void test_node_that_hears_nobody() {
    Drive d; d.m_hears_q = false; d.air.run(12);
    TEST_ASSERT_TRUE(d.air.packet(d.NM, d.NT));              // its message arrives
    long before = d.air.tx;
    for (int i = 0; i < 10; i++) TEST_ASSERT_FALSE(d.air.packet(d.NT, d.NM));   // nothing can reach it
    TEST_ASSERT_TRUE_MESSAGE(d.air.tx - before <= 10 * 5, "a few transmissions a try, no storm");
}

static void test_old_nodes_pass_nothing_on() {
    { Drive d; d.air.old = {&d.Q}; d.air.run(12);            // Q is old: the way out works, the way back needs Q
      TEST_ASSERT_TRUE(d.air.packet(d.NM, d.NT));
      TEST_ASSERT_FALSE(d.air.packet(d.NT, d.NM)); }
    { Drive d; d.air.old = {&d.P}; d.air.run(12);            // P is old: nobody carries M's frame
      TEST_ASSERT_FALSE(d.air.packet(d.NM, d.NT)); }
    { Drive d; d.air.old = {&d.T}; d.air.run(12);            // an old node at the far end is no hindrance
      TEST_ASSERT_TRUE(d.air.message(d.NM, d.NT)); }
}

// A link that was good and then turns one-way: B stops hearing A, and so stops naming A in
// its beacons. Once A has noticed, its frames for B go blind at once, not by way of five
// unanswered tries with the alias B used to know A by. (Seen on the bench, 2026-12-28.)
static void test_link_that_turns_one_way_goes_blind() {
    Router A{N(0xA)}, B{N(0xB)};
    bool b_hears_a = true;
    Air air; air.nodes = {&A, &B};
    air.q = [&](node_id_t f, node_id_t) -> float { return (f == N(0xA) && !b_hears_a) ? 0.0f : 0.9f; };
    air.run(10);
    TEST_ASSERT_FALSE(blind_needed(A, N(0xB)));
    b_hears_a = false;
    air.run(40);                                             // B drops A, then leaves it out of its reports
    TEST_ASSERT_TRUE_MESSAGE(A.next_hop(N(0xB)) == N(0xB), "A still hears B and keeps the route");
    TEST_ASSERT_TRUE_MESSAGE(blind_needed(A, N(0xB)), "no alias kept for a neighbour that no longer names us");
    long lost = air.lost, blind = air.blind_tx;
    air.packet(N(0xA), N(0xB));                              // B cannot hear it; a third node could
    TEST_ASSERT_EQUAL_MESSAGE(0, air.lost - lost, "no directed try first");
    TEST_ASSERT_EQUAL(1, air.blind_tx - blind);
    b_hears_a = true;                                        // and the link comes back
    air.run(6);
    TEST_ASSERT_FALSE(blind_needed(A, N(0xB)));
}

// A route that only leads back to where the frame was last sent blind is no reason to carry
// it. M is heard by P alone and hears Z alone. Z hears P, but P does not hear Z, so Z's route
// to M runs Z -> W -> P and ends in the hop that is not confirmed. Z must repeat, not carry.
static void test_unconfirmed_route_is_not_carried() {
    const node_id_t NM = N(1), NP = N(2), NW = N(3), NZ = N(4);
    Router M(NM), P(NP), W(NW), Z(NZ);
    Air air; air.nodes = {&M, &P, &W, &Z};
    air.q = [&](node_id_t f, node_id_t t) -> float {
        if (f == NM) return t == NP ? 0.8f : 0.0f;
        if (t == NM) return f == NZ ? 0.8f : 0.0f;
        if (f == NZ && t == NP) return 0.0f;                 // P does not hear Z
        return 0.9f;
    };
    air.run(14);
    TEST_ASSERT_TRUE(W.routes().find(NM) != nullptr);
    TEST_ASSERT_TRUE(Z.routes().find(NM) != nullptr && Z.routes().find(NM)->cost >= BLIND_GOOD_COST);
    TEST_ASSERT_TRUE_MESSAGE(air.packet(NW, NM), "W to M: P blind, Z repeats");
    TEST_ASSERT_TRUE_MESSAGE(air.packet(NM, NW), "M to W: P carries");
}

// A random mesh of n nodes on a square. `one_way` of the links are heard in one direction only.
struct Field {
    std::vector<Router> r; Air air; std::vector<std::vector<float>> q;
    Field(int n, float one_way, uint32_t seed) {
        std::mt19937 g(seed); std::uniform_real_distribution<float> u(0, 1);
        std::vector<float> x(n), y(n);
        for (int i = 0; i < n; i++) { r.emplace_back(N(100 + i)); x[i] = u(g); y[i] = u(g); }
        q.assign(n, std::vector<float>(n, 0.0f));
        for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) {
            float d2 = (x[i] - x[j]) * (x[i] - x[j]) + (y[i] - y[j]) * (y[i] - y[j]);
            if (d2 > 0.45f * 0.45f) continue;
            q[i][j] = q[j][i] = 0.9f;
            if (u(g) < one_way) (u(g) < 0.5f ? q[i][j] : q[j][i]) = 0.0f;
        }
        for (auto& x_ : r) air.nodes.push_back(&x_);
        air.q = [this](node_id_t f, node_id_t t) -> float {
            int a = -1, b = -1;
            for (size_t i = 0; i < r.size(); i++) { if (r[i].id() == f) a = (int)i; if (r[i].id() == t) b = (int)i; }
            return q[a][b];
        };
    }
    // Is there a chain of hops from a to b, each heard in its direction of travel?
    bool chain(int a, int b) const {
        std::vector<bool> v(r.size(), false); std::vector<int> st{a}; v[a] = true;
        while (!st.empty()) { int k = st.back(); st.pop_back(); if (k == b) return true;
            for (size_t j = 0; j < r.size(); j++) if (!v[j] && q[k][j] > 0.0f) { v[j] = true; st.push_back((int)j); } }
        return false;
    }
};

// Where every link works both ways nothing is sent blind: the cost of this change is zero there.
static void test_healthy_mesh_sends_nothing_blind() {
    for (uint32_t seed = 1; seed <= 20; seed++) {
        Field f(8, 0.0f, seed); f.air.run(14);
        long msgs = 0, ok = 0;
        for (int round = 0; round < 6; round++) {
            f.air.run(1);
            for (int a = 0; a < 8; a++) for (int b = 0; b < 8; b++) if (a != b && f.chain(a, b)) { msgs++; ok += f.air.packet(N(100 + a), N(100 + b)); }
        }
        TEST_ASSERT_EQUAL_MESSAGE(0, f.air.blind_tx, "a blind frame in a mesh of two-way links");
        TEST_ASSERT_EQUAL(msgs, ok);
    }
}

struct Tally { long want = 0, got = 0, tx = 0, blind = 0; };
static Tally field_run(float one_way, bool blind_on, int seeds) {
    Tally t;
    for (uint32_t seed = 1; seed <= (uint32_t)seeds; seed++) {
        Field f(8, one_way, seed); f.air.blind_on = blind_on; f.air.run(14);
        for (int round = 0; round < 4; round++) {
            f.air.run(1);
            for (int a = 0; a < 8; a++) for (int b = 0; b < 8; b++) {
                if (a == b || !f.chain(a, b)) continue;      // only what the air allows at all
                t.want++; t.got += f.air.packet(N(100 + a), N(100 + b));
            }
        }
        t.tx += f.air.tx; t.blind += f.air.blind_tx;
    }
    return t;
}

// With one-way links in the mesh, more packets arrive than before, and a packet still
// costs a few transmissions, not a flood.
static void test_one_way_links_in_a_mesh() {
    for (float share : {0.1f, 0.25f, 0.5f}) {
        Tally before = field_run(share, false, 40), now = field_run(share, true, 40);
        char m[160];
        snprintf(m, sizeof(m), "one-way %.0f%%: delivered %.1f%% -> %.1f%%, tx/packet %.2f -> %.2f, blind %.2f/packet",
                 share * 100, 100.0 * before.got / before.want, 100.0 * now.got / now.want,
                 (double)before.tx / before.want, (double)now.tx / now.want, (double)now.blind / now.want);
        TEST_MESSAGE(m);
        TEST_ASSERT_TRUE_MESSAGE(now.got > before.got, m);
        TEST_ASSERT_TRUE_MESSAGE((double)now.tx / now.want < 6.0, m);
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_tag_tells_nodes_apart);
    RUN_TEST(test_blind_needed);
    RUN_TEST(test_plan);
    RUN_TEST(test_queue_holds_until_due);
    RUN_TEST(test_queue_time_wraps);
    RUN_TEST(test_repeat_stands_down_carry_does_not);
    RUN_TEST(test_queue_full_and_too_long);
    RUN_TEST(test_airtime_share);
    RUN_TEST(test_drive_both_ways);
    RUN_TEST(test_drive_fails_without_blind_frames);
    RUN_TEST(test_node_that_hears_nobody);
    RUN_TEST(test_old_nodes_pass_nothing_on);
    RUN_TEST(test_link_that_turns_one_way_goes_blind);
    RUN_TEST(test_unconfirmed_route_is_not_carried);
    RUN_TEST(test_healthy_mesh_sends_nothing_blind);
    RUN_TEST(test_one_way_links_in_a_mesh);
    return UNITY_END();
}

# Wire format & compatibility policy

This is the on-air contract for RLM. It documents where the
protocol version lives, the capability-bit registry, and the rules that let the
format evolve without a flag-day reflash of the whole mesh.

Golden byte vectors for every packet type are checked in at
`test/test_vectors/` and verified both directions (decode→fields and
fields→bytes) by `pio test -e native`. Those vectors ARE this contract in
executable form; the same canonical bytes seed the fuzzers (`fuzz/corpus/`).

## Layered headers

```
[ LinkHeader (4 B) ][ NetHeader (37 B) ][ payload … ]
 |<--- per hop --->| |<---------- end to end ---------->|
```

All multi-byte fields are little-endian. Structs are packed (`sizeof == on-air`).

### LinkHeader (`include/packet.h`)

| field | bytes | notes |
|---|---|---|
| `prev_hop` | 1 | the sender's alias for this link; in a blind frame, a one-byte tag of the sender |
| `next_hop` | 1 | the receiver's alias for this link, `0xFF` = everyone in reach |
| `link_seq` | 1 | sequence for the hop's acknowledgement; in a blind frame, blind sends left |
| `flags` | 1 | bit 0 `ACK_REQ`, bit 1 `IS_ACK`, bit 2 `BLIND` |

A **blind frame** (`BLIND` set, `next_hop = 0xFF`, a unicast `dst`) is for a hop that works
one way only: it asks for no acknowledgement, and a node that hears it carries it on by its
own confirmed route or repeats it while blind sends are left (`lib/mesh/blind.h`). Firmware
that does not know the flag delivers such a frame when it is the destination and passes
nothing on.

### NetHeader (`include/packet.h`)

| field | bytes | notes |
|---|---|---|
| `ver_type` | 1 | high nibble = **protocol major version**, low nibble = `PacketType` |
| `flags` | 1 | `NetFlags` |
| `ttl` | 1 | decremented per relay |
| `dst` | 16 | destination node id (`0xFF…` = broadcast) |
| `src` | 16 | originating node id |
| `pkt_id` | 2 | dedup + end-to-end ACK correlation |

### Ping (`PKT_PING`, `lib/mesh/ping.h`)

Routed unicast, relayed like any other. It asks a node to answer and collects the route both
ways. Payload:

| field | bytes | notes |
|---|---|---|
| `op` | 1 | 1 = ping, 2 = answer |
| `seq` | 2 | chosen by the node that asks, returned in the answer |
| `n_out` | 1 | entries for the way out, at most 16 |
| `n_back` | 1 | entries for the way back, at most 16; 0 in a ping |
| entries | 6 each | the way out, then the way back |

An entry is `id[4]` (the first four bytes of the node id), `sig` (bits 0 to 6 = signal as
-dBm, bit 7 = the frame arrived as a blind frame) and `snr` (whole dB, signed). Every node
that takes the frame in adds its entry before it passes the frame on, and so does the node
the frame is for: the target to the way out, the node that asked to the way back. The answer
is the ping with `op` changed, sent back by the target's own route, so the two ways can differ.
A node answers one ping in two seconds, whoever asks. Added in v0.25.0; firmware before it
does not pass `PKT_PING` on, so a ping needs every node on its way to know it.

On the console: `ping <node id>` sends one and prints

```
[ping] <node id> seq=<n> ms=<round trip> out=<id8>/<dBm>/<snr>[b],… back=…
[ping] <node id> seq=<n> no answer            (after 30 seconds)
```

`b` marks a hop that arrived blind. `ping` alone prints how many pings this node has received
and answered.

### Relaying, receive gain and transmit limit (v0.26.0)

Three settings, each a console command and a signed setting (`CTRL_SET`, `lib/mesh/control.h`).
None changes a frame on the air, so nodes with and without them work together.

| Console | Setting key | What it does |
|---|---|---|
| `relay on\|off\|auto` | 13, `u8` 0/1 | Off: the node passes on nothing for other nodes, by route or by flood, and its beacon names every route as unreachable, so its neighbours drop their routes through it with the next beacons. It still sends and receives its own traffic. Default `auto` (v0.26.1): a repeater relays, a companion (Bluetooth or RNode mode on, or a board with its own messenger) does not. The signed setting says on or off outright; `auto` is set on the console. |
| `rxboost on\|off\|default` | 14, `u8` 0 off, 1 on, 2 board default | The radio chip's boosted receive gain. Refused on a chip without it (SX1276). |
| `duty <1-100>` | 15, `u8` percent | The most of the time the node may transmit, averaged over ten minutes (`lib/mesh/duty.h`). 100 = no limit, the default. Link ACKs are never held; they are paid for by the frames after them. Beacons count like any frame, so a node on a low limit that has spent it goes quiet until it has earned airtime again. |

A beacon has room for a few routes, so a node with many takes some beacons to withdraw them
all; frames sent through it in that time are dropped and counted (`refused=` in `info`).

A status reply reports them in its settings list (`lib/mesh/telemetry.h`, `lib/mesh/settings.h`):
after the noise byte, `u8 count` and per setting `u8 key | u8 length | value`. Older readers
ignore it. The gateway prints the entries on the `[set]` line as `relay=0|1 rxboost=0|1
duty=<percent>`; a node on older firmware sends none.

## Protocol version (the major version)

The high nibble of `ver_type` is the protocol **major** version — currently
**2** (`PROTO_VERSION`). It changes only on a genuinely incompatible reframing
of the network header itself. Because it is 4 bits, versions 0–15 are possible.

**RX rule (`major = drop`):** a node drops any frame whose major version isn't
the one it speaks. It does **not** guess or partially parse. Drops are counted
(`lib/mesh/version_stats.h`) and surfaced on the node's console as

```
[ver] drops=<n> last=<seen-version> supported=<our-version>
```

which the controller ingests (`KindVersionDrop`) so a mixed-version mesh is
visible on the map instead of silently failing. The line is emitted only once a
foreign-version frame has actually been heard, so a healthy mesh stays quiet.

## Capabilities (the forward-compatibility lever)

Bumping the major version is the blunt instrument. The fine instrument is the
**capability bitfield**: a node advertises what it supports, peers remember it
(`neighbor_table`), and any new feature engages only with peers that advertise
the matching bit (`Router::neighbor_supports(id, CAP_X)`). This is what makes
"the last flag-day change" actually the last — from here on, additive wire
features ride a capability bit, not a version bump.

### Where capabilities live

Capabilities are carried in the **signed announce** (so they're authenticated by
the same Ed25519 signature that proves node identity). The announce header:

```
u8  rep_byte    bit7 = HAS_CAPS, bits0..6 = n_reports (0..MAX_NEIGHBORS)
u8  rt_byte     bit7 = HAS_SEQ (always set since v0.27.0), bits0..6 = n_routes
u16 caps        present IFF HAS_CAPS   (little-endian, capability bits)
u16 seq         the sender's own count (see "Sequence numbers")
… reports, routes …
```

The `HAS_CAPS` bit makes the field self-describing, which is what avoids a
flag-day for its *introduction*:

- A capability-aware node **always** sets `HAS_CAPS` (advertising its caps, even
  when 0 — that itself signals "I speak the negotiated format").
- A capability-aware node decoding a **legacy** announce (no `HAS_CAPS`) read it
  fine as `caps = 0`. Since v0.27.0 such an announce is refused for another reason:
  it has no `HAS_SEQ` either (see "Sequence numbers").
- A **legacy** decoder reading a new announce sees `rep_byte >= 0x80`, i.e.
  `n_reports` far above `MAX_NEIGHBORS`, and cleanly **rejects** it rather than
  misparsing. No network-header version bump is needed.

### Capability bit registry (`lib/mesh/capabilities.h`)

This is a permanent registry — never renumber a shipped bit.

| bit | name | meaning |
|---|---|---|
| 0 | `CAP_SELECTIVE_ACK` | SAR selective-ACK bitmaps (Stretch A) |
| 1 | `CAP_SESSION_ADDR` | 2-byte session/flow short addresses (host session layer) |
| 2 | `CAP_DICT_COMPRESS1` | dictionary text compression v1 (future) |
| 3–15 | reserved | advertise 0; **ignore on receive** |

**Unknown bits MUST be ignored, never rejected.** A newer peer setting a
reserved bit must not cause an older peer to drop the announce — the decoder
preserves the raw `caps` value verbatim and callers test only the bits they know.

`NODE_CAPS` is the set this firmware actually implements today (currently 0 — the
advanced features live in the host bridge layer or aren't built yet). Flip a bit
there the moment its feature lands in firmware.

## Compatibility policy (summary)

- **Minor / additive change** → gate it behind a new capability bit. Peers that
  don't advertise the bit never receive the new form. No version bump.
- **Major / incompatible change** → bump `PROTO_VERSION`. Old and new nodes drop
  each other's frames cleanly and the drop counter makes it visible.
- The announce capability field's introduction was made backward-tolerant via `HAS_CAPS`.
- Sequence numbers (v0.27.0) changed the route entry itself and could not be: all nodes of a
  mesh must run v0.27.0 or later to route for each other.

## Sequence numbers (v0.27.0)

Routes to a node that was switched off used to go round between the others, a hop longer
each lap, for many minutes. A node had no way to tell news of a destination from its own old
route coming back to it by way of a third node. Now every route carries a count.

```
announce header:  … u16 seq …                           the sender's own count
route entry:      id[16] dst, u16 seq, u16 cost_q, u8 hops      (21 bytes, was 35)
```

- Each node counts its own beacons: `seq` in the header goes up by one with every beacon sent.
- A route entry carries the destination's count as it was when that news left the destination.
  A withdrawal (hops above the ceiling) carries the last count its sender held.
- The count is 16 bits and compared as a circle: `a` is newer than `b` when
  `(int16)(a - b) > 0`.
- The next hop is no longer in a route entry. It was there for split horizon, which the
  rule below replaces.

**The rule.** For each destination a node remembers the best it ever held: the newest count,
and the least cost at that count. It keeps that for 60 beacon periods after it lost the route.

- The neighbour the route goes by may always refresh it, also with a higher cost.
- Another neighbour's offer is taken (as the route or as the spare) only if its count is
  newer, or the same with the neighbour's own cost below that least cost. Such a neighbour
  cannot be routing through us.
- The destination heard itself is always believed.
- One thing outside the rule: a spare by a neighbour that says it hears the destination
  itself (hops 1). It takes over only when frames on the route in use go unanswered, when that
  route is withdrawn, or when it is cheaper at a moment the destination itself was just heard.
  A route taken that way is dropped as soon as that neighbour says anything else that does
  not pass the rule.

**After a restart** a node begins at 1 again. Nothing is saved to flash. A neighbour that
hears it with a count behind the one it remembers keeps its own, and puts that route first in
its next beacon. A node that reads a route to itself with a count it has not reached yet
sets its own to one above. Until then the mesh would take its beacons for old news.

**Old and new firmware do not share routes.** `HAS_SEQ` is bit 7 of the route count byte. A
decoder from before v0.27.0 reads that byte as more routes than its table holds and refuses
the announce; this one refuses an announce without the bit. Each still sees the other's
beacon, but learns no routes and no link report from it. Update a mesh from its far end
inwards, so that each node is still reached over nodes of its own kind.

## SAR fragment size

A SAR fragment carries `SAR_CHUNK` payload bytes (all but the last) and the receiver
places fragment `idx` at `idx * SAR_CHUNK`, so the value is part of the format. It was
160 and became **168** in 2026-12 so that a 500-byte Reticulum packet is three fragments,
not four. This was a deliberate break, made before any deployment: the two values do
not interoperate for fragmented packets, and there is no capability bit for it.

## Regenerating the golden vectors

If the format changes intentionally, regenerate the byte arrays in
`test/test_vectors/test_main.cpp` from the library builders (a small host
program that calls `announce_serialize`, `ctrl_build`, `telem_build_*`,
`loc_build_*`, `sar_build_fragment` with the fixed sample inputs and the
deterministic keypair `seed[i] = i*7+1`), and update this document in the same
commit. Reviewers then see the wire change as a diff of real bytes.

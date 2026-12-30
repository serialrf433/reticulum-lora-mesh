#include "ping.h"
#include <stdio.h>

namespace mesh {

uint16_t ping_add(uint8_t* m, uint16_t len, uint16_t cap, node_id_t me, float rssi, float snr, bool blind) {
    if (!ping_len(m, len)) return 0;
    uint8_t& n = m[0] == PING_ASK ? m[3] : m[4];
    if (n >= PING_MAX_HOPS || (uint16_t)(len + PING_ENTRY) > cap) return len;
    uint8_t* e = m + len;
    memcpy(e, me.b, 4);
    int r = (int)(rssi < 0 ? -rssi + 0.5f : 0);
    if (r > 127) r = 127;
    e[4] = (uint8_t)(r | (blind ? 0x80 : 0));
    int s = (int)(snr < 0 ? snr - 0.5f : snr + 0.5f);
    e[5] = (uint8_t)(int8_t)(s > 127 ? 127 : s < -127 ? -127 : s);
    n++;
    return (uint16_t)(len + PING_ENTRY);
}

int ping_way_text(const uint8_t* m, bool back, char* out, int cap) {
    uint8_t n = back ? m[4] : m[3];
    const uint8_t* e = m + PING_HEAD + (back ? m[3] * PING_ENTRY : 0);
    int k = 0;
    if (!n) k = snprintf(out, cap, "-");
    for (uint8_t i = 0; i < n && k < cap - 24; i++, e += PING_ENTRY)
        k += snprintf(out + k, cap - k, "%s%02X%02X%02X%02X/%d/%d%s", i ? "," : "", e[0], e[1], e[2], e[3],
                      -(int)(e[4] & 0x7F), (int)(int8_t)e[5], (e[4] & 0x80) ? "b" : "");
    return k;
}

} // namespace mesh

// settings.h — the table of a node's settings.
//
// A setting is one row: its key on the wire (CTRL_SET, control.h), its name, what kind of
// value it takes, a function that applies and saves it, and for a setting a status reply
// should show, a function that reads it. From the row follow:
//   - the signed command: the value is checked against the row, then applied;
//   - the console: `<name> <value>` and `<name>` alone work for a flag or a number without
//     any code of their own, through the same check and the same function;
//   - the status reply: the settings list (below) carries every row that can be read, and
//     the gateway prints it as `<name>=<value>` on its `[set]` line.
// So a new flag or number is one row and its two functions. Rows of kind OTHER (a name, a
// key, two values in one) keep a console command of their own and are not in the list.
//
// The settings list in a status reply: u8 count | count × { u8 key | u8 len | len bytes },
// integers little-endian. A reader skips a key it does not know by its length.
//
// No I/O; the firmware owns the table (src/main.cpp), the tests build their own.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace mesh {

enum SetKind : uint8_t {
    SET_ACTION,   // no value: something the node does (restart)
    SET_FLAG,     // 0 or 1, one byte; the console takes on/off
    SET_NUMBER,   // an integer lo..hi in `bytes` bytes, little-endian
    SET_OTHER,    // anything else: the function checks the 32 bytes itself
};

constexpr int32_t SET_UNSAID = INT32_MIN;      // from `now`: this node has no such thing (left out of the list)
constexpr uint8_t SET_VALUE_BYTES = 32;        // CTRL_SET_VAL
constexpr uint8_t SET_LIST_MAX = 40;           // bytes of a settings list a reader keeps

struct Setting {
    uint8_t     key;
    SetKind     kind;
    uint8_t     bytes;                         // NUMBER: 1, 2 or 4
    const char* name;
    int32_t     lo, hi;                        // NUMBER
    bool      (*apply)(const uint8_t* value);  // 32 bytes; applies and saves; false = refused
    int32_t   (*now)();                        // the value now; nullptr = not in a status reply
    const char* help;                          // one line for `help`; nullptr = has a command of its own
};

inline const Setting* setting_by_key(const Setting* t, uint8_t n, uint8_t key) {
    for (uint8_t i = 0; i < n; i++) if (t[i].key == key) return &t[i];
    return nullptr;
}
inline const Setting* setting_by_name(const Setting* t, uint8_t n, const char* name) {
    for (uint8_t i = 0; i < n; i++) if (name && !strcmp(t[i].name, name)) return &t[i];
    return nullptr;
}

inline uint8_t setting_bytes(const Setting& s) {
    return s.kind == SET_FLAG ? 1 : s.kind == SET_NUMBER ? s.bytes : 0;
}
// The number in a value (FLAG or NUMBER); negative ranges are read as signed.
inline int32_t setting_read(const Setting& s, const uint8_t* v) {
    const uint8_t n = setting_bytes(s);
    uint32_t u = 0;
    for (uint8_t i = 0; i < n && i < 4; i++) u |= (uint32_t)v[i] << (8 * i);
    if (s.lo < 0 && n < 4 && (u & (1UL << (8 * n - 1)))) u |= ~0UL << (8 * n);   // sign-extend
    return (int32_t)u;
}
inline void setting_write(const Setting& s, int32_t x, uint8_t* v) {
    const uint8_t n = setting_bytes(s);
    for (uint8_t i = 0; i < n && i < 4; i++) v[i] = (uint8_t)((uint32_t)x >> (8 * i));
}
// Is this value one the row allows? The bytes after it must be zero. OTHER: the function decides.
inline bool setting_value_ok(const Setting& s, const uint8_t* v) {
    if (s.kind == SET_ACTION || s.kind == SET_OTHER) return true;
    const uint8_t n = setting_bytes(s);
    if (n != 1 && n != 2 && n != 4) return false;
    for (uint8_t i = n; i < SET_VALUE_BYTES; i++) if (v[i]) return false;
    const int32_t x = setting_read(s, v);
    return s.kind == SET_FLAG ? (x == 0 || x == 1) : (x >= s.lo && x <= s.hi);
}
// Check and apply. The one way in, for a signed command and for the console.
inline bool setting_apply(const Setting* s, const uint8_t* v) {
    return s && s->apply && setting_value_ok(*s, v) && s->apply(v);
}
// A console word as a value: on/off for a flag, an integer for a number, nothing for an action.
inline bool setting_from_text(const Setting& s, const char* text, uint8_t* v) {
    memset(v, 0, SET_VALUE_BYTES);
    if (s.kind == SET_ACTION) return text == nullptr;
    if (!text || !*text) return false;
    int32_t x;
    if (s.kind == SET_FLAG) {
        if (!strcmp(text, "on") || !strcmp(text, "1")) x = 1;
        else if (!strcmp(text, "off") || !strcmp(text, "0")) x = 0;
        else return false;
    } else if (s.kind == SET_NUMBER) {
        char* end = nullptr;
        long l = strtol(text, &end, 10);
        if (end == text || *end) return false;
        if (l < s.lo || l > s.hi) return false;
        x = (int32_t)l;
    } else return false;
    setting_write(s, x, v);
    return true;
}

// The settings list of a status reply. Returns the bytes written; 0 if it does not fit
// (then none is sent).
inline uint16_t settings_list(const Setting* t, uint8_t n, uint8_t* out, uint16_t cap) {
    if (cap < 1) return 0;
    uint16_t at = 1; uint8_t count = 0;
    for (uint8_t i = 0; i < n; i++) {
        const uint8_t len = setting_bytes(t[i]);
        if (!t[i].now || !len) continue;
        const int32_t x = t[i].now();
        if (x == SET_UNSAID) continue;
        if ((uint16_t)(at + 2 + len) > cap) return 0;
        out[at++] = t[i].key; out[at++] = len;
        setting_write(t[i], x, out + at); at = (uint16_t)(at + len);
        count++;
    }
    out[0] = count;
    return at;
}
// Is this a well-formed list? (count, then that many entries, nothing after.)
inline bool settings_list_ok(const uint8_t* l, uint16_t len) {
    if (len < 1) return false;
    uint16_t at = 1;
    for (uint8_t i = 0; i < l[0]; i++) {
        if ((uint16_t)(at + 2) > len) return false;
        at = (uint16_t)(at + 2 + l[at + 1]);
        if (at > len) return false;
    }
    return at == len;
}
// A list as text for the `[set]` line: ` <name>=<value>` per entry, by the reader's own
// table; an entry it has no row for as ` k<key>=<hex bytes>`. Returns the characters written.
inline uint16_t settings_list_text(const Setting* t, uint8_t n, const uint8_t* l, uint16_t len,
                                   char* out, uint16_t cap) {
    if (cap) out[0] = 0;
    if (!settings_list_ok(l, len)) return 0;
    uint16_t at = 1, w = 0;
    for (uint8_t i = 0; i < l[0]; i++) {
        const uint8_t key = l[at], vl = l[at + 1]; const uint8_t* v = l + at + 2;
        at = (uint16_t)(at + 2 + vl);
        const Setting* s = setting_by_key(t, n, key);
        int k;
        if (s && setting_bytes(*s) == vl) {
            k = snprintf(out + w, (size_t)(cap - w), " %s=%ld", s->name, (long)setting_read(*s, v));
        } else {
            k = snprintf(out + w, (size_t)(cap - w), " k%u=", (unsigned)key);
            for (uint8_t j = 0; j < vl && k > 0 && w + k + 2 < cap; j++) k += snprintf(out + w + k, (size_t)(cap - w - k), "%02X", v[j]);
        }
        if (k < 0 || w + k >= cap) { out[w] = 0; break; }      // no room: stop at a whole entry
        w = (uint16_t)(w + k);
    }
    return w;
}

} // namespace mesh

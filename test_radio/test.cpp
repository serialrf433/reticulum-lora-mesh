// How src/radio_hal.cpp sets up the radio of one board, against a simulated radio (stub/). run.sh
// builds and runs this once for every board. A board that is set up wrong still seems to work at close
// range: it is only weak or half deaf. So what each board needs is written down here a second time,
// taken from MeshCore's variant of it, and compared.
#include <stdio.h>
#include <stdlib.h>
#include <SPI.h>
#include "radio_hal.h"

Pins pins; uint32_t now_ms = 1000; SPIClass SPI; FakeRadio* FakeRadio::it;

#define CHECK(c) do { if (!(c)) { printf("  FAILED line %d: %s\n", __LINE__, #c); fails++; } } while (0)
static int fails = 0;

struct Want { mesh::BoardId board; float tcxo; bool dio2; uint32_t rxen, txen; };
static const uint32_t NC = RADIOLIB_NC;
static const Want WANT[] = {
    //                                   TCXO  DIO2   RXEN TXEN
    { mesh::BOARD_RAK_4631_NRF52840,          1.6f, true,  NC,  NC },   // MeshCore 1.8 V; 1.6 V proven on ours
    { mesh::BOARD_SEEED_XIAOWIO_NRF52840,     1.8f, true,  D5,  NC },
    { mesh::BOARD_GENERIC_PROMICRO_NRF52840,  1.8f, true,  2,   NC },
    { mesh::BOARD_SEEED_T1000E_NRF52840,      1.6f, false, NC,  NC },   // LR1110: see the table check
    { mesh::BOARD_SEEED_WIOTRACKERL1_NRF52840,1.8f, true,  D5,  NC },
    { mesh::BOARD_SEEED_SOLAR_NRF52840,       1.8f, true,  D5,  NC },
    { mesh::BOARD_HELTEC_T114_NRF52840,       1.8f, true,  NC,  NC },
    { mesh::BOARD_RAK_3401_NRF52840,          1.8f, true,  NC,  NC },
    { mesh::BOARD_HELTEC_V4_ESP32S3,          1.8f, true,  NC,  NC },
    { mesh::BOARD_HELTEC_V3_ESP32S3,          1.8f, true,  NC,  NC },
    { mesh::BOARD_SEEED_XIAOWIO_ESP32S3,      1.8f, true,  38,  NC },
    { mesh::BOARD_LILYGO_TLORAV21_ESP32,      0.0f, false, NC,  NC },   // SX1276, switches by itself
    { mesh::BOARD_LILYGO_TDECK_ESP32S3,       1.8f, true,  NC,  NC },
    { mesh::BOARD_WHY_2025BADGE_ESP32C6,      0.0f, false, NC,  3  },
    { mesh::BOARD_BQ_STATIONG2_ESP32S3,       1.8f, true,  NC,  NC },
};

#if !defined(AGN_RADIO_SX1276)
static bool want_boost = LORA_RX_BOOST_DEFAULT != 0;   // the board's own, until `rxboost` says otherwise
#endif
static void check_setup() {
    const Setup& s = FakeRadio::it->s;
    const Want* w = nullptr;
    for (auto& x : WANT) if (x.board == AGN_BOARD_ID) w = &x;
    if (!w) { printf("  FAILED: this board has no line in WANT (test_radio/test.cpp)\n"); fails++; return; }
    CHECK(fabsf(s.tcxo - w->tcxo) < 0.01f);
    CHECK(s.dio2 == w->dio2);
    CHECK(s.rxen == w->rxen);
    CHECK(s.txen == w->txen);
#if defined(AGN_RADIO_LR1110)
    // DIO5..8 for each mode. All low while sending or receiving = no antenna.
    const uint32_t P[4] = { RADIOLIB_LR11X0_DIO5, RADIOLIB_LR11X0_DIO6, RADIOLIB_LR11X0_DIO7, RADIOLIB_LR11X0_DIO8 };
    for (int i = 0; i < 4; i++) CHECK(s.sw_pins[i] == P[i]);
    auto is = [&](int mode, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
        for (auto& m : s.sw) if (m.mode == mode) return m.values[0] == a && m.values[1] == b && m.values[2] == c && m.values[3] == d;
        return false; };
    CHECK(is(LR11x0::MODE_RX,    HIGH, LOW,  LOW, HIGH));
    CHECK(is(LR11x0::MODE_TX,    HIGH, HIGH, LOW, HIGH));
    CHECK(is(LR11x0::MODE_TX_HP, LOW,  HIGH, LOW, HIGH));
    CHECK(s.boosted == want_boost);
#elif defined(AGN_RADIO_SX1276)
    CHECK(s.ma >= 120);           // 20 dBm needs it
#else
    CHECK(s.ma >= 118 && s.ma <= 140);   // 22 dBm draws 118 mA; 140 is the chip's own limit
    CHECK(s.boosted == want_boost);
#endif
#if defined(LORA_SX1262_RX_PATCH)
    CHECK(s.patch & 1);
#endif
}

// ---- the amplifier's transmit line, looked at when the radio starts to send and to listen ----
static int tx_pin = -1, wrong = 0;
static void at_send()   { if (tx_pin >= 0 && !(pins.mode[tx_pin] == OUTPUT && pins.level[tx_pin] == HIGH)) wrong++; }
static void at_listen() { if (tx_pin >= 0 && !(pins.mode[tx_pin] == OUTPUT && pins.level[tx_pin] == LOW)) wrong++; }

static void send_one(RadioHal& r) {
    FakeRadio& f = *FakeRadio::it; const int sent = f.sends; const uint8_t b[4] = { 1, 2, 3, 4 };
    CHECK(r.send(b, 4));
    f.irq(); r.poll();                      // the scan found the channel free
    CHECK(f.sends == sent + 1);
    f.irq(); r.poll();                      // sent
    CHECK(!r.busy());
}

static void run(const char* what) {
    printf("  %s\n", what);
    RadioHal r;                             // a new one each time, as after a restart
    FakeRadio& f = *FakeRadio::it; f.at_send = at_send; f.at_listen = at_listen;
    wrong = 0;
    CHECK(r.begin(nullptr, radio_default_config()) == 0);
    check_setup();
    CHECK(f.s.power == LORA_DEFAULT_TX_POWER_DBM);
    send_one(r);
    // Everything the chip forgets has to come back when the receiver is set up again.
    const int n = f.begins;
    now_ms += 10; r.agc_reset_soon(); r.poll();
    CHECK(f.begins == n + 1);
    check_setup();
    send_one(r);
    // Another setting must not undo any of it.
    RadioCfg c = r.config(); c.power_dbm = 10;
    CHECK(r.apply_config(c) == 0);
    CHECK(f.s.power == 10);
    check_setup();
    send_one(r);
#if !defined(AGN_RADIO_SX1276)
    // `rxboost`: the other gain from the next time the receiver is set up, and it stays.
    CHECK(r.rx_boost() == want_boost);
    want_boost = !want_boost; r.set_rx_boost(want_boost);
    now_ms += 10; r.agc_reset_soon(); r.poll();
    check_setup();
    c.power_dbm = LORA_DEFAULT_TX_POWER_DBM; CHECK(r.apply_config(c) == 0);
    check_setup();
    send_one(r);
    want_boost = LORA_RX_BOOST_DEFAULT != 0;
#endif
    CHECK(wrong == 0);
}

#ifdef AGN_SD_CS
// A memory card on the radio's wires is told to go idle with its select line low (which makes
// it keep quiet from then on), with the radio's own select line high so the radio takes none
// of it. Once at start-up, and again later for a card that is put in afterwards.
static size_t go_idle_at(size_t from) {
    static const uint8_t cmd[] = { 0x40, 0x00, 0x00, 0x00, 0x00, 0x95 };
    for (size_t i = from; i + 6 <= SPI.sent.size(); i++) {
        bool hit = true;
        for (size_t k = 0; k < 6; k++) if (SPI.sent[i + k].b != cmd[k] || SPI.sent[i + k].a != LOW) hit = false;
        if (hit) return i;
    }
    return SIZE_MAX;
}
static void test_memory_card() {
    pins = Pins{}; SPI = SPIClass{}; SPI.watch_a = AGN_SD_CS; SPI.watch_c = LORA_SPI_NSS; now_ms = 1000;
    RadioHal r; r.begin(nullptr, radio_default_config());
    const size_t at = go_idle_at(0);
    CHECK(at != SIZE_MAX);
    if (at == SIZE_MAX) return;
    CHECK(at >= 10);                                           // 80 clocks first ...
    for (size_t i = 0; i < at; i++) CHECK(SPI.sent[i].b == 0xFF && SPI.sent[i].a == HIGH);   // ... with the card not selected
    for (const auto& x : SPI.sent) { CHECK(x.c == HIGH); CHECK(x.hz <= 400000); }           // never with the radio selected, and slowly
    CHECK(pins.level[AGN_SD_CS] == HIGH && SPI.open == 0);     // and the card is let go again
    const size_t n = SPI.sent.size();
    r.poll(); CHECK(SPI.sent.size() == n);                     // not on every pass
    now_ms += 31000; r.poll();
    CHECK(go_idle_at(n) != SIZE_MAX);                          // a card put in later is caught within half a minute
    CHECK(pins.level[AGN_SD_CS] == HIGH && SPI.open == 0);
}
#endif

// ---- a transmitter whose transmissions never end goes quiet, tries again later, and recovers ----
static void test_stuck_transmitter() {
    printf("  stuck transmitter\n");
    RadioHal r; FakeRadio& f = *FakeRadio::it; f.at_send = nullptr; f.at_listen = nullptr;
    CHECK(r.begin(nullptr, radio_default_config()) == 0);
    const uint8_t b[4] = { 1, 2, 3, 4 };
    auto stuck = [&]() {                    // on the air, and the end never comes
        const int sent = f.sends; const uint32_t restarts = r.recover_count();
        CHECK(r.send(b, 4)); f.irq(); r.poll();
        CHECK(f.sends == sent + 1);
        now_ms += 20000; r.poll();
        CHECK(r.recover_count() == restarts + 1);
        now_ms += 100; r.poll();
    };
    for (int i = 0; i < mesh::TxGuard::FAILS_MAX; i++) { CHECK(!r.tx_guard().quiet()); stuck(); }
    CHECK(r.tx_guard().quiet() && r.tx_guard().holds() == 1);
    int sent = f.sends;
    for (int i = 0; i < 5; i++) { CHECK(r.send(b, 4)); now_ms += 1000; r.poll(); }      // taken and dropped
    CHECK(f.sends == sent && r.tx_quiet_drops() == 5 && !r.busy());
    now_ms += mesh::TxGuard::QUIET_MIN_MS;
    stuck();                                // the one try fails: quiet again, for twice as long
    CHECK(r.tx_guard().quiet() && r.tx_guard().pause_ms() == 2 * mesh::TxGuard::QUIET_MIN_MS);
    sent = f.sends; CHECK(r.send(b, 4)); CHECK(f.sends == sent);
    now_ms += 2 * mesh::TxGuard::QUIET_MIN_MS;
    send_one(r);                            // this one ends: all is forgotten
    CHECK(!r.tx_guard().quiet() && r.tx_guard().fails() == 0);
    send_one(r);
}

int main() {
#if defined(LORA_FEM_EN)
    // Two versions of the Heltec V4: the amplifier pulls its enable line down (V4.2) or up (V4.3).
    pins = Pins{}; pins.pulled[2] = LOW; tx_pin = 46; run("V4.2, GC1109");
    CHECK(pins.level[7] == HIGH && pins.level[2] == HIGH);
    CHECK(pins.mode[5] != OUTPUT);
    { RadioHal r; r.begin(nullptr, radio_default_config()); CHECK(!strcmp(r.amplifier(), "GC1109")); }
    pins = Pins{}; pins.pulled[2] = HIGH; tx_pin = 5; run("V4.3, KCT8103L");
    CHECK(pins.level[7] == HIGH && pins.level[2] == HIGH);
    { RadioHal r; r.begin(nullptr, radio_default_config()); CHECK(!strcmp(r.amplifier(), "KCT8103L")); }
#else
    run("radio set-up");
    { RadioHal r; CHECK(r.amplifier() == nullptr); }
#endif
#ifdef AGN_SD_CS
    test_memory_card();
#endif
    test_stuck_transmitter();
    if (fails) { printf("  %d FAILED\n", fails); return 1; }
    return 0;
}

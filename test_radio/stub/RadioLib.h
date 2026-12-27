// A radio that remembers how it was set up. begin() leaves the chip as RadioLib 7.7.1 does: 60 mA
// current limit, normal receive gain, antenna switch not set. A fresh begin() forgets everything.
#pragma once
#include "Arduino.h"
#include <vector>
#include <array>
#define RADIOLIB_NC 0xFFFFFFFFu
#define RADIOLIB_ERR_NONE 0
#define RADIOLIB_ERR_CRC_MISMATCH -7
#define RADIOLIB_ERR_LORA_HEADER_DAMAGED -24
#define RADIOLIB_ERR_SPI_CMD_INVALID -706
#define RADIOLIB_ERR_SPI_CMD_FAILED -707
#define RADIOLIB_PREAMBLE_DETECTED -14
#define RADIOLIB_LORA_DETECTED -702
#define RADIOLIB_CHANNEL_FREE -15
#define RADIOLIB_IRQ_HEADER_VALID 4
#define RADIOLIB_IRQ_PREAMBLE_DETECTED 2
#define RADIOLIB_IRQ_RX_DEFAULT_FLAGS 0u
#define RADIOLIB_IRQ_RX_DEFAULT_MASK 0u
#define RADIOLIB_SX126X_RX_TIMEOUT_INF 0xFFFFFFu
#define RADIOLIB_SX127X_REG_MODEM_STAT 0x18
#define RADIOLIB_LR11X0_DIO5 0x80000005u
#define RADIOLIB_LR11X0_DIO6 0x80000006u
#define RADIOLIB_LR11X0_DIO7 0x80000007u
#define RADIOLIB_LR11X0_DIO8 0x80000008u
#define END_OF_MODE_TABLE { LR11x0::MODE_END_OF_TABLE, {} }

struct Module {
    static const size_t RFSWITCH_MAX_PINS = 5;
    struct RfSwitchMode_t { uint8_t mode; std::array<uint32_t, RFSWITCH_MAX_PINS> values; };
    Module(uint32_t, uint32_t, uint32_t, uint32_t) {}
    uint8_t SPIreadRegister(uint32_t) { return 0; }
};
struct LR11x0 { enum { MODE_END_OF_TABLE, MODE_STBY = 1, MODE_RX, MODE_TX, MODE_TX_HP, MODE_TX_HF, MODE_GNSS, MODE_WIFI }; };

struct Setup {
    float ma, tcxo; bool boosted, dio2; uint32_t rxen, txen; int power; uint8_t patch;
    uint32_t sw_pins[Module::RFSWITCH_MAX_PINS]; std::vector<Module::RfSwitchMode_t> sw;
};
struct FakeRadio {
    static FakeRadio* it;
    Setup s; int begins = 0, sends = 0, listens = 0; void (*irq)() = nullptr;
    void (*at_send)() = nullptr; void (*at_listen)() = nullptr;
    FakeRadio(Module*) { it = this; fresh(); }
    void fresh() { s = Setup{}; s.ma = 60; s.rxen = s.txen = RADIOLIB_NC; for (auto& p : s.sw_pins) p = RADIOLIB_NC; }
    int16_t start(int power, float tcxo) { begins++; fresh(); s.power = power; s.tcxo = tcxo; return 0; }
    int16_t setCurrentLimit(float ma) { s.ma = ma; return 0; }
    int16_t setRxBoostedGainMode(bool b) { s.boosted = b; return 0; }
    int16_t setDio2AsRfSwitch(bool b) { s.dio2 = b; return 0; }
    void    setRfSwitchPins(uint32_t rx, uint32_t tx) { s.rxen = rx; s.txen = tx; }
    void    setRfSwitchTable(const uint32_t (&p)[Module::RFSWITCH_MAX_PINS], const Module::RfSwitchMode_t t[]) {
        for (size_t i = 0; i < Module::RFSWITCH_MAX_PINS; i++) s.sw_pins[i] = p[i];
        for (s.sw.clear(); t->mode != LR11x0::MODE_END_OF_TABLE; t++) s.sw.push_back(*t);
    }
    int16_t setCRC(int) { return 0; }
    int16_t setFrequency(float) { return 0; }
    int16_t setBandwidth(float) { return 0; }
    int16_t setSpreadingFactor(uint8_t) { return 0; }
    int16_t setCodingRate(uint8_t) { return 0; }
    int16_t setSyncWord(uint8_t) { return 0; }
    int16_t setOutputPower(int8_t p) { s.power = p; return 0; }
    int16_t setPreambleLength(size_t) { return 0; }
    int16_t readRegister(uint16_t, uint8_t* v, size_t) { *v = s.patch; return 0; }
    int16_t writeRegister(uint16_t, uint8_t* v, size_t) { s.patch = *v; return 0; }
    void setDio1Action(void (*f)()) { irq = f; }
    void setIrqAction(void (*f)()) { irq = f; }
    void setDio0Action(void (*f)(), int) { irq = f; }
    int16_t startReceive() { listens++; if (at_listen) at_listen(); return 0; }
    int16_t startReceive(uint32_t, uint32_t, uint32_t, size_t) { return startReceive(); }
    int16_t startTransmit(const uint8_t*, size_t) { sends++; if (at_send) at_send(); return 0; }
    int16_t finishTransmit() { return 0; }
    int16_t startChannelScan() { return 0; }
    int16_t getChannelScanResult() { return RADIOLIB_CHANNEL_FREE; }
    uint32_t getIrqFlags() { return 0; }
    uint32_t getTimeOnAir(size_t) { return 100000; }
    size_t getPacketLength() { return 0; }
    int16_t readData(uint8_t*, size_t) { return 0; }
    float getRSSI(bool = true, bool = false) { return -110; }
    float getSNR() { return 10; }
    float getFrequencyError() { return 0; }
    int16_t sleep() { return 0; }
    int16_t reset() { return 0; }
};
struct SX126x : FakeRadio { using FakeRadio::FakeRadio;
    int16_t begin(float, float, uint8_t, uint8_t, uint8_t, int8_t p, uint16_t, float tcxo) { return start(p, tcxo); } };
struct SX1262 : SX126x { using SX126x::SX126x; };
struct LR1110 : SX126x { using SX126x::SX126x; };
struct SX1276 : FakeRadio { using FakeRadio::FakeRadio;
    int16_t begin(float, float, uint8_t, uint8_t, uint8_t, int8_t p, uint16_t, uint8_t) { return start(p, 0); } };

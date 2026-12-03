// Тества РЕАЛНИЯ firmware_src/executor/radio_io.cpp (с queues, consumers, crypto, channel_access) срещу имитирано радио:
// отказ (NACK) на команда и отговор на заявка за състояние. Обхождането е както в loop() на executor.ino.
#include "test_framework.h"

#include <cstring>
#include <vector>

#include <LoRa.h>
#include "cad.h"
#include "config_storage.h"
#include "consumers.h"
#include "crypto_common.h"
#include "power_mgmt.h"
#include "queues.h"
#include "radio_io.h"

// ---------------- настройките, които config_storage.cpp чете от EEPROM ----------------
char MY_M_ID[MODULE_ID_LEN + 1] = "E007";
char consumerList[MAX_CONSUMERS][CONSUMER_ID_LEN + 1] = {"V01", "P01"};
uint8_t consumerPins[MAX_CONSUMERS] = {5, 6};
uint8_t NUM_CONSUMERS = 2;
uint32_t LORA_FREQ_HZ = 433000000;
uint8_t LORA_SF = 7;
uint32_t LORA_BW_HZ = 125000;
uint8_t NETWORK_KEY[CRYPTO_KEY_LEN] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
CeilingCounter txCounter;

// ---------------- радио и захранване (cad.cpp и power_mgmt.cpp не се компилират тук) ----------------
LoRaClass LoRa;
static std::vector<std::vector<uint8_t>> sent;
bool radioRxPending() { return LoRa.rxPending != 0; }
bool channelActive() { return false; }
bool loraTransmit(const uint8_t *buf, uint8_t len) { sent.push_back(std::vector<uint8_t>(buf, buf + len)); return true; }
void radioSetLowDataRateOptimize(bool) {}
void radioApplyModemSettings() {}
volatile uint8_t wdt_ticks = 0;
bool wdt_ticks_consume(uint8_t) { return false; }
void wdt_feed() {}

// ---------------- помощни ----------------
static const uint8_t GW_ID[6] = {'G', '0', '0', '1', 0, 0};
static uint32_t gwCounter = 100;

static void run(uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 5) {
    g_fakeMillis += 5;
    radioReceivePoll();
    processRx();
    ackManager();
    restartRespManager();
    radioTxTick();
  }
}

// [целеви M_ID][wire от gateway-я]
static void fromGateway(uint8_t type, const uint8_t *pt, uint8_t len, const char *target = "E007", bool breakTag = false) {
  uint8_t out[64] = {0};
  strncpy((char *)out, target, MODULE_ID_LEN);
  uint8_t n = cryptoBuildWirePacket(out + MODULE_ID_LEN, NETWORK_KEY, type, GW_ID, gwCounter++, pt, len);
  if (breakTag) out[MODULE_ID_LEN + n - 1] ^= 1;
  LoRa.inject(out, MODULE_ID_LEN + n);
}

static void command(const char *id, uint8_t com, const char *target = "E007", bool breakTag = false) {
  uint8_t pt[6] = {0};
  strncpy((char *)pt, id, 4);
  pt[4] = com;
  fromGateway(CRYPTO_TYPE_GW_CMD, pt, 6, target, breakTag);
}

struct Reply { bool ok; uint8_t pt[64]; uint8_t len; };
static Reply parse(const std::vector<uint8_t> &w, uint8_t type) {
  Reply r = {};
  uint8_t sender[6];
  r.ok = cryptoParseWirePacket(w.data(), (uint8_t)w.size(), NETWORK_KEY, type, sender, r.pt, &r.len) && memcmp(sender, MY_M_ID, 6) == 0;
  return r;
}

static void reset() {
  g_fakeMillis += 60000;
  run(2000);
  digitalWrite(5, LOW);
  digitalWrite(6, LOW);
  sent.clear();
}

static void expectAck(const char *id, uint8_t com, uint8_t status) {
  ASSERT_EQ((int)sent.size(), 1);
  if (sent.size() != 1) return;
  Reply r = parse(sent[0], CRYPTO_TYPE_EXEC_ACK);
  ASSERT_TRUE(r.ok);
  ASSERT_EQ((int)r.len, 6);
  ASSERT_TRUE(strncmp((const char *)r.pt, id, 4) == 0);
  ASSERT_EQ((int)r.pt[4], (int)com);
  ASSERT_EQ((int)r.pt[5], (int)status);
}

static void expectStates(uint8_t v01, uint8_t p01) {
  ASSERT_EQ((int)sent.size(), 1);
  if (sent.size() != 1) return;
  Reply r = parse(sent[0], CRYPTO_TYPE_STATE_RESP);
  ASSERT_TRUE(r.ok);
  ASSERT_EQ((int)r.len, 10);
  ASSERT_TRUE(memcmp(r.pt, "V01\0", 4) == 0);
  ASSERT_EQ((int)r.pt[4], (int)v01);
  ASSERT_TRUE(memcmp(r.pt + 5, "P01\0", 4) == 0);
  ASSERT_EQ((int)r.pt[9], (int)p01);
}

// ---------------- отказ ----------------
TEST(unknown_consumer_is_nacked_and_nothing_switches) {
  reset();
  command("XXX", CMD_ON);
  run(2000);
  expectAck("XXX", CMD_ON, STATUS_NACK);
  ASSERT_EQ(digitalRead(5), LOW);
  ASSERT_EQ(digitalRead(6), LOW);
}

TEST(invalid_command_code_is_nacked_and_nothing_switches) {
  reset();
  command("V01", 0x55);
  run(2000);
  expectAck("V01", 0x55, STATUS_NACK);
  ASSERT_EQ(digitalRead(5), LOW);
}

TEST(nack_waits_for_the_half_duplex_pause) {
  reset();
  command("XXX", CMD_ON);
  run(400);
  ASSERT_EQ((int)sent.size(), 0);
  run(400);
  ASSERT_EQ((int)sent.size(), 1);
}

TEST(command_for_another_module_or_with_bad_mac_gets_no_answer) {
  reset();
  command("V01", CMD_ON, "E999");
  run(2000);
  command("V01", CMD_ON, "E007", true);
  run(2000);
  ASSERT_EQ((int)sent.size(), 0);
  ASSERT_EQ(digitalRead(5), LOW);
}

// ---------------- заявка за състояние ----------------
TEST(state_request_reports_all_off) {
  reset();
  uint8_t none = 0;
  fromGateway(CRYPTO_TYPE_STATE_REQ, &none, 0);
  run(2000);
  expectStates(0, 0);
}

TEST(state_request_reports_the_real_pin_states_after_a_command) {
  reset();
  command("P01", CMD_ON);
  run(2000);
  expectAck("P01", CMD_ON, STATUS_ACK);
  ASSERT_EQ(digitalRead(6), HIGH);
  sent.clear();
  uint8_t none = 0;
  fromGateway(CRYPTO_TYPE_STATE_REQ, &none, 0);
  run(2000);
  expectStates(0, 1);
}

TEST(state_request_for_another_module_or_with_bad_mac_gets_no_answer) {
  reset();
  uint8_t none = 0;
  fromGateway(CRYPTO_TYPE_STATE_REQ, &none, 0, "E999");
  run(2000);
  fromGateway(CRYPTO_TYPE_STATE_REQ, &none, 0, "E007", true);
  run(2000);
  ASSERT_EQ((int)sent.size(), 0);
}

int main() {
  txCounter.begin(91);
  radio_setup();
  return runAllTests();
}

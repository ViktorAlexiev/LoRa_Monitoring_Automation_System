// libFuzzer: приемането на AVR executor-а (radio_io.cpp) с имитирано радио - сурови и подписани пакети.
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <LoRa.h>
#include "cad.h"
#include "config_storage.h"
#include "consumers.h"
#include "crypto_common.h"
#include "power_mgmt.h"
#include "queues.h"
#include "radio_io.h"

char MY_M_ID[MODULE_ID_LEN + 1] = "E007";
char consumerList[MAX_CONSUMERS][CONSUMER_ID_LEN + 1] = {"V01", "P01"};
uint8_t consumerPins[MAX_CONSUMERS] = {5, 6};
uint8_t NUM_CONSUMERS = 2;
uint32_t LORA_FREQ_HZ = 433000000;
uint8_t LORA_SF = 7;
uint32_t LORA_BW_HZ = 125000;
uint8_t NETWORK_KEY[CRYPTO_KEY_LEN] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
CeilingCounter txCounter;
LoRaClass LoRa;
bool radioRxPending() { return LoRa.rxPending != 0; }
bool channelActive() { return false; }
bool loraTransmit(const uint8_t *, uint8_t len) { if (len > CRYPTO_OVERHEAD + MAX_CONSUMERS * 5) __builtin_trap(); return true; }
void radioSetLowDataRateOptimize(bool) {}
void radioApplyModemSettings() {}
volatile uint8_t wdt_ticks = 0;
static bool hb = false;
bool wdt_ticks_consume(uint8_t) { bool r = hb; hb = false; return r; }
void wdt_feed() {}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static bool once = (freopen("/dev/null", "w", stdout) != nullptr);
  (void)once;
  size_t i = 0;
  auto byte = [&]() -> uint8_t { return i < size ? data[i++] : 0; };
  NUM_CONSUMERS = byte() % (MAX_CONSUMERS + 1);
  for (int k = 0; k < NUM_CONSUMERS; k++) {
    for (int j = 0; j < 4; j++) consumerList[k][j] = (char)byte();
    consumerList[k][4] = 0;
    consumerPins[k] = byte() % 20;
  }
  for (int step = 0; step < 12 && i < size; step++) {
    uint8_t op = byte() % 3, pkt[256];
    int n = 0;
    if (op == 0) {
      n = byte();
      for (int k = 0; k < n; k++) pkt[k] = byte();
    } else {
      static const uint8_t types[3] = {CRYPTO_TYPE_GW_CMD, CRYPTO_TYPE_STATE_REQ, CRYPTO_TYPE_STATE_RESP_ACK};
      uint8_t type = types[byte() % 3], pt[6], id[6] = {'G', '0', '0', '1', 0, 0};
      for (int k = 0; k < 6; k++) pt[k] = byte();
      if (op == 1) memcpy(pt, NUM_CONSUMERS ? consumerList[pt[0] % NUM_CONSUMERS] : "V01", 4);
      memcpy(pkt, "E007\0", 6);
      n = 6 + cryptoBuildWirePacket(pkt + 6, NETWORK_KEY, type, id, byte() + 1u, pt, type == CRYPTO_TYPE_GW_CMD ? 6 : 0);
    }
    LoRa.inject(pkt, n);
    hb = (byte() % 16) == 0;
    for (int t = 0; t < 4; t++) {
      g_fakeMillis += 400;
      radioReceivePoll();
      processRx();
      heartbeat_tick();
      ackManager();
      restartRespManager();
      radioTxTick();
    }
  }
  for (int t = 0; t < 30; t++) { g_fakeMillis += 600; processRx(); ackManager(); radioTxTick(); }   // опашките се изпразват
  return 0;
}

// libFuzzer: целият вход на gateway-я - радио пакети (gw_radio.cpp: handleIncoming) и MQTT съобщения -> gw_logic.
#include "gw_radio.cpp"          // за статичната handleIncoming
#include "gw_logic.h"
#include "fz.h"
#include "fz_task.h"
#include "sim.h"
#include "sim_periph.h"

static GwConfig cfg;
static QueueHandle_t inQ, outQ;

static void drain() {
  GwMsg m;
  TxReq r;
  while (xQueueReceive(inQ, &m, 0) == pdTRUE) gw_logic_handle(m);
  while (xQueueReceive(outQ, &r, 0) == pdTRUE) if (r.len > sizeof(r.buf)) __builtin_trap();
}

static void one(const uint8_t *data, size_t size) {
  static bool once = [] {
    memset(&cfg, 0, sizeof(cfg));
    strcpy(cfg.id, "G001");
    memcpy(cfg.key, FZ_KEY, 16);
    cfg.hasKey = true;
    inQ = xQueueCreate(16, sizeof(GwMsg));
    outQ = xQueueCreate(GW_TX_QUEUE_SIZE, sizeof(TxReq));
    return true;
  }();
  (void)once;
  gw_radio_reset(&cfg, inQ, outQ);
  gw_logic_reset(&cfg, inQ, outQ);
  sim::log_clear();
  Input in{data, size};
  static const uint8_t types[6] = {CRYPTO_TYPE_SENSOR, CRYPTO_TYPE_REPEATER_HB, CRYPTO_TYPE_EXEC_HB, CRYPTO_TYPE_EXEC_ACK,
                                   CRYPTO_TYPE_STATE_RESP, CRYPTO_TYPE_STATE_RESP_RESTART};
  for (int step = 0; step < 12 && in.n; step++) {
    uint8_t op = in.byte() % 4;
    if (op == 0) {                                                  // сурови байтове
      std::vector<uint8_t> raw = in.bytes(in.byte());
      if (!raw.empty()) handleIncoming(raw.data(), (int32_t)raw.size());
    } else if (op == 1) {                                           // подписан uplink с произволно съдържание
      uint8_t type = types[in.byte() % 6];
      std::string who = in.byte() % 2 ? "E007" : std::string(6, (char)in.byte());
      std::vector<uint8_t> w = fzSigned(in, type, who.c_str(), in.byte() % (CRYPTO_MAX_PT + 1));
      if (!w.empty()) handleIncoming(w.data(), (int32_t)w.size());
    } else if (op == 2) {                                           // MQTT от сървъра
      const char *topic = in.byte() % 2 ? TOPIC_COMMANDS : TOPIC_STATE_REQ;
      std::vector<uint8_t> body = in.bytes(in.byte());
      if (in.byte() % 3 == 0) {
        static const char good[] = "{\"M_ID\":\"E007\",\"C_ID\":\"V01\",\"com\":\"A1\"}";
        body.assign(good, good + sizeof(good) - 1);
      }
      std::vector<char> exact(body.begin(), body.end());            // без нула накрая: ASan хваща четене отвъд
      gw_mqtt_on_message(topic, exact.empty() ? "" : exact.data(), exact.size(), nullptr);      // празно съобщение: валиден указател
    } else {
      vTaskDelay(pdMS_TO_TICKS((uint32_t)in.byte() * 100));
      gw_logic_tick();
    }
    drain();
  }
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  fzRun([=] { one(data, size); });
  return 0;
}

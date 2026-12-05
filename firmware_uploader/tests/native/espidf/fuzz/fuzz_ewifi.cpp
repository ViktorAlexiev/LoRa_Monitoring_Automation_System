// libFuzzer: MQTT съобщенията на Wi-Fi executor-а (ew_logic.cpp) -> изпълнение. Чужд M_ID не бива да превключва нищо.
#include "ew_logic.h"
#include "consumers.h"
#include "fz.h"
#include "fz_task.h"
#include "sim.h"
#include "sim_periph.h"

static EwConfig cfg;
static QueueHandle_t q;

static void one(const uint8_t *data, size_t size) {
  static bool once = [] {
    memset(&cfg, 0, sizeof(cfg));
    strcpy(cfg.id, "E010");
    cfg.consumers.count = 2;
    strcpy(cfg.consumers.id[0], "V01");
    cfg.consumers.pin[0] = 1;
    strcpy(cfg.consumers.id[1], "P01");
    cfg.consumers.pin[1] = 2;
    consumers_init(&cfg.consumers);
    q = xQueueCreate(EW_MSG_QUEUE_SIZE, sizeof(EwMsg));
    return true;
  }();
  (void)once;
  ew_reset(&cfg, q);
  sim::log_clear();
  Input in{data, size};
  for (int step = 0; step < 10 && in.n; step++) {
    uint8_t op = in.byte() % 3;
    if (op == 0) {
      ew_on_connection(in.byte() & 1, nullptr);
    } else {
      std::string body;
      if (op == 1) {
        std::vector<uint8_t> b = in.bytes(in.byte());
        body.assign(b.begin(), b.end());
      } else {                                                      // почти валидна команда с произволни стойности
        std::vector<uint8_t> a = in.bytes(in.byte() % 12), b = in.bytes(in.byte() % 12), c = in.bytes(in.byte() % 12);
        std::string mid = in.byte() % 2 ? "E010" : std::string(a.begin(), a.end());
        body = "{\"M_ID\":\"" + mid + "\",\"C_ID\":\"" + std::string(b.begin(), b.end()) + "\",\"com\":\"" + std::string(c.begin(), c.end()) + "\"}";
      }
      std::vector<char> exact(body.begin(), body.end());
      ew_on_message(in.byte() % 8 ? TOPIC_WIFI_COMMANDS : "other", exact.data(), exact.size(), nullptr);
    }
    EwMsg m;
    while (xQueueReceive(q, &m, 0) == pdTRUE) ew_handle(m);
    vTaskDelay(pdMS_TO_TICKS(5000));
    ew_tick();
  }
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  fzRun([=] { one(data, size); });
  return 0;
}

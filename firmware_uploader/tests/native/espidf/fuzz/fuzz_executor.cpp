// libFuzzer: приемането на executor-а (exec_radio.cpp: rxHandle) -> exec_cmd -> ACK, с произволен списък консуматори.
#include "exec_radio.cpp"        // за статичните rxHandle, drainAckIn, ackManager
#include "exec_cmd.h"
#include "consumers.h"
#include "fz.h"
#include "fz_task.h"
#include "sim.h"
#include "sim_periph.h"

static ExecConfig cfg;
static QueueHandle_t cmdQ, ackQ;

static void one(const uint8_t *data, size_t size) {
  static bool once = [] {
    cmdQ = xQueueCreate(8, sizeof(CommandPacket));
    ackQ = xQueueCreate(8, sizeof(AckReq));
    return true;
  }();
  (void)once;
  Input in{data, size};
  memset(&cfg, 0, sizeof(cfg));
  strcpy(cfg.id, "E007");
  memcpy(cfg.key, FZ_KEY, 16);
  cfg.hasKey = cfg.hasId = true;
  cfg.sf = 7;
  cfg.bwHz = 125000;
  cfg.consumers.count = in.byte() % (MAX_CONSUMERS + 1);
  for (int i = 0; i < cfg.consumers.count; i++) {
    std::vector<uint8_t> id = in.bytes(4);
    if (!id.empty()) memcpy(cfg.consumers.id[i], id.data(), id.size());
    cfg.consumers.pin[i] = in.byte();
  }
  consumers_init(&cfg.consumers);
  exec_radio_reset(&cfg, cmdQ, ackQ);
  exec_cmd_init(&cfg, cmdQ, ackQ, nullptr);
  CommandPacket p;
  AckReq r;
  while (xQueueReceive(cmdQ, &p, 0) == pdTRUE) {}
  while (xQueueReceive(ackQ, &r, 0) == pdTRUE) {}
  sim::log_clear();
  for (int step = 0; step < 14 && in.n; step++) {
    uint8_t op = in.byte() % 3;
    std::vector<uint8_t> frame;
    if (op == 0) {
      frame = in.bytes(in.byte());
    } else {
      static const uint8_t types[3] = {CRYPTO_TYPE_GW_CMD, CRYPTO_TYPE_STATE_REQ, CRYPTO_TYPE_STATE_RESP_ACK};
      uint8_t type = types[in.byte() % 3];
      size_t ptLen = type == CRYPTO_TYPE_GW_CMD ? (op == 1 ? 6 : in.byte() % 20) : 0;
      std::vector<uint8_t> w = fzSigned(in, type, "G001", ptLen);
      frame.assign({'E', '0', '0', '7', 0, 0});
      if (in.byte() % 8 == 0) frame[0] = in.byte();
      frame.insert(frame.end(), w.begin(), w.end());
    }
    if (!frame.empty()) {
      std::vector<uint8_t> exact(frame.begin(), frame.begin() + std::min<size_t>(frame.size(), EXEC_RX_BUF));   // като rxDrain
      rxHandle(exact.data(), (int32_t)frame.size());
    }
    while (xQueueReceive(cmdQ, &p, 0) == pdTRUE) exec_cmd_process(p);
    drainAckIn();
    vTaskDelay(pdMS_TO_TICKS(600));
    ackManager();
    s.txPending = false;                                           // слотът се освобождава (без радио)
  }
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  fzRun([=] { one(data, size); });
  return 0;
}

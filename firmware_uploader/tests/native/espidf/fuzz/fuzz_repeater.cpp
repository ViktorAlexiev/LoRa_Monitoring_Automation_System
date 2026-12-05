// libFuzzer: приемането на repeater-а (rep_radio.cpp: rxHandle). Препратеното е байт по байт полученото и не над лимита.
#include "rep_radio.cpp"
#include "fz.h"
#include "fz_task.h"
#include "sim.h"

static RepConfig cfg;
static QueueHandle_t fwdQ;
static SemaphoreHandle_t mx;

static void one(const uint8_t *data, size_t size) {
  static bool once = [] {
    fwdQ = xQueueCreate(FWD_QUEUE_SIZE, sizeof(FwdItem));
    mx = xSemaphoreCreateMutex();
    return true;
  }();
  (void)once;
  memset(&cfg, 0, sizeof(cfg));
  rep_radio_reset(&cfg, fwdQ, mx);
  FwdItem it;
  while (xQueueReceive(fwdQ, &it, 0) == pdTRUE) {}
  sim::log_clear();
  Input in{data, size};
  for (int step = 0; step < 24 && in.n; step++) {
    std::vector<uint8_t> frame = in.bytes(in.byte() % 90);
    std::vector<uint8_t> exact(frame.begin(), frame.begin() + std::min<size_t>(frame.size(), DEDUP_MAX_LEN));
    rxHandle(exact.data(), (int32_t)frame.size());
    while (xQueueReceive(fwdQ, &it, 0) == pdTRUE) {
      if (it.len > DEDUP_MAX_LEN || it.len != frame.size() || memcmp(it.buf, frame.data(), it.len) != 0) __builtin_trap();
    }
    rep_rx_log_flush();
  }
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  fzRun([=] { one(data, size); });
  return 0;
}

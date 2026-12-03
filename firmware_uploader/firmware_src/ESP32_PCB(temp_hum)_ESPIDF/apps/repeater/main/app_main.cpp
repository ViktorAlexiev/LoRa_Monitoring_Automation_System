/*
  repeater (ESP-IDF) - препраща uplink пакети (sensor, heartbeat-и) от RX честотата на TX честотата и праща свой
  heartbeat. Downlink (команди) не стига дотук: repeater-ът слуша на друга честота; филтърът е само по дължина.

  Задачи (не са закачени към ядро - няма Wi-Fi; радиото е под mutex, останалото е през опашка):
    rep_rx  (приоритет 6) - приема по DIO1, dedup, опашка
    rep_fwd (приоритет 5) - backoff, достъп до канала, предаване
  Радиото е едно: mutex между двете задачи. Heartbeat: esp_timer на ~5 минути.
  Енергия: автоматичен лек сън (виж power.h) - чипът спи, докато няма пакет или срок.
*/
#include "board_pins.h"
#include <inttypes.h>
#include "esp_log.h"
#include "agro_hal.h"
#include "board_power.h"
#include "power.h"
#include "rep_config.h"
#include "rep_radio.h"

static const char *TAG = "repeater";

static RepConfig s_cfg;

extern "C" void app_main(void) {
  board_power_init();                      // repeater: ключът на интерфейсите остава ИЗКЛЮЧЕН (нищо не е закачено)
  hal_nvs_init();
  rep_config_load(&s_cfg);
  if (!s_cfg.hasId || !s_cfg.hasKey) {
    ESP_LOGE(TAG, "няма id/ключ в NVS - не стартирам радиото");
    return;
  }

  // Ниска батерия: под BATT_CUTOFF_MV (до BATT_RESUME_MV) repeater-ът не стартира радиото, а заспива дълбоко
  if (s_cfg.hasBattery && board_battery_is_low(board_battery_mv())) {
    ESP_LOGW(TAG, "ниска батерия: дълбок сън за %" PRId32 " s", (int32_t)BATT_LOW_SLEEP_S);
    rep_radio_power_down(&s_cfg);          // след включване на захранването радиото е в standby (~0.6 mA)
    power_deep_sleep_us(BATT_LOW_SLEEP_US);
  }
  // Без task watchdog (за да не се буди чипът само за него): замълчал repeater се вижда от сървъра по липсващия heartbeat

  QueueHandle_t fwdQ = xQueueCreate(FWD_QUEUE_SIZE, sizeof(FwdItem));
  SemaphoreHandle_t mutex = xSemaphoreCreateMutex();
  if (fwdQ == nullptr || mutex == nullptr) hal_fatal_restart("няма памет за опашката/mutex-а");
  rep_radio_reset(&s_cfg, fwdQ, mutex);

  if (xTaskCreate(rep_rx_task, "rep_rx", 4096, nullptr, 6, nullptr) != pdPASS) {
    hal_fatal_restart("задачата rep_rx не се създаде");
  }
  if (xTaskCreate(rep_fwd_task, "rep_fwd", 4096, nullptr, 5, nullptr) != pdPASS) {
    hal_fatal_restart("задачата rep_fwd не се създаде");
  }

  power_enable_auto_light_sleep(LORA_DIO1);

  ESP_LOGI(TAG, "Repeater modul готов, M_ID=%s RX_freq=%" PRIu32 " TX_freq=%" PRIu32 " sf=%" PRIu32 " bw=%" PRIu32, s_cfg.id, (uint32_t)s_cfg.freqRxHz,
           (uint32_t)s_cfg.freqTxHz, (uint32_t)s_cfg.sf, (uint32_t)s_cfg.bwHz);
}

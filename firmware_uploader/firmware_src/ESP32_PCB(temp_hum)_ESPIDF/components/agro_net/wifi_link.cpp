#include "wifi_link.h"
#include <stdint.h>
#include <inttypes.h>

#include <atomic>
#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "agro_hal.h"

static const char *TAG = "wifi";

static std::atomic<bool> s_connected(false);
static std::atomic<uint32_t> s_downSinceMs(0);
static std::atomic<bool> s_isDown(true);
static WifiGotIpFn s_onGotIp = nullptr;
static void *s_ctx = nullptr;
static esp_timer_handle_t s_retryTimer = nullptr;
static esp_timer_handle_t s_superTimer = nullptr;
// Само от системната event задача (там идват и падането, и връщането на връзката), затова не са atomic
static uint32_t s_attempt = 0;      // колко поредни неуспешни опита има
static uint8_t s_lastReason = 0;    // причината, която вече е записана в лога

// 5, 10, 20, 40, 60, 60 ... s със случайно разместване до +-WIFI_BACKOFF_JITTER_PCT %
static uint32_t backoffMs(uint32_t attempt) {
  uint32_t base = WIFI_RECONNECT_MS;
  for (uint32_t i = 0; i < attempt && base < WIFI_RECONNECT_MAX_MS; i++) base *= 2;
  if (base > WIFI_RECONNECT_MAX_MS) base = WIFI_RECONNECT_MAX_MS;
  uint32_t d = base / UINT32_C(100) * WIFI_BACKOFF_JITTER_PCT;
  return hal_random_range(base - d, base + d + 1);
}

// Кодовете на причината са на ESP-IDF (wifi_err_reason_t); тук само най-честите, за да е ясно защо не се свързва
static const char *reasonName(uint8_t r) {
  switch (r) {
    case 2: return "изтекла автентикация";                    // AUTH_EXPIRE
    case 15: return "грешна парола (handshake)";              // 4WAY_HANDSHAKE_TIMEOUT
    case 200: return "точката не се чува (beacon timeout)";   // BEACON_TIMEOUT
    case 201: return "няма такава мрежа";                     // NO_AP_FOUND
    case 202: return "неуспешна автентикация (парола?)";      // AUTH_FAIL
    case 203: return "неуспешно асоцииране";                  // ASSOC_FAIL
    case 204: return "handshake таймаут";                     // HANDSHAKE_TIMEOUT
    case 205: return "неуспешна връзка";                      // CONNECTION_FAIL
    default: return "друга";
  }
}

static void retryCb(void *) {
  esp_wifi_connect();
}

static void superCb(void *) {
  if (s_connected.load()) return;
  if ((uint32_t)(hal_millis() - s_downSinceMs.load()) >= WIFI_RESTART_MS) {
    ESP_LOGE(TAG, "няма Wi-Fi 2 мин - РЕСТАРТ");
    hal_restart();
  }
}

static void eventHandler(void *, esp_event_base_t base, int32_t id, void *data) {
  if (base == WIFI_EVENT) {
    if (id == WIFI_EVENT_STA_START) {
      esp_wifi_connect();
    } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
      s_connected.store(false);
      uint8_t reason = data ? ((const wifi_event_sta_disconnected_t *)data)->reason : 0;
      uint32_t waitMs = backoffMs(s_attempt);
      if (s_attempt < UINT32_C(255)) s_attempt++;
      bool first = !s_isDown.exchange(true);
      if (first) s_downSinceMs.store(hal_millis());
      // един запис при падането и при промяна на причината (не при всеки опит: няма наводняване на лога)
      if (first || reason != s_lastReason) {
        s_lastReason = reason;
        ESP_LOGW(TAG, "изгубена връзка (причина %" PRIu32 ": %s), следващ опит след %" PRIu32 " ms", (uint32_t)reason, reasonName(reason), waitMs);
      }
      esp_timer_stop(s_retryTimer);                       // игнорира се грешката (не е стартиран)
      esp_timer_start_once(s_retryTimer, (uint64_t)waitMs * UINT64_C(1000));
    }
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    s_connected.store(true);
    s_isDown.store(false);
    s_attempt = 0;                                        // следващото падане пак започва от 5 s
    s_lastReason = 0;
    ESP_LOGI(TAG, "свързан, има IP");
    if (s_onGotIp) s_onGotIp(s_ctx);
  }
}

bool wifi_link_start(const char *ssid, const char *password, WifiGotIpFn onGotIp, void *ctx) {
  s_connected.store(false);
  s_retryTimer = nullptr;
  s_superTimer = nullptr;
  s_onGotIp = onGotIp;
  s_ctx = ctx;
  s_downSinceMs.store(hal_millis());
  s_isDown.store(true);
  s_attempt = 0;
  s_lastReason = 0;

  esp_timer_create_args_t ra = {};
  ra.callback = retryCb;
  ra.name = "wifi_retry";
  esp_timer_create_args_t sa = {};
  sa.callback = superCb;
  sa.name = "wifi_super";
  if (esp_timer_create(&ra, &s_retryTimer) != ESP_OK) return false;
  if (esp_timer_create(&sa, &s_superTimer) != ESP_OK) return false;

  if (esp_netif_init() != ESP_OK) return false;
  esp_err_t e = esp_event_loop_create_default();
  if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) return false;   // INVALID_STATE = цикълът вече съществува
  if (esp_netif_create_default_wifi_sta() == nullptr) return false;

  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  if (esp_wifi_init(&cfg) != ESP_OK) return false;
  if (esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &eventHandler, NULL) != ESP_OK) return false;
  if (esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &eventHandler, NULL) != ESP_OK) return false;

  wifi_config_t wc;
  memset(&wc, 0, sizeof(wc));
  strncpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid) - 1);
  strncpy((char *)wc.sta.password, password, sizeof(wc.sta.password) - 1);
  if (esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK) return false;
  if (esp_wifi_set_config(WIFI_IF_STA, &wc) != ESP_OK) return false;
  if (esp_wifi_start() != ESP_OK) return false;
  if (esp_wifi_set_ps(WIFI_PS_NONE) != ESP_OK) ESP_LOGW(TAG, "енергоспестяването на Wi-Fi не се изключи");

  // без този таймер няма 2-минутен рестарт при липса на мрежа - затова неуспехът е грешка на старта
  return esp_timer_start_periodic(s_superTimer, UINT64_C(1000000)) == ESP_OK;
}

bool wifi_link_connected(void) { return s_connected.load(); }

uint32_t wifi_link_down_ms(void) {
  if (s_connected.load()) return 0;
  return (uint32_t)(hal_millis() - s_downSinceMs.load());
}

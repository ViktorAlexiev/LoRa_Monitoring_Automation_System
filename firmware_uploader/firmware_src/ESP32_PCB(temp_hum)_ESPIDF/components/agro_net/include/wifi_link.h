/*
  wifi_link.h - Wi-Fi станция (esp_wifi + esp_netif + esp_event), със събитийно (не опресняващо) управление.

  * Свързва се при старт; при загуба на връзка опитва отново с нарастваща пауза (backoff): 5, 10, 20, 40, 60 s и така нататък
    до 60 s, със случайно разместване до +-25% (след спиране на тока цялата ферма не се връзва едновременно).
    След успешна връзка паузата пак е 5 s. Причината за всяко падане се записва в лога (веднъж и при промяна).
  * Ако няма връзка WIFI_RESTART_MS (2 мин) - рестартира прошивката (както в Arduino версията).
  * Изключен е режимът за пестене на ток (WIFI_PS_NONE): gateway и Wi-Fi executor са постоянно захранени
    и командите не бива да чакат DTIM интервал.
*/
#ifndef WIFI_LINK_H
#define WIFI_LINK_H

#include <stdint.h>
#include <stdbool.h>

#define WIFI_RECONNECT_MS      UINT32_C(5000)    // първата пауза преди повторен опит
#define WIFI_RECONNECT_MAX_MS  UINT32_C(60000)   // най-дългата основна пауза (след нея разместването е до +-25%)
#define WIFI_BACKOFF_JITTER_PCT UINT32_C(25)
#define WIFI_RESTART_MS     (UINT32_C(2) * UINT32_C(60) * UINT32_C(1000))

typedef void (*WifiGotIpFn)(void *ctx);   // вика се от системната event задача при всяко получаване на IP

bool wifi_link_start(const char *ssid, const char *password, WifiGotIpFn onGotIp, void *ctx);
bool wifi_link_connected(void);
// Колко ms няма връзка (0 ако е свързан). Отброява от старта, ако никога не е успял да се свърже.
uint32_t wifi_link_down_ms(void);

#endif

// Wokwi custom chip: SHT31 по I2C (само еднократното измерване, което фърмуерът ползва). attrs: temp, humidity.
// Състоянието е в отделна структура за всеки екземпляр: два датчика в една диаграма не бива да си делят променливите.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "wokwi-api.h"

struct Sht {
  uint32_t attrT, attrH, isSht21;
  uint8_t cmd[2], reply[6];
  int cmdLen, replyPos;
};

static uint8_t crc8(const uint8_t *d, int n) {
  uint8_t c = 0xFF;
  for (int i = 0; i < n; i++) {
    c ^= d[i];
    for (int b = 0; b < 8; b++) c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x31) : (uint8_t)(c << 1);
  }
  return c;
}

static bool onConnect(void *u, uint32_t, bool read) {
  Sht *s = (Sht *)u;
  if (read) s->replyPos = 0; else s->cmdLen = 0;
  return true;
}
static bool onWrite(void *u, uint8_t b) {
  Sht *s = (Sht *)u;
  if (s->isSht21) {                                         // SHT21: 0xF3 температура, 0xF5 влажност (no-hold)
    float t = attr_read_float(s->attrT), h = attr_read_float(s->attrH);
    uint16_t raw = b == 0xF3 ? (uint16_t)((t + 46.85f) / 175.72f * 65536.0f + 2) : (uint16_t)((h + 6.0f) / 125.0f * 65536.0f + 2);
    raw &= 0xFFFC;
    s->reply[0] = (uint8_t)(raw >> 8); s->reply[1] = (uint8_t)raw;
    uint8_t c = 0;
    for (int i = 0; i < 2; i++) { c ^= s->reply[i]; for (int k = 0; k < 8; k++) c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x31) : (uint8_t)(c << 1); }
    s->reply[2] = c;
    return true;
  }
  if (s->cmdLen < 2) s->cmd[s->cmdLen++] = b;
  if (s->cmdLen == 2 && s->cmd[0] == 0x24) {                 // еднократно измерване, без clock stretching
    float t = attr_read_float(s->attrT), h = attr_read_float(s->attrH);
    uint16_t rt = (uint16_t)((t + 45.0f) / 175.0f * 65535.0f + 0.5f);
    uint16_t rh = (uint16_t)(h / 100.0f * 65535.0f + 0.5f);
    s->reply[0] = (uint8_t)(rt >> 8); s->reply[1] = (uint8_t)rt; s->reply[2] = crc8(s->reply, 2);
    s->reply[3] = (uint8_t)(rh >> 8); s->reply[4] = (uint8_t)rh; s->reply[5] = crc8(s->reply + 3, 2);
  }
  return true;
}
static uint8_t onRead(void *u) {
  Sht *s = (Sht *)u;
  return s->replyPos < 6 ? s->reply[s->replyPos++] : 0xFF;
}
static void onDisconnect(void *) {}

extern "C" void chip_init(void) {
  Sht *s = (Sht *)calloc(1, sizeof(Sht));
  pin_init("VCC", INPUT);
  pin_init("GND", INPUT);
  s->attrT = attr_init_float("temp", 20.0f);
  s->attrH = attr_init_float("humidity", 40.0f);
  i2c_config_t c;
  memset(&c, 0, sizeof(c));
  c.user_data = s;
  s->isSht21 = attr_read(attr_init("sht21", 0));
  c.address = s->isSht21 ? 0x40 : 0x44;
  c.scl = pin_init("SCL", INPUT_PULLUP);
  c.sda = pin_init("SDA", INPUT_PULLUP);
  c.connect = onConnect;
  c.read = onRead;
  c.write = onWrite;
  c.disconnect = onDisconnect;
  i2c_init(&c);
}

// Тества РЕАЛНИЯ firmware_src/sensor/sensors_io.cpp - конкретно поправките от тази
// сесия: разделеното MSB/LSB четене (без зависимост от реда на оценка) и добавената
// диапазонна проверка (-40..85°C, 0..100% RH) за SHT21. Мокнатите Wire/Adafruit_SHT31
// позволяват пълен round-trip през реалната sensors_read().
#include "test_framework.h"
#include "sensors_io.h"
#include "Wire.h"
#include <cmath>

// Sensirion CRC-8 (полином 0x31, начална стойност 0x00 за SHT21) - същият като в sensors_io.cpp, който вече го проверява.
static uint8_t sht21Crc(uint8_t msb, uint8_t lsb) {
  uint8_t crc = 0x00;
  const uint8_t d[2] = {msb, lsb};
  for (uint8_t i = 0; i < 2; i++) {
    crc ^= d[i];
    for (uint8_t b = 0; b < 8; b++) crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
  }
  return crc;
}

// Изгражда 3-байтов I2C отговор [MSB][LSB][CRC] с ВАЛИДЕН CRC (sht21_read() го проверява и отхвърля грешния).
static std::vector<uint8_t> sht21Response(uint16_t rawBeforeMask) {
  uint8_t msb = (uint8_t)(rawBeforeMask >> 8), lsb = (uint8_t)(rawBeforeMask & 0xFF);
  return { msb, lsb, sht21Crc(msb, lsb) };
}

// Почвеният SHT31 вече се чете през Wire (суров I2C, както в ESP-IDF прошивката) и е ПЪРВИЯТ в sensors_read():
// първо в опашката на мока е неговият валиден 6-байтов отговор (22 C, 60 %), после - въздушният SHT21.
static uint8_t sht31Crc(uint8_t a, uint8_t b) {
  uint8_t crc = 0xFF;                                // SHT31: начална стойност 0xFF, полином 0x31
  const uint8_t d[2] = {a, b};
  for (uint8_t i = 0; i < 2; i++) {
    crc ^= d[i];
    for (uint8_t k = 0; k < 8; k++) crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
  }
  return crc;
}
static void queueSoil() {
  uint16_t rt = (uint16_t)((22.0f + 45.0f) / 175.0f * 65535.0f);
  uint16_t rh = (uint16_t)(60.0f / 100.0f * 65535.0f);
  uint8_t t0 = (uint8_t)(rt >> 8), t1 = (uint8_t)(rt & 0xFF), h0 = (uint8_t)(rh >> 8), h1 = (uint8_t)(rh & 0xFF);
  Wire.queueEndTransmissionResult(0);
  Wire.queueResponse({t0, t1, sht31Crc(t0, t1), h0, h1, sht31Crc(h0, h1)});
}

// Обратна формула: за да получим желана температура T, каква "raw" стойност
// трябва да подадем? (по същата формула, каквато е в production кода)
static uint16_t rawForTemp(float T) {
  float frac = (T + 46.85f) / 175.72f;
  return (uint16_t)(frac * 65536.0f) & 0xFFFC;
}
static uint16_t rawForHumidity(float RH) {
  float frac = (RH + 6.0f) / 125.0f;
  return (uint16_t)(frac * 65536.0f) & 0xFFFC;
}

TEST(normal_reading_within_range_succeeds) {
  Wire.reset();
  queueSoil();
  // SHT31 (почва) е първият отговор в опашката (queueSoil, 22 C / 60 %); тук се проверява SHT21 (въздух).

  // Температура ~23.5°C, валидна
  uint16_t rawT = rawForTemp(23.5f);
  Wire.queueEndTransmissionResult(0);
  Wire.queueResponse(sht21Response(rawT));
  // Влажност ~55%, валидна
  uint16_t rawH = rawForHumidity(55.0f);
  Wire.queueEndTransmissionResult(0);
  Wire.queueResponse(sht21Response(rawH));

  float s_t, s_h, a_t, a_h;
  sensors_read(s_t, s_h, a_t, a_h);

  ASSERT_TRUE(fabs(a_t - 23.5f) < 0.05f);
  ASSERT_TRUE(fabs(a_h - 55.0f) < 0.05f);
}

TEST(end_transmission_failure_yields_sentinel_255) {
  Wire.reset();
  queueSoil();
  Wire.queueEndTransmissionResult(1); // != 0 = грешка -> sht21_read връща false веднага
  Wire.queueResponse({});             // temp транзакцията никога не стига до read()
  Wire.queueEndTransmissionResult(1);
  Wire.queueResponse({});

  float s_t, s_h, a_t, a_h;
  sensors_read(s_t, s_h, a_t, a_h);

  ASSERT_TRUE(fabs(a_t - 255.0f) < 0.001f);
  ASSERT_TRUE(fabs(a_h - 255.0f) < 0.001f);
}

TEST(insufficient_bytes_available_yields_sentinel_255) {
  Wire.reset();
  queueSoil();
  Wire.queueEndTransmissionResult(0);
  Wire.queueResponse({0x12}); // само 1 байт вместо 3 - available()<3 -> false
  Wire.queueEndTransmissionResult(0);
  Wire.queueResponse({0x34});

  float s_t, s_h, a_t, a_h;
  sensors_read(s_t, s_h, a_t, a_h);

  ASSERT_TRUE(fabs(a_t - 255.0f) < 0.001f);
  ASSERT_TRUE(fabs(a_h - 255.0f) < 0.001f);
}

TEST(out_of_range_temperature_rejected_as_sentinel) {
  Wire.reset();
  queueSoil();
  // конструираме raw, който по формулата дава температура далеч извън -40..85°C
  // (напр. raw=0xFFFC -> T = -46.85 + 175.72*(65532/65536) ≈ 128.85°C - невъзможно физически)
  Wire.queueEndTransmissionResult(0);
  Wire.queueResponse(sht21Response(0xFFFC));
  Wire.queueEndTransmissionResult(0);
  Wire.queueResponse(sht21Response(rawForHumidity(50.0f))); // валидна влажност, за контраст

  float s_t, s_h, a_t, a_h;
  sensors_read(s_t, s_h, a_t, a_h);

  ASSERT_TRUE(fabs(a_t - 255.0f) < 0.001f);   // температурата е отхвърлена
  ASSERT_TRUE(fabs(a_h - 50.0f) < 0.05f);     // влажността остава валидна (независима проверка)
}

TEST(out_of_range_humidity_rejected_as_sentinel) {
  Wire.reset();
  queueSoil();
  Wire.queueEndTransmissionResult(0);
  Wire.queueResponse(sht21Response(rawForTemp(20.0f))); // валидна температура
  Wire.queueEndTransmissionResult(0);
  // raw=0xFFFC за влажност -> RH = -6 + 125*(65532/65536) ≈ 118.99% - невъзможно физически
  Wire.queueResponse(sht21Response(0xFFFC));

  float s_t, s_h, a_t, a_h;
  sensors_read(s_t, s_h, a_t, a_h);

  ASSERT_TRUE(fabs(a_t - 20.0f) < 0.05f);
  ASSERT_TRUE(fabs(a_h - 255.0f) < 0.001f);
}

TEST(msb_lsb_order_matters_asymmetric_raw_decoded_correctly) {
  // Конкретен regression тест за самата поправка: raw стойност, при която
  // разменени MSB/LSB би дала СЪВСЕМ различна (и невалидна) температура -
  // ако кодът някога регресира към недефинирания ред на Wire.read() извиквания
  // и компилаторът реши да ги размени, този тест би хванал грешния резултат.
  Wire.reset();
  queueSoil();
  // Избираме temp=10.0°C (валидна, в средата на диапазона), но с asymметрични MSB/LSB байтове
  uint16_t rawT = rawForTemp(10.0f);
  uint8_t msb = (uint8_t)(rawT >> 8);
  uint8_t lsb = (uint8_t)(rawT & 0xFF);
  ASSERT_TRUE(msb != lsb); // тестът има смисъл само ако MSB и LSB реално се различават

  Wire.queueEndTransmissionResult(0);
  Wire.queueResponse({msb, lsb, sht21Crc(msb, lsb)});
  Wire.queueEndTransmissionResult(0);
  Wire.queueResponse(sht21Response(rawForHumidity(40.0f)));

  float s_t, s_h, a_t, a_h;
  sensors_read(s_t, s_h, a_t, a_h);

  ASSERT_TRUE(fabs(a_t - 10.0f) < 0.05f); // потвърждава MSB е бил третиран като старша половина
}

TEST(wrong_crc_on_sht21_is_rejected_as_sentinel_but_the_other_reading_survives) {
  Wire.reset();
  queueSoil();
  std::vector<uint8_t> badT = sht21Response(rawForTemp(23.5f));
  badT[2] ^= 0x01;                                  // повреден CRC на температурата
  Wire.queueEndTransmissionResult(0);
  Wire.queueResponse(badT);
  Wire.queueEndTransmissionResult(0);
  Wire.queueResponse(sht21Response(rawForHumidity(55.0f)));

  float s_t, s_h, a_t, a_h;
  sensors_read(s_t, s_h, a_t, a_h);

  ASSERT_TRUE(fabs(a_t - 255.0f) < 0.001f);         // грешният кадър не се приема
  ASSERT_TRUE(fabs(a_h - 55.0f) < 0.05f);           // влажността е отделна транзакция и остава
}

int main() {
  return runAllTests();
}

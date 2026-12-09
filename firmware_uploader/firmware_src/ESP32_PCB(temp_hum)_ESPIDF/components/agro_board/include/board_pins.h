#ifndef BOARD_PINS_H
#define BOARD_PINS_H


#include <stdint.h>
/*
  board_pins.h - ПИНОВЕ НА ESP32-S3 ПЛАТКАТА (един файл за всички приложения - в ESP-IDF
  компонентите се споделят, няма нужда от копия във всяка папка).

  Пиновете са по схемата на платката (ESP32-S3-WROOM-1). При друга платка се сменят само тук;
  всички приложения ги ползват оттук. SPI шината (11/12/13) е обща с конекторите J207-J210.

  Радио: SX1262 по SPI (библиотеката RadioLib, виж agro_radio).
*/
// Логовете са по USB, UART0 (43/44) е на J215; SPI CS (14, 47, 48, 35), UART1 (6/7, J216) и G1..G8 не се ползват пряко от фърмуера.

#include "driver/spi_master.h"

// ---------- LoRa радио SX1262 (SPI) ----------
// Модул U205: Ai-Thinker Ra-01S (LCSC C55652138, SX1262, 410-525 MHz, IPEX). Настройките по-долу са по схемата
// в datasheet V1.1.2: кварц (не TCXO), DIO2 управлява RF превключвателя вътре в модула, DC-DC бобина има.
#define LORA_SPI_HOST   SPI2_HOST
#define LORA_SPI_HZ     8000000            // datasheet на Ra-01S: до 10 MHz
#define LORA_SCK        12
#define LORA_MISO       13
#define LORA_MOSI       11
#define LORA_NSS        38                 // chip select (RadioLib го управлява като GPIO)
#define LORA_RST        39
#define LORA_BUSY       40                 // BUSY: SX126x е заето, докато е високо
#define LORA_DIO1       21                  // IRQ (RxDone...): ниво HIGH; събужда от лек сън (executor/repeater)

// RF превключвател на модула: или DIO2 на чипа го управлява (по подразбиране на RadioLib), или MCU пинове RXEN/TXEN
// (-1 = няма такъв пин). При Ra-01S изводите TXEN/RXEN/DIO2 остават несвързани.
#define LORA_DIO2_AS_RF_SWITCH  1
#define LORA_RXEN       (-1)
#define LORA_TXEN       (-1)

// Захранване на осцилатора: напрежение на TCXO през DIO3 (1.6, 1.7, 1.8, 2.2, 2.4, 2.7, 3.0 или 3.3 V) или 0 за модул с
// кварц (XTAL). Грешна стойност: RadioLib връща -706/-707 (модул с кварц и зададен TCXO сам се поправя при begin).
#define LORA_TCXO_VOLTAGE       0.0f    // Ra-01S: кварц
#define LORA_REGULATOR_LDO_ONLY 0          // 1 = само LDO (без DC-DC); по подразбиране DC-DC (по-малък ток)

// Изходна мощност: SX1262 поддържа -9..+22 dBm. Горната граница е на МОДУЛА (22 за Ra-01S;
// модулът не може повече от чипа) - никоя настройка не може да я надвиши. Работната мощност е настройка "txp" в конфигурацията.
#define LORA_TX_POWER_MIN_DBM   (-9)
#define LORA_TX_POWER_MAX_DBM   22
// РЕГУЛАТОРЕН таван за 433.05-434.79 MHz: 10 mW ERP (запис 44b в техническото приложение на решение 2006/771/EC) = 10 dBm ERP
// = ~12.15 dBm EIRP. Антената TX433-FPC-3208 е 2 dBi: 12.15 - 2 = 10.15 dBm на изхода на радиото. При друга антена нейното
// усилване се изважда от 12.15. Никоя настройка не може да надвиши тавана. (Duty cycle 10% тук не се налага - виж бележките.)
#define LORA_TX_POWER_REG_MAX_DBM   10
#define LORA_TX_POWER_LIMIT_DBM  ((LORA_TX_POWER_MAX_DBM) < (LORA_TX_POWER_REG_MAX_DBM) ? (LORA_TX_POWER_MAX_DBM) : (LORA_TX_POWER_REG_MAX_DBM))
// Ограничение по тока (OCP). Библиотеката го оставя на 60 mA, което е малко за мощност над около +14 dBm на SX1262
// (PA тегли ~120 mA при +22 dBm); Semtech по подразбиране задава 140 mA за SX1262.
#define LORA_CURRENT_LIMIT_MA   140.0f

// ---------- I2C сензори (само sensor): два SHT31, всеки на СОБСТВЕНА шина ----------
// ESP32-S3 има два I2C контролера (порт 0 и 1), затова и двата сензора могат да са на един и същ адрес (0x44).
// Мултиплексор (напр. TCA9548A) - по-късно: тогава двата канала са на една шина и таблицата в sensors_io.cpp се променя.
#define I2C_SOIL_PORT   0      // почвен сензор (J203, J204)
#define I2C_SOIL_SDA    15
#define I2C_SOIL_SCL    16
#define SHT31_SOIL_ADDR 0x44
#define I2C_AIR_PORT    1      // въздушен сензор (J205, J206)
#define I2C_AIR_SDA     17
#define I2C_AIR_SCL     18
#define SHT31_AIR_ADDR  0x44
#define I2C_HZ          100000

// ---------- Батерия и ключове за захранване (Q203: делител, Q202: сензори) ----------
// Литиева батерия (макс. 4.2 V) през делител 1:1 към вход на АЦП. Делителят и интерфейсите (сензори, консуматори) се
// захранват през load switch (HIGH = включен) - виж board_power.h за политиката по устройство.
#define BATT_ADC_GPIO          10      // вход на АЦП: ADC1 (GPIO1..10 на ESP32-S3; ADC2 пречи на Wi-Fi). Канал се извежда от пина
#define BATT_DIV_EN_GPIO       8      // load switch на ДЕЛИТЕЛЯ за батерията (включен само докато трае измерването)
#define IFACE_PWR_EN_GPIO      9     // load switch на ИНТЕРФЕЙСИТЕ (сензори, консуматори)
#define BATT_DIV_RATIO_NUM     2      // делител 1:1: Vбат = 2 x Vвход (при други резистори: (R1+R2)/R2 като дроб)
#define BATT_DIV_RATIO_DEN     1
#define BATT_SETTLE_MS         20     // колко се изчаква след включване на делителя (RC на делителя + кондензатора на входа)

// Защита на батерията (само при опция "има батерия"): под BATT_CUTOFF_MV устройството спира да работи (дълбок сън);
// продължава при BATT_RESUME_MV (хистерезис 0.1 V: ~5-10% -> ~10-15% капацитет на литиева клетка). Мери се в покой.
#define BATT_CUTOFF_MV         3400
#define BATT_RESUME_MV         3500
#define BATT_LOW_SLEEP_S       600    // дълбок сън между проверките при ниска батерия (10 минути)
#define BATT_LOW_SLEEP_US      ((uint64_t)BATT_LOW_SLEEP_S * UINT64_C(1000000))

// GPIO, които може да се зададат за консуматор (реле): САМО изходите G1..G8 на платката (J211-J214, J217-J220).
// Всичко друго (радио, I2C, SPI CS, UART, захранване, USB, strapping, flash) се отхвърля. Същият списък е и в
// uploader-а (validation.py, ESP32_RELAY_PINS) - при промяна на платката се сменят и двата.
static inline bool board_gpio_usable(int32_t pin) {
  return pin == 1 || pin == 2 || pin == 4 || pin == 5       // G1..G4
      || pin == 41 || pin == 42 || pin == 36 || pin == 37;  // G5..G8
}

#endif

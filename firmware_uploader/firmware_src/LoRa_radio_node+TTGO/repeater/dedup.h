#ifndef DEDUP_H
#define DEDUP_H

#include <Arduino.h>

// Пази само суровите байтове на получената структура (без rssi/ts/маркер) - ring buffer,
// без timestamp: най-старият запис просто се презаписва при нов (имплицитно изтичане).
#define DEDUP_BUFFER_SIZE  6
#define DEDUP_MAX_LEN      64   // най-дългият пакет в протокола (state response с 10 консуматора), както в ESP-IDF repeater-а. По-дълъг се изхвърля.

bool dedupSeen(const uint8_t *data, uint8_t len);
void dedupAdd(const uint8_t *data, uint8_t len);

#endif

// libFuzzer: разбор на радио пакети (cryptoParseWirePacket) с произволни байтове + кръгов обход (построи -> разбери).
// Цели: никакво четене/писане извън буфера (ASan), никакво недефинирано поведение (UBSan), и верният пакет винаги се приема.
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "crypto_common.h"

static const uint8_t KEY[16] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
static const uint8_t SENDER[6] = {'S', '0', '0', '1', 0, 0};

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size > 255) size = 255;                                   // дължината на пакета е uint8_t
  uint8_t sender[6], pt[CRYPTO_MAX_PT], len = 0;                // буферът е точно CRYPTO_MAX_PT: ASan хваща всяко препълване
  for (uint8_t type = 0; type <= 10; type++) cryptoParseWirePacket(data, (uint8_t)size, KEY, type, sender, pt, &len);

  if (size <= CRYPTO_MAX_PT) {                                  // кръгов обход: данните са plaintext
    uint8_t wire[CRYPTO_OVERHEAD + CRYPTO_MAX_PT];
    uint8_t n = cryptoBuildWirePacket(wire, KEY, CRYPTO_TYPE_SENSOR, SENDER, 7, data, (uint8_t)size);
    if (n != size + CRYPTO_OVERHEAD) __builtin_trap();
    uint8_t outLen = 0;
    if (!cryptoParseWirePacket(wire, n, KEY, CRYPTO_TYPE_SENSOR, sender, pt, &outLen)) __builtin_trap();
    if (outLen != size || (size && memcmp(pt, data, size) != 0)) __builtin_trap();
    if (n > 0) {                                                // всеки променен бит трябва да се отхвърли (MAC)
      uint8_t bad[CRYPTO_OVERHEAD + CRYPTO_MAX_PT];
      memcpy(bad, wire, n);
      bad[size % n] ^= 0x01;
      if (cryptoParseWirePacket(bad, n, KEY, CRYPTO_TYPE_SENSOR, sender, pt, &outLen)) __builtin_trap();
    }
  }
  return 0;
}

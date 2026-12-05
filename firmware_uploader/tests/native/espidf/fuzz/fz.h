// Общи помощници за харнесите на приложенията: четене на входа на порции и подписани пакети.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <vector>

#include "crypto_common.h"

static const uint8_t FZ_KEY[16] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};

struct Input {
  const uint8_t *p;
  size_t n;
  uint8_t byte() { if (!n) return 0; n--; return *p++; }
  std::vector<uint8_t> bytes(size_t k) {
    std::vector<uint8_t> v;
    while (v.size() < k && n) v.push_back(byte());
    return v;
  }
};

// [wire: подател + шифровани данни + брояч + подпис] с верен ключ; plaintext от входа
static inline std::vector<uint8_t> fzSigned(Input &in, uint8_t type, const char *sender, size_t ptLen) {
  uint8_t id[6] = {0};
  memcpy(id, sender, strnlen(sender, 6));
  std::vector<uint8_t> pt = in.bytes(ptLen);
  std::vector<uint8_t> w(CRYPTO_OVERHEAD + CRYPTO_MAX_PT);
  uint8_t n = cryptoBuildWirePacket(w.data(), FZ_KEY, type, id, (uint32_t)in.byte() + 1, pt.empty() ? (const uint8_t *)"" : pt.data(), (uint8_t)pt.size());
  w.resize(n);
  return w;
}

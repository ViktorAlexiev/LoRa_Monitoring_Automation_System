// libFuzzer: редът с настройки от USB (cfg_apply_line + CfgLineBuffer). Инварианти:
//  - никакво препълване/недефинирано поведение (ASan/UBSan);
//  - NACK не записва нищо в NVS (всичко или нищо);
//  - причината винаги е в границите на буфера.
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <string>

#include "cfg_parse.h"
#include "sim.h"
#include "sim_periph.h"

static void applyAndCheck(const std::string &line) {
  CfgReply r;
  r.ack = false;
  r.reason[0] = 0;
  int before = sim::nvs.totalWrites;
  cfg_apply_line(line.c_str(), &r);
  if (!r.ack && sim::nvs.totalWrites != before) __builtin_trap();
  if (memchr(r.reason, 0, sizeof(r.reason)) == nullptr) __builtin_trap();
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  sim::nvs.clear();
  sim::log_clear();
  std::string s((const char *)data, size);
  for (char &c : s) if (c == 0) c = ' ';                        // API-то е с C низове
  applyAndCheck(s);
  applyAndCheck("CFG:" + s);

  static CfgLineBuffer b;                                       // и през буфера на серийния порт
  for (size_t i = 0; i < size; i++) if (b.feed(data[i])) applyAndCheck(b.line());
  if (b.feed('\n')) applyAndCheck(b.line());
  return 0;
}

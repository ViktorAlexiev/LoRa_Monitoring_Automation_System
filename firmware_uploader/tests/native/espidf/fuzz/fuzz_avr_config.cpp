// libFuzzer: ръчно писаният разбор на настройките в config_avr.ino (handleConfigLine). ASan/UBSan.
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <EEPROM.h>

void handleConfigLine(char *json);

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  static bool once = (freopen("/dev/null", "w", stdout) != nullptr);        // Serial пише в stdout
  (void)once;
  if (size > 395) size = 395;                                                // LINE_BUF_SIZE без "CFG:" и нулата
  char *line = new char[size + 1];                                           // точен размер: ASan хваща четене отвъд
  memcpy(line, data, size);
  line[size] = 0;
  memset(eepromBackingStore, 0xFF, EEPROM_TEST_SIZE);
  handleConfigLine(line);
  if (eepromBackingStore[6] != 0xFF && eepromBackingStore[6] > 10) __builtin_trap();   // брой консуматори
  delete[] line;
  return 0;
}

// Заместител на LoRa.h - САМО за проверка на синтаксис/типове (-fsyntax-only) на радио-ниво
// файловете, които не могат да се изпълняват нативно. readRegister/writeRegister са public,
// както изисква патчнатата библиотека (виж cad.h).
#ifndef FAKE_LORA_H
#define FAKE_LORA_H
#include <cstdint>
#include <cstddef>
class LoRaClass {
public:
  void setPins(int, int, int) {}
  int  begin(long) { return 1; }
  void end() {}
  int  beginPacket(int = 0) { return 1; }
  int  endPacket(bool = false) { return 1; }
  // пакет, "пристигнал" в радиото: тестът го слага с inject(), parsePacket() го дава веднъж
  uint8_t rxData[256] = {0};
  int rxPending = 0, rxLeft = 0, rxPos = 0;
  void inject(const uint8_t *d, int n) { for (int i = 0; i < n; i++) rxData[i] = d[i]; rxPending = n; }
  int  parsePacket(int = 0) { int n = rxPending; rxPending = 0; if (n) { rxLeft = n; rxPos = 0; } return n; }
  int  packetRssi() { return 0; }
  float packetSnr() { return 0; }
  size_t write(uint8_t) { return 1; }
  size_t write(const uint8_t*, size_t n) { return n; }
  int  available() { return rxLeft; }
  int  read() { if (rxLeft <= 0) return -1; rxLeft--; return rxData[rxPos++]; }
  size_t readBytes(uint8_t *b, size_t n) { size_t i = 0; while (i < n && rxLeft > 0) b[i++] = (uint8_t)read(); return i; }
  void receive(int = 0) {}
  void idle() {}
  void sleep() {}
  void setTxPower(int, int = 1) {}
  void setFrequency(long) {}
  void setSpreadingFactor(int) {}
  void setSignalBandwidth(long) {}
  void setCodingRate4(int) {}
  void setPreambleLength(long) {}
  void setSyncWord(int) {}
  void enableCrc() {}
  uint8_t readRegister(uint8_t) { return 0; }
  void writeRegister(uint8_t, uint8_t) {}
};
extern LoRaClass LoRa;
#endif

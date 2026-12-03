// Wokwi custom chip: SX1262 по SPI + "виртуален gateway" от другата страна на ефира.
//
// Wokwi симулира само един микроконтролер, затова другата страна на радиото живее тук: чипът приема пакетите на
// executor-а, проверява подписа им (AES-CMAC със същия мрежов ключ) и сам праща ACK-ове и команди.
// Моделът на регистрите следва tests/native/espidf/fake_idf/sim_periph.cpp. Радиото тук е НАШ модел, не Semtech чип:
// няма затихване, шум и колизии, а CAD винаги отчита свободен канал.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wokwi-api.h"
#include "aes128.h"

// ======================================================================= модел на чипа
enum Mode { SLEEP, STBY_RC, STBY_XOSC, FS, RX, TX, CAD };
enum : uint16_t { IRQ_TX_DONE = 0x0001, IRQ_RX_DONE = 0x0002, IRQ_CAD_DONE = 0x0080, IRQ_CAD_DET = 0x0100 };

static pin_t pNss, pRst, pBusy, pDio1;
static spi_dev_t s_spi;
static timer_t s_busyTimer, s_txTimer, s_cadTimer;

static uint8_t regs[0x1000], dbuf[256];
static Mode mode = STBY_RC;
static uint8_t packetType, sf, bwRaw, cr, ldro, hdrType, payloadLen, crcType, power;
static uint16_t preamble, irq, irqMask, dio1Mask;
static uint8_t txBase, rxBase, rxLen, rxStart;
static uint32_t frf;
static bool tcxoOn, dio2Rf;

static uint8_t spiByte, cmdBuf[300];
static uint32_t cmdLen;
static bool selected;


static uint32_t freqHz() { return (uint32_t)(((uint64_t)frf * 32000000ULL) >> 25); }
static double bwHz() { return bwRaw == 0x03 ? 62500.0 : bwRaw == 0x04 ? 125000.0 : bwRaw == 0x05 ? 250000.0 : bwRaw == 0x06 ? 500000.0 : 125000.0; }

static uint32_t airtimeUs(int len) {
  double ts = pow(2.0, sf) / bwHz();
  double num = 8.0 * len - 4.0 * sf + 28 + (crcType ? 16.0 : 0.0) - (hdrType ? 20.0 : 0.0);
  double blocks = ceil(num / (4.0 * (sf - 2 * (ldro ? 1 : 0))));
  if (blocks < 0) blocks = 0;
  return (uint32_t)(((preamble + 4.25) * ts + (8 + blocks * (cr + 4)) * ts) * 1e6);
}

static uint8_t statusByte() {
  int m = mode == SLEEP ? 0 : mode == STBY_RC ? 2 : mode == STBY_XOSC ? 3 : mode == FS ? 4 : mode == RX ? 5 : mode == TX ? 6 : 2;
  return (uint8_t)((m << 4) | (1 << 1));
}

static void updateDio() { pin_write(pDio1, (mode != SLEEP && (irq & dio1Mask)) ? HIGH : LOW); }
static void raiseIrq(uint16_t bits) { irq |= (uint16_t)(bits & irqMask); updateDio(); }

static void busyFor(uint32_t us) {
  pin_write(pBusy, HIGH);
  timer_start(s_busyTimer, us, false);
}
static void busyDone(void *) { if (mode != SLEEP) pin_write(pBusy, LOW); }

static void chipDefaults() {
  memset(regs, 0, sizeof(regs));
  memcpy(regs + 0x0320, "SX1261", 6);          // SX1262 отговаря с този низ (RadioLib чака точно него)
  regs[0x08E7] = 0x38; regs[0x08D8] = 0xC8; regs[0x0889] = 0xD8; regs[0x0736] = 0x0D;
  regs[0x0740] = 0x14; regs[0x0741] = 0x24; regs[0x08AC] = 0x94;
  packetType = sf = bwRaw = cr = ldro = hdrType = payloadLen = crcType = power = 0;
  preamble = 0; irq = irqMask = dio1Mask = 0;
  txBase = rxBase = 0x80; rxLen = rxStart = 0;
  frf = 0xE4C000; tcxoOn = false; dio2Rf = false;
  mode = STBY_RC;
  timer_stop(s_txTimer);
  timer_stop(s_cadTimer);
}


#include "peer.h"

static bool radioListening() { return mode == RX; }
static uint32_t radioFreqHz() { return freqHz(); }
static void radioInject(const uint8_t *data, size_t len) {
  for (size_t i = 0; i < len; i++) dbuf[(uint8_t)(rxBase + i)] = data[i];
  rxStart = rxBase;
  rxLen = (uint8_t)len;
  raiseIrq(IRQ_RX_DONE | 0x0010);
  printf("AIR RX delivered len=%u dio1=%u irqMask=0x%04X dio1Mask=0x%04X\n", rxLen, (unsigned)pin_read(pDio1), irqMask, dio1Mask);
}

// ======================================================================= SPI команди (изпълняват се при вдигане на NSS)
static void txDone(void *) {
  if (mode != TX) return;
  uint8_t d[256];
  for (int i = 0; i < payloadLen; i++) d[i] = dbuf[(uint8_t)(txBase + i)];
  mode = STBY_RC;
  if (!configReported) {
    configReported = true;
    printf("RADIO freq=%u sf=%u bw=%u cr=4/%u sync=0x%02X%02X preamble=%u txParams=%d tcxo=%d dio2rf=%d ocp=%u\n", (unsigned)freqHz(), sf,
           (unsigned)bwHz(), cr + 4, regs[0x0740], regs[0x0741], preamble, (int)(int8_t)power, tcxoOn, dio2Rf, regs[0x08E7] * 5 / 2);
  }
  raiseIrq(IRQ_TX_DONE);
  printf("AIR TX len=%u\n", payloadLen);
  peerReceive(d, payloadLen);
}

static void cadDone(void *) {
  if (mode != CAD) return;
  mode = STBY_RC;
  raiseIrq(IRQ_CAD_DONE);                           // каналът винаги е свободен
}

static void execute(const uint8_t *t, uint32_t n) {
  if (n == 0) return;
  uint8_t op = t[0];
  uint32_t busy = 40;
  switch (op) {
    case 0x00: case 0xC0: case 0x11: case 0x12: case 0x13: case 0x14: case 0x15: case 0x10: case 0x17: case 0x1D: case 0x1E:
      break;                                        // четения: отговорът вече е подаден по MISO
    case 0x80: if (n >= 2) { mode = t[1] ? STBY_XOSC : STBY_RC; timer_stop(s_txTimer); timer_stop(s_cadTimer); } break;
    case 0x84: mode = SLEEP; irq = 0; updateDio(); pin_write(pBusy, HIGH); timer_stop(s_busyTimer); printf("RADIO sleep\n"); return;
    case 0xC1: mode = FS; break;
    case 0x82:
      mode = RX; busy = 100;
      peerListening();
      break;
    case 0x83: mode = TX; busy = 100; timer_start(s_txTimer, airtimeUs(payloadLen), false); break;
    case 0xC5: mode = CAD; timer_start(s_cadTimer, (uint32_t)(3.5 * pow(2.0, sf) / bwHz() * 1e6 + 500), false); break;
    case 0x8A: if (n >= 2) packetType = t[1]; break;
    case 0x86: if (n >= 5) frf = ((uint32_t)t[1] << 24) | ((uint32_t)t[2] << 16) | ((uint32_t)t[3] << 8) | t[4]; break;
    case 0x8B: if (n >= 5) { sf = t[1]; bwRaw = t[2]; cr = t[3]; ldro = t[4]; } break;
    case 0x8C: if (n >= 7) { preamble = (uint16_t)((t[1] << 8) | t[2]); hdrType = t[3]; payloadLen = t[4]; crcType = t[5]; } break;
    case 0x8E: if (n >= 2) power = t[1]; break;
    case 0x8F: if (n >= 3) { txBase = t[1]; rxBase = t[2]; } break;
    case 0x95: regs[0x08E7] = 0x38; break;
    case 0x08: if (n >= 5) { irqMask = (uint16_t)((t[1] << 8) | t[2]); dio1Mask = (uint16_t)((t[3] << 8) | t[4]); irq &= irqMask; updateDio(); } break;
    case 0x02: if (n >= 3) { irq &= (uint16_t)~((t[1] << 8) | t[2]); updateDio(); } break;
    case 0x9D: if (n >= 2) dio2Rf = t[1] != 0; break;
    case 0x97: tcxoOn = true; printf("RADIO WARNING: TCXO е включен, а Ra-01S е с кварц\n"); break;
    case 0x0D: if (n >= 3) { uint16_t a = (uint16_t)((t[1] << 8) | t[2]); for (uint32_t i = 3; i < n; i++) if (a + i - 3 < sizeof(regs)) regs[a + i - 3] = t[i]; } break;
    case 0x0E: if (n >= 2) { for (uint32_t i = 2; i < n; i++) dbuf[(uint8_t)(t[1] + i - 2)] = t[i]; } break;
    case 0x07: case 0x88: case 0x89: case 0x98: case 0x93: case 0x94: case 0x96: case 0x9F: case 0xA0:
      if (op == 0x89) busy = 3500;
      if (op == 0x98) busy = 2000;
      break;
    default: protocolErrors++; printf("RADIO unknown opcode 0x%02X\n", op); break;
  }
  busyFor(busy);
}

// байтът, който чипът ще изкара по MISO на позиция pos (зависи само от вече получените)
static uint8_t misoByte(uint32_t pos) {
  uint8_t op = cmdBuf[0];
  if (pos == 0) return statusByte();
  switch (op) {
    case 0x1D: if (pos >= 4) { uint32_t a = ((cmdBuf[1] << 8) | cmdBuf[2]) + pos - 4; return a < sizeof(regs) ? regs[a] : 0; } break;
    case 0x1E: if (pos >= 3) return dbuf[(uint8_t)(cmdBuf[1] + pos - 3)]; break;
    case 0x12: if (pos == 2) return (uint8_t)(irq >> 8); if (pos == 3) return (uint8_t)irq; break;
    case 0x13: if (pos == 2) return rxLen; if (pos == 3) return rxStart; break;
    case 0x14: if (pos == 2) return 120; if (pos == 3) return 32; if (pos == 4) return 120; break;   // RSSI -60 dBm, SNR 8 dB
    case 0x11: if (pos == 2) return packetType; break;
    case 0x17: if (pos >= 2) return 0; break;
    case 0x15: if (pos == 2) return 200; break;
  }
  return statusByte();
}

static void spiDone(void *, uint8_t *buffer, uint32_t count) {
  if (count == 0 || !selected) return;
  if (cmdLen < sizeof(cmdBuf)) cmdBuf[cmdLen++] = buffer[0];
  spiByte = misoByte(cmdLen);
  spi_start(s_spi, &spiByte, 1);
}

static void nssChange(void *, pin_t, uint32_t value) {
  if (dead) return;                                            // мъртъв чип: не отговаря по SPI
  if (value == LOW) {
    if (mode == SLEEP) { mode = STBY_RC; busyFor(150); printf("RADIO wake\n"); }
    selected = true;
    cmdLen = 0;
    spiByte = statusByte();
    spi_start(s_spi, &spiByte, 1);
  } else if (selected) {
    selected = false;
    spi_stop(s_spi);
    execute(cmdBuf, cmdLen);
  }
}

static void rstChange(void *, pin_t, uint32_t value) {
  if (value == LOW) { chipDefaults(); pin_write(pBusy, HIGH); updateDio(); }
  else if (!dead) busyFor(3000);
}

extern "C" void chip_init(void) {
  setvbuf(stdout, NULL, _IOLBF, 0);
  pin_init("VCC", INPUT);
  pin_init("GND", INPUT);
  pNss = pin_init("NSS", INPUT_PULLUP);
  pRst = pin_init("RST", INPUT_PULLUP);
  pBusy = pin_init("BUSY", OUTPUT_LOW);
  pDio1 = pin_init("DIO1", OUTPUT_LOW);

  spi_config_t sc;
  memset(&sc, 0, sizeof(sc));
  sc.sck = pin_init("SCK", INPUT);
  sc.mosi = pin_init("MOSI", INPUT);
  sc.miso = pin_init("MISO", OUTPUT);
  sc.mode = 0;
  sc.done = spiDone;
  s_spi = spi_init(&sc);

  s_busyTimer = mkTimer(busyDone);
  s_txTimer = mkTimer(txDone);
  s_cadTimer = mkTimer(cadDone);
  peerInit();
  chipDefaults();

  static pin_watch_config_t wn;
  wn.edge = BOTH;
  wn.pin_change = nssChange;
  pin_watch(pNss, &wn);
  static pin_watch_config_t wr;
  wr.edge = BOTH;
  wr.pin_change = rstChange;
  pin_watch(pRst, &wr);
  printf("SX1262 модел готов, роля %u\n", (unsigned)role);
}

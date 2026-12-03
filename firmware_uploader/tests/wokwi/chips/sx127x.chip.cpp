// Wokwi custom chip: SX1276/78 (SX127x) по SPI за AVR модулите - само това, което библиотеката LoRa (sandeepmistry) и
// cad.cpp ползват в LoRa режим: регистри, FIFO, TX, приемане, CAD, DIO0. Другата страна на ефира е в peer.h.
// Радиото е НАШ модел: няма затихване, шум и колизии, CAD винаги отчита свободен канал.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wokwi-api.h"
#include "aes128.h"

enum { R_FIFO = 0x00, R_OPMODE = 0x01, R_FRF = 0x06, R_FIFO_PTR = 0x0D, R_TX_BASE = 0x0E, R_RX_BASE = 0x0F,
       R_RX_CURRENT = 0x10, R_IRQ = 0x12, R_RX_NB = 0x13, R_PKT_SNR = 0x19, R_PKT_RSSI = 0x1A, R_MC1 = 0x1D,
       R_MC2 = 0x1E, R_PREAMBLE_H = 0x20, R_PREAMBLE_L = 0x21, R_PAYLOAD = 0x22, R_MC3 = 0x26, R_SYNC = 0x39,
       R_DIO_MAP1 = 0x40, R_VERSION = 0x42 };
enum { M_SLEEP = 0, M_STDBY = 1, M_TX = 3, M_RXCONT = 5, M_RXSINGLE = 6, M_CAD = 7 };
enum { F_CAD_DETECTED = 0x01, F_CAD_DONE = 0x04, F_TX_DONE = 0x08, F_RX_DONE = 0x40 };

static pin_t pNss, pRst, pDio0;
static spi_dev_t s_spi;
static timer_t s_txTimer, s_cadTimer;
static uint8_t regs[128], fifo[256];
static uint8_t spiByte, spiAddr;
static bool selected, haveAddr, isWrite;          // configReported е в peer.h

static uint8_t mode() { return regs[R_OPMODE] & 7; }
static void setMode(uint8_t m) { regs[R_OPMODE] = (uint8_t)((regs[R_OPMODE] & ~7) | m); }

static void updateDio() {
  uint8_t map = regs[R_DIO_MAP1] >> 6;
  uint8_t flag = map == 0 ? F_RX_DONE : map == 1 ? F_TX_DONE : map == 2 ? F_CAD_DONE : 0;
  pin_write(pDio0, (regs[R_IRQ] & flag) ? HIGH : LOW);
}

static uint32_t freqHz() {
  uint32_t f = ((uint32_t)regs[R_FRF] << 16) | ((uint32_t)regs[R_FRF + 1] << 8) | regs[R_FRF + 2];
  return (uint32_t)(((uint64_t)f * 32000000ULL) >> 19);
}
static double bwHz() {
  static const double t[10] = {7800, 10400, 15600, 20800, 31250, 41700, 62500, 125000, 250000, 500000};
  uint8_t i = regs[R_MC1] >> 4;
  return i < 10 ? t[i] : 125000;
}
static int sfNow() { return regs[R_MC2] >> 4; }

static uint32_t airtimeUs(int len) {
  int sf = sfNow() < 6 ? 7 : sfNow();
  double ts = pow(2.0, sf) / bwHz();
  int cr = (regs[R_MC1] >> 1) & 7, crc = (regs[R_MC2] >> 2) & 1, ih = regs[R_MC1] & 1, de = (regs[R_MC3] >> 3) & 1;
  int preamble = (regs[R_PREAMBLE_H] << 8) | regs[R_PREAMBLE_L];
  double blocks = ceil((8.0 * len - 4.0 * sf + 28 + 16.0 * crc - 20.0 * ih) / (4.0 * (sf - 2 * de)));
  if (blocks < 0) blocks = 0;
  return (uint32_t)(((preamble + 4.25) * ts + (8 + blocks * (cr + 4)) * ts) * 1e6);
}

#include "peer.h"

static bool radioListening() { return mode() == M_RXCONT || mode() == M_RXSINGLE; }
static uint32_t radioFreqHz() { return freqHz(); }
static void radioInject(const uint8_t *data, size_t len) {
  uint8_t base = regs[R_RX_BASE];
  for (size_t i = 0; i < len; i++) fifo[(uint8_t)(base + i)] = data[i];
  regs[R_RX_CURRENT] = base;
  regs[R_RX_NB] = (uint8_t)len;
  regs[R_PKT_SNR] = 32;                                       // SNR 8 dB
  regs[R_PKT_RSSI] = 104;                                     // около -60 dBm
  regs[R_IRQ] |= F_RX_DONE | 0x10;
  if (mode() == M_RXSINGLE) setMode(M_STDBY);
  updateDio();
  printf("AIR RX delivered len=%u dio0=%u\n", (unsigned)len, (unsigned)pin_read(pDio0));
}

static void txDone(void *) {
  if (mode() != M_TX) return;
  uint8_t d[256];
  uint8_t len = regs[R_PAYLOAD];
  for (int i = 0; i < len; i++) d[i] = fifo[(uint8_t)(regs[R_TX_BASE] + i)];
  setMode(M_STDBY);
  if (!configReported) {
    configReported = true;
    printf("RADIO freq=%u sf=%d bw=%u cr=4/%d sync=0x%02X preamble=%d crc=%d\n", (unsigned)freqHz(), sfNow(), (unsigned)bwHz(),
           ((regs[R_MC1] >> 1) & 7) + 4, regs[R_SYNC], (regs[R_PREAMBLE_H] << 8) | regs[R_PREAMBLE_L], (regs[R_MC2] >> 2) & 1);
  }
  regs[R_IRQ] |= F_TX_DONE;
  updateDio();
  printf("AIR TX len=%u\n", len);
  peerReceive(d, len);
}

static void cadDone(void *) {
  if (mode() != M_CAD) return;
  setMode(M_STDBY);
  regs[R_IRQ] |= F_CAD_DONE;                                  // каналът винаги е свободен
  updateDio();
}

static void writeReg(uint8_t a, uint8_t v) {
  if (a == R_FIFO) { fifo[regs[R_FIFO_PTR]++] = v; return; }
  if (a == R_IRQ) { regs[R_IRQ] &= (uint8_t)~v; updateDio(); return; }   // запис на 1 чисти флага
  if (a == R_VERSION) return;
  regs[a] = v;
  if (a == R_OPMODE) {
    timer_stop(s_txTimer);
    timer_stop(s_cadTimer);
    if (mode() == M_TX) timer_start(s_txTimer, airtimeUs(regs[R_PAYLOAD]), false);
    if (mode() == M_CAD) timer_start(s_cadTimer, (uint32_t)(3.5 * pow(2.0, sfNow()) / bwHz() * 1e6 + 500), false);
    if (mode() == M_RXCONT || mode() == M_RXSINGLE) peerListening();
  }
  if (a == R_DIO_MAP1) updateDio();
}

static uint8_t readReg(uint8_t a) {
  if (a == R_FIFO) return fifo[regs[R_FIFO_PTR]];          // указателят мърда, чак когато байтът наистина е прочетен
  return regs[a];
}

static void defaults() {
  memset(regs, 0, sizeof(regs));
  regs[R_OPMODE] = 0x09;
  regs[R_VERSION] = 0x12;
  regs[R_TX_BASE] = 0x80;
  regs[R_MC1] = 0x72;
  regs[R_MC2] = 0x70;
  regs[R_PREAMBLE_L] = 8;
  timer_stop(s_txTimer);
  timer_stop(s_cadTimer);
}

// първият байт след NSS е адресът (бит 7 = запис), следващите са данни; адресът расте, освен за FIFO
static void spiDone(void *, uint8_t *buffer, uint32_t count) {
  if (count == 0 || !selected) return;
  uint8_t in = buffer[0];
  if (!haveAddr) {
    haveAddr = true;
    isWrite = (in & 0x80) != 0;
    spiAddr = in & 0x7F;
  } else {
    if (isWrite) writeReg(spiAddr, in);
    else if (spiAddr == R_FIFO) regs[R_FIFO_PTR]++;
    if (spiAddr != R_FIFO) spiAddr = (uint8_t)((spiAddr + 1) & 0x7F);
  }
  spiByte = isWrite ? 0 : readReg(spiAddr);
  spi_start(s_spi, &spiByte, 1);
}

static void nssChange(void *, pin_t, uint32_t value) {
  if (dead) return;
  if (value == LOW) {
    selected = true;
    haveAddr = false;
    spiByte = 0;
    spi_start(s_spi, &spiByte, 1);
  } else if (selected) {
    selected = false;
    spi_stop(s_spi);
  }
}

static void rstChange(void *, pin_t, uint32_t value) {
  if (value == LOW) { defaults(); updateDio(); }
}

extern "C" void chip_init(void) {
  setvbuf(stdout, NULL, _IOLBF, 0);
  pin_init("VCC", INPUT);
  pin_init("GND", INPUT);
  pNss = pin_init("NSS", INPUT_PULLUP);
  pRst = pin_init("RST", INPUT_PULLUP);
  pDio0 = pin_init("DIO0", OUTPUT_LOW);

  spi_config_t sc;
  memset(&sc, 0, sizeof(sc));
  sc.sck = pin_init("SCK", INPUT);
  sc.mosi = pin_init("MOSI", INPUT);
  sc.miso = pin_init("MISO", OUTPUT);
  sc.mode = 0;
  sc.done = spiDone;
  s_spi = spi_init(&sc);

  s_txTimer = mkTimer(txDone);
  s_cadTimer = mkTimer(cadDone);
  peerInit();
  defaults();

  static pin_watch_config_t wn;
  wn.edge = BOTH;
  wn.pin_change = nssChange;
  pin_watch(pNss, &wn);
  static pin_watch_config_t wr;
  wr.edge = BOTH;
  wr.pin_change = rstChange;
  pin_watch(pRst, &wr);
  printf("SX127x модел готов, роля %u\n", (unsigned)role);
}

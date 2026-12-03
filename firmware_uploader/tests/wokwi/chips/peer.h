// Виртуалната мрежа за двата радио чипа (sx1262, sx127x). Чипът, който я включва, дава:
//   radioListening(), radioFreqHz(), radioInject(пакет, дължина)
// и вика peerReceive(...) при всяко предаване на устройството.
static bool radioListening();
static uint32_t radioFreqHz();
static void radioInject(const uint8_t *data, size_t len);
static int protocolErrors;

static uint32_t role, dead, wantMv, lowBat, noAir, skip;
static timer_t s_peerTimer, s_roleTimer;
static bool roleStarted;
static int roleStep, txCount;
static uint32_t pendingFreq;                  // 0 = на каквато честота слуша устройството
static uint8_t keep[80];
static size_t keepLen;

// ======================================================================= крипто (като crypto_common.cpp)
static const uint8_t KEY[16] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
static const uint8_t EXEC_ID[6] = {'E', '0', '0', '7', 0, 0};
static const uint8_t GW_ID[6] = {'G', '0', '0', '1', 0, 0};
enum { T_HB = 3, T_ACK = 4, T_CMD = 5, T_STATE_REQ = 6, T_STATE = 7, T_STATE_RESTART = 8, T_STATE_ACK = 9 };

static aes128::AES128 s_aes;

static void dbl(uint8_t *b) {
  uint8_t carry = b[0] >> 7;
  for (int i = 0; i < 15; i++) b[i] = (uint8_t)((b[i] << 1) | (b[i + 1] >> 7));
  b[15] = (uint8_t)(b[15] << 1);
  if (carry) b[15] ^= 0x87;
}

static void cmac(const uint8_t *msg, size_t len, uint8_t *mac) {
  uint8_t k1[16] = {0}, k2[16], zero[16] = {0}, x[16] = {0}, last[16] = {0};
  s_aes.encryptBlock(k1, zero);
  dbl(k1);
  memcpy(k2, k1, 16);
  dbl(k2);
  size_t blocks = len ? (len + 15) / 16 : 1;
  size_t tail = len - (blocks - 1) * 16;
  for (size_t b = 0; b + 1 < blocks; b++) {
    for (int i = 0; i < 16; i++) x[i] ^= msg[b * 16 + i];
    s_aes.encryptBlock(x, x);
  }
  memcpy(last, msg + (blocks - 1) * 16, tail);
  if (tail < 16) last[tail] = 0x80;
  for (int i = 0; i < 16; i++) x[i] ^= last[i] ^ (tail == 16 ? k1[i] : k2[i]);
  s_aes.encryptBlock(mac, x);
}

static void nonceOf(uint8_t *n, uint8_t type, const uint8_t *sender, uint32_t ctr) {
  memset(n, 0, 16);
  n[0] = type;
  memcpy(n + 1, sender, 6);
  n[7] = (uint8_t)(ctr >> 24); n[8] = (uint8_t)(ctr >> 16); n[9] = (uint8_t)(ctr >> 8); n[10] = (uint8_t)ctr;
}

static void ctrCrypt(const uint8_t *nonce, const uint8_t *in, uint8_t *out, size_t len) {
  uint8_t c[16], ks[16];
  memcpy(c, nonce, 16);
  for (size_t i = 0; i < len; i++) {
    if (i % 16 == 0) {
      s_aes.encryptBlock(ks, c);
      for (int j = 15; j >= 0 && ++c[j] == 0; j--) {}
    }
    out[i] = in[i] ^ ks[i % 16];
  }
}

static void tagOf(const uint8_t *nonce, const uint8_t *data, size_t len, uint8_t *tag) {
  uint8_t in[16 + 64], full[16];
  memcpy(in, nonce, 16);
  memcpy(in + 16, data, len);
  cmac(in, 16 + len, full);
  memcpy(tag, full, 4);
}

static size_t buildWire(uint8_t *out, uint8_t type, const uint8_t *sender, uint32_t ctr, const uint8_t *pt, size_t len) {
  uint8_t nonce[16];
  nonceOf(nonce, type, sender, ctr);
  memcpy(out, sender, 6);
  ctrCrypt(nonce, pt, out + 6, len);
  uint8_t *p = out + 6 + len;
  p[0] = (uint8_t)(ctr >> 24); p[1] = (uint8_t)(ctr >> 16); p[2] = (uint8_t)(ctr >> 8); p[3] = (uint8_t)ctr;
  tagOf(nonce, out + 6, len, p + 4);
  return len + 14;
}

static bool parseWire(const uint8_t *w, size_t n, uint8_t type, uint8_t *pt, size_t *ptLen) {
  if (n < 14 || n > 64) return false;
  size_t len = n - 14;
  const uint8_t *c = w + 6 + len;
  uint32_t ctr = ((uint32_t)c[0] << 24) | ((uint32_t)c[1] << 16) | ((uint32_t)c[2] << 8) | c[3];
  uint8_t nonce[16], tag[4];
  nonceOf(nonce, type, w, ctr);
  tagOf(nonce, w + 6, len, tag);
  if (memcmp(tag, c + 4, 4) != 0) return false;
  ctrCrypt(nonce, w + 6, pt, len);
  *ptLen = len;
  return true;
}

// ======================================================================= виртуалният gateway
static uint32_t gwCounter = 100;
static uint8_t pending[80];
static size_t pendingLen;
static int step;            // 0 чака restart отговор, 1..4 команди, 5 state request, 6 край
static int peerOk, peerFail, deliverTries;
static bool configReported;

struct Cmd { const char *id; uint8_t com; uint8_t status; };
static const Cmd CMDS[] = {{"V01", 0xA1, 0}, {"P01", 0xA1, 0}, {"V01", 0xB2, 0}, {"XXX", 0xA1, 2}};

static void fail(const char *what) { peerFail++; printf("PEER FAIL %s\n", what); }
static void ok(const char *what) { peerOk++; printf("PEER OK %s\n", what); }

static void sendLater(const uint8_t *data, size_t len, uint32_t ms) {
  memcpy(pending, data, len);
  pendingLen = len;
  deliverTries = 0;
  timer_start(s_peerTimer, ms * 1000, false);
}

// команда / state request / ACK: [целеви M_ID, 6 B] + wire от gateway-я
static void sendToExec(uint8_t type, const uint8_t *pt, size_t len, uint32_t ms) {
  uint8_t out[64];
  memcpy(out, EXEC_ID, 6);
  size_t n = buildWire(out + 6, type, GW_ID, gwCounter++, pt, len);
  sendLater(out, n + 6, ms);
}

static void sendCommand(int i, uint32_t ms) {
  uint8_t pt[6] = {0};
  memcpy(pt, CMDS[i].id, strlen(CMDS[i].id));
  pt[4] = CMDS[i].com;
  sendToExec(T_CMD, pt, 6, ms);
}

static void peerDeliver(void *) {
  if (pendingLen == 0) return;
  if (!radioListening() || (pendingFreq && labs((long)radioFreqHz() - (long)pendingFreq) > 15000)) {   // не слуша (или е на друга честота): пробваме пак
    if (++deliverTries < 200) { timer_start(s_peerTimer, 20000, false); return; }
    fail("executor-ът не влезе в приемане");
    return;
  }
  size_t len = pendingLen;
  pendingLen = 0;
  radioInject(pending, len);
}

static void checkStates(const uint8_t *pt, size_t len, uint8_t v01, uint8_t p01, const char *what) {
  bool good = len == 10 && memcmp(pt, "V01", 3) == 0 && pt[4] == v01 && memcmp(pt + 5, "P01", 3) == 0 && pt[9] == p01;
  if (good) ok(what); else fail(what);
}

static void done() {
  printf("PEER DONE ok=%d fail=%d protocolErrors=%d\n", peerOk, peerFail, protocolErrors);
}

static size_t sensorFrame(uint8_t *out, uint32_t ctr) {
  static const uint8_t sid[6] = {'S', '0', '0', '1', 0, 0};
  const int16_t v[4] = {2500, 5000, 2150, 6000};
  uint8_t pt[8];
  for (int i = 0; i < 4; i++) { pt[2 * i] = (uint8_t)v[i]; pt[2 * i + 1] = (uint8_t)(v[i] >> 8); }
  return buildWire(out, 1, sid, ctr, pt, 8);
}

static void roleSensor(const uint8_t *d, size_t n) {
  uint8_t pt[64];
  size_t len = 0;
  size_t wantLen = wantMv ? 24 : 22;                            // с батерия пакетът носи и mV
  if (n != wantLen || memcmp(d, "S001", 4) != 0 || !parseWire(d, n, 1, pt, &len)) { fail("sensor пакет: дължина, подател или подпис"); done(); return; }
  if (wantMv) {
    int mv = (int16_t)(pt[8] | (pt[9] << 8));
    printf("SENSOR battery_mv=%d (подадено на входа %u)\n", mv, (unsigned)wantMv);
    if (abs(mv - (int)wantMv) <= 150) ok("батерията в пакета отговаря на напрежението на входа (+-150 mV)"); else fail("грешно напрежение на батерията");
    if (lowBat) {
      bool noData = true;
      for (int i = 0; i < 4; i++) noData &= (int16_t)(pt[2 * i] | (pt[2 * i + 1] << 8)) == -32768;
      if (noData) ok("ниска батерия: последен пакет без измерване"); else fail("при ниска батерия са пратени стойности");
      done();
      return;
    }
  }
  int v[4];
  for (int i = 0; i < 4; i++) v[i] = (int16_t)(pt[2 * i] | (pt[2 * i + 1] << 8));
  printf("SENSOR values x100: soil_t=%d soil_h=%d air_t=%d air_h=%d\n", v[0], v[1], v[2], v[3]);
  const int want[4] = {2500, 5000, noAir ? -32768 : 2150, noAir ? -32768 : 6000};
  bool good = true;
  for (int i = 0; i < 4; i++) good &= abs(v[i] - want[i]) <= 3;
  if (good) ok("sensor пакет: подписът и четирите стойности са верни"); else fail("грешни стойности от датчиците");
  done();
}

// repeater: 1) пакет на RX честотата се препраща непроменен на TX честотата; 2) дубликат не се препраща; 3) команда не се препраща
// attrs.fast=1 (AVR, бавна симулация): по-къси паузи
static uint32_t fast;
static uint32_t wait(uint32_t us) { return fast ? (us * 2) / 5 : us; }

static void roleRepeaterTx(const uint8_t *d, size_t n) {
  if (n != keepLen || memcmp(d, keep, n) != 0) {
    size_t i = 0;
    while (i < n && i < keepLen && d[i] == keep[i]) i++;
    printf("PEER diff n=%u keep=%u first=%u got=%02X want=%02X freq=%u\n", (unsigned)n, (unsigned)keepLen, (unsigned)i, d[i], keep[i], (unsigned)radioFreqHz());
  }
  if (n == 14 || n == 16) { printf("PEER heartbeat\n"); return; }
  txCount++;
  bool same = n == keepLen && memcmp(d, keep, n) == 0 && labs((long)radioFreqHz() - 433000000L) <= 15000;
  if (roleStep == 1 && txCount == 1) {
    if (same) ok("пакетът е препратен непроменен на 433 MHz"); else fail("препратеният пакет е различен или на грешна честота");
    timer_start(s_roleTimer, wait(1500000), false);
  } else if (roleStep == 3 && txCount == 2) {
    if (same) ok("най-дългият пакет (64 B) е препратен непроменен"); else fail("64-байтовият пакет е променен");
    timer_start(s_roleTimer, wait(1500000), false);
  } else fail("repeater-ът препрати нещо, което не трябва");
}

static void roleRepeaterStep(void *) {
  pendingFreq = 434000000;
  if (roleStep == 0) {
    keepLen = sensorFrame(keep, 1);
    roleStep = 1;
    sendLater(keep, keepLen, 1);
  } else if (roleStep == 1) {
    if (txCount != 1) { fail("пакетът не беше препратен"); done(); return; }
    roleStep = 2;
    sendLater(keep, keepLen, 1);                                   // дубликат
    timer_start(s_roleTimer, wait(2000000), false);
  } else if (roleStep == 2) {
    if (txCount == 1) ok("дубликатът не е препратен");
    roleStep = 3;
    keepLen = 64;
    for (int i = 0; i < 64; i++) keep[i] = (uint8_t)(i * 3 + 1);
    sendLater(keep, keepLen, 1);
    timer_start(s_roleTimer, wait(4000000), false);
  } else if (roleStep == 3) {
    if (txCount != 2) { fail("най-дългият пакет не беше препратен"); done(); return; }
    roleStep = 4;
    uint8_t big[65];
    memset(big, 0x5A, sizeof(big));
    sendLater(big, sizeof(big), 1);
    timer_start(s_roleTimer, wait(2000000), false);
  } else {
    if (txCount == 2) ok("пакет над 64 B не е препратен");
    done();
  }
}

// gateway: праща му uplink пакети; реакцията се проверява по лога на gateway-я
static void roleGatewayStep(void *) {
  uint8_t out[64];
  size_t n = 0;
  static const uint8_t eid[6] = {'E', '0', '0', '7', 0, 0}, rid[6] = {'R', '0', '0', '1', 0, 0};
  switch (roleStep++) {
    case 0: keepLen = sensorFrame(keep, 1); sendLater(keep, keepLen, 1); break;
    case 1: sendLater(keep, keepLen, 1); break;                    // дубликат
    case 2: n = sensorFrame(out, 2); out[n - 1] ^= 1; sendLater(out, n, 1); break;     // повреден подпис
    case 3: n = buildWire(out, 3, eid, 5, out, 0); sendLater(out, n, 1); break;        // heartbeat на executor
    case 4: n = buildWire(out, 2, rid, 6, out, 0); sendLater(out, n, 1); break;        // heartbeat на repeater
    default: done(); return;
  }
  timer_start(s_roleTimer, 1500000, false);
}

// gateway под натоварване: 30 различни пакета през 150 ms
static void roleBurstStep(void *) {
  uint8_t out[64];
  if (roleStep >= 30) { printf("PEER burst sent=%d\n", roleStep); done(); return; }
  size_t n = sensorFrame(out, 100 + roleStep);
  roleStep++;
  sendLater(out, n, 1);
  timer_start(s_roleTimer, 150000, false);
}

static void peerReceive(const uint8_t *d, size_t n) {
  if (role == 1) { roleSensor(d, n); return; }
  if (role == 2) { roleRepeaterTx(d, n); return; }
  if (role == 3 || role == 4) { fail("gateway-ят предаде пакет, без да е поискан"); return; }
  uint8_t pt[64];
  size_t len = 0;
  if (n >= 6 && memcmp(d, EXEC_ID, 6) != 0) { fail("чужд подател"); return; }
  if (parseWire(d, n, T_STATE_RESTART, pt, &len)) {
    checkStates(pt, len, 0, 0, "restart отговор: V01 и P01 изключени, подписът е верен");
    sendToExec(T_STATE_ACK, pt, 0, 150);
    if (step == 0) { step = 1; }
    return;
  }
  if (n == 20 && parseWire(d, n, T_ACK, pt, &len)) {
    if (step >= 1 && step <= 4) {
      const Cmd &c = CMDS[step - 1];
      if (memcmp(pt, c.id, strlen(c.id)) == 0 && pt[4] == c.com && pt[5] == c.status) ok(c.status ? "NACK за непознат консуматор" : "ACK на команда");
      else fail("грешен ACK");
      step++;
      if (step <= 4) sendCommand(step - 1, 800);
      else sendToExec(T_STATE_REQ, pt, 0, 800);
    }
    return;
  }
  if (parseWire(d, n, T_STATE, pt, &len)) {
    checkStates(pt, len, 0, skip ? 0 : 1, skip ? "state отговор: двата изключени" : "state отговор: V01 изключен, P01 включен");
    step = 6;
    printf("PEER DONE ok=%d fail=%d protocolErrors=%d\n", peerOk, peerFail, protocolErrors);
    return;
  }
  if ((n == 14 || n == 16) && parseWire(d, n, T_HB, pt, &len)) { ok("heartbeat"); return; }
  fail("пакет с неразпознат вид или грешен подпис");
}

// първата команда тръгва след като restart ACK-ът е доставен
static void peerTimer(void *u) {
  bool wasStateAck = pendingLen == 20 && step == 1;
  size_t before = pendingLen;
  peerDeliver(u);
  if (wasStateAck && before && pendingLen == 0) { step = 1 + (int)skip; sendCommand((int)skip, 300); }
}

static timer_t mkTimer(void (*cb)(void *)) {
  timer_config_t c;
  memset(&c, 0, sizeof(c));
  c.callback = cb;
  return timer_init(&c);
}

static void peerInit() {
  s_aes.setKey(KEY);
  role = attr_read(attr_init("role", 0));
  dead = attr_read(attr_init("dead", 0));
  wantMv = attr_read(attr_init("batmv", 0));
  lowBat = attr_read(attr_init("lowbat", 0));
  noAir = attr_read(attr_init("noair", 0));
  fast = attr_read(attr_init("fast", 0));
  skip = attr_read(attr_init("skip", 0));          // executor: започни от команда № skip+1
  s_peerTimer = mkTimer(peerTimer);
  s_roleTimer = mkTimer(role == 4 ? roleBurstStep : role == 3 ? roleGatewayStep : roleRepeaterStep);
}

// извиква се, щом устройството започне да слуша
static void peerListening() {
  if (!roleStarted && role >= 2) { roleStarted = true; timer_start(s_roleTimer, role == 2 ? 500000 : 4000000, false); }
}

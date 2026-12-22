// Podsłuch magistrali panelu Elster eLider przez Wi-Fi - płytka Wemos/NodeMCU (ESP8266). TYLKO ODBIÓR.
//
// 1. Skopiuj secrets.example.h jako secrets.h i wpisz dane Wi-Fi oraz hasło OTA.
// 2. Pierwsze wgranie kablem USB (płytka "NodeMCU 1.0 (ESP-12E Module)"). Kolejne przez Wi-Fi:
//    Narzędzia -> Port -> "elider-sniffer at 192.168.x.x" (port sieciowy).
// 3. Na laptopie: PuTTY -> Host: elider-sniffer.local (albo IP), Port: 23, Connection type: Raw.
//    (Session -> Logging -> "All session output" zapisze wszystko do pliku.)
//
// PODŁĄCZENIE (ESP8266 = 3,3 V):
//   U3 (SN65176B) nóżka 1 (RO) w panelu --[ 1 kΩ ]--+--> D7
//                                     [ 2,2 kΩ ]
//   GND panelu (np. JP7 GND) ------------+--> G (GND)
//   Zasilanie płytki: ładowarka USB. +5V/NC sterownika oraz 3V3/VIN/TX/RX płytki: NIEPODŁĄCZONE.
//
// Komendy (w PuTTY albo w monitorze portu, zakończone Enterem):
//   p        - pomiar 3 s: zbocza i dopasowanie prędkości
//   w        - czekaj do 60 s na sygnał (np. "15. Panel zdalny"), potem pomiar
//   b9600    - zrzut ramek HEX przy danej prędkości
//   e        - przełącz 8N1 / 8E1
//   s        - stop
//   h115200  - zrzut sprzętowym UART (właściwy dla eLidera)
//   d        - dekoder: wypisuje zmiany wartości, t = tabela
//   l<s>     - zapis czasów stanów linii
//   i        - informacje (IP, sygnał, czas pracy)

#include <ESP8266WiFi.h>
#include <ESP8266mDNS.h>
#include <ArduinoOTA.h>
#include <SoftwareSerial.h>

#include "secrets.h"                      // WIFI_SSID / WIFI_PASS / OTA_PASS - skopiuj secrets.example.h
const char* HOSTNAME  = "elider-sniffer";

const uint8_t PIN_RX = D7;                 // GPIO13
const uint16_t MAXD = 600;

WiFiServer server(23);
WiFiClient client;
SoftwareSerial bus;

volatile uint32_t lastEdgeUs = 0, edges = 0;
volatile uint16_t deltas[MAXD];
volatile uint16_t nDeltas = 0;
// Zapis przebiegu (komenda l): czas trwania każdego stanu linii przed zboczem.
const uint16_t MAXT = 1500;
volatile uint32_t tDur[MAXT];
volatile uint8_t tLevel[MAXT];             // poziom, który trwał tDur[i]
volatile uint16_t nT = 0;
volatile uint32_t tLast = 0;

bool dumping = false, hwDump = false;
uint32_t wifiLostMs = 0, wifiDrops = 0;
uint8_t parMode = 2;                      // 0 = 8N1, 1 = 8E1, 2 = 8O1 (eLider: 115200 8O1)
const char* PAR_NAME[] = {"8N1", "8E1", "8O1"};
uint32_t hwErrors = 0;
uint32_t baud = 0, gapUs = 0, lastByteUs = 0, lastFrameMs = 0;
uint8_t frame[200];                       // najdłuższa możliwa ramka: N = 60 -> 194 bajty
bool frameErr[200];
uint8_t frameLen = 0;
String cmdSerial, cmdNet, lineBuf;

// ---------- wyjście: USB i Wi-Fi naraz, wysyłane całymi liniami
void out(const String& s) {
  if (!hwDump) Serial.print(s);           // przy zrzucie sprzętowym UART0 jest na magistrali
  lineBuf += s;
  int nl;
  while ((nl = lineBuf.indexOf('\n')) >= 0) {
    if (client && client.connected()) { client.print(lineBuf.substring(0, nl)); client.print("\r\n"); }
    lineBuf.remove(0, nl + 1);
  }
}
void outf(const char* fmt, ...) {
  char b[256];
  va_list a; va_start(a, fmt); vsnprintf(b, sizeof(b), fmt, a); va_end(a);
  out(String(b));
}

// ---------- pomiar prędkości
void IRAM_ATTR onEdge() {
  uint32_t now = micros();
  uint32_t d = now - lastEdgeUs;
  lastEdgeUs = now;
  if (edges++ > 0 && nDeltas < MAXD) deltas[nDeltas++] = d > 65535 ? 65535 : d;
}

// Wybiera NAJWOLNIEJSZĄ standardową prędkość, do której pasują odstępy między zboczami
// (każdy odstęp ≈ całkowita wielokrotność czasu bitu). Odporne na pojedyncze opóźnienia przerwań.
void analyse() {
  const uint32_t rates[] = {1200, 2400, 4800, 9600, 14400, 19200, 28800, 38400, 57600, 76800, 115200};
  uint16_t n = nDeltas;
  uint32_t minD = 65535;
  for (uint16_t i = 0; i < n; i++) if (deltas[i] < minD) minD = deltas[i];
  outf("Odstepow miedzy zboczami: %u, najkrotszy: %lu us (~%lu bit/s)\n", n, (unsigned long)minD,
       (unsigned long)(minD ? 1000000UL / minD : 0));
  uint32_t chosen = 0;
  for (uint32_t s : rates) {
    float bit = 1000000.0f / s, err = 0;
    uint16_t used = 0, ones = 0;
    for (uint16_t i = 0; i < n; i++) {
      float k = deltas[i] / bit;
      if (k < 0.5f || k > 10.5f) continue;     // przerwy między bajtami pomijamy
      float r = roundf(k);
      err += fabsf(k - r); used++;
      if (r == 1) ones++;
    }
    float avg = used ? err / used : 1;
    outf("  %6lu bit/s: dopasowanie %3d%%, pojedynczych bitow %u\n", (unsigned long)s,
         (int)(100 * (1 - 2 * avg)), ones);
    if (!chosen && used > 20 && avg < 0.12f && ones > 3) chosen = s;
  }
  if (chosen) outf(">>> Najlepiej pasuje: %lu bit/s. Wpisz b%lu i powtorz akcje na panelu.\n",
                   (unsigned long)chosen, (unsigned long)chosen);
  else out(">>> Nie udalo sie jednoznacznie dopasowac. Sprobuj ponownie.\n");
  out("Najkrotsze odstepy [us]:");
  for (uint16_t i = 0, shown = 0; i < n && shown < 40; i++) if (deltas[i] < 4 * minD) { outf(" %u", deltas[i]); shown++; }
  out("\n");
}

void IRAM_ATTR onEdgeTrace() {
  uint32_t now = micros();
  if (nT < MAXT) {
    tDur[nT] = now - tLast;
    tLevel[nT] = !digitalRead(PIN_RX);       // stan sprzed zbocza
    nT++;
  }
  tLast = now;
}

// l<s>: czeka do 60 s na pierwsze zbocze, potem przez <s> sekund (domyślnie 20) zapisuje każdy stan linii.
void trace(uint32_t secs) {
  if (secs < 1 || secs > 120) secs = 20;
  stopDump();
  pinMode(PIN_RX, INPUT);
  out("Czekam do 60 s na sygnal... teraz wybierz na panelu 15. Panel zdalny\n");
  int idle = digitalRead(PIN_RX);
  uint32_t t = millis();
  noInterrupts(); nT = 0; tLast = micros(); interrupts();
  attachInterrupt(digitalPinToInterrupt(PIN_RX), onEdgeTrace, CHANGE);
  while (nT == 0) {
    if (millis() - t > 60000UL) { detachInterrupt(digitalPinToInterrupt(PIN_RX)); out("Przez 60 s linia sie nie zmienila.\n"); return; }
    ArduinoOTA.handle(); yield();
  }
  outf("Pierwsze zbocze po %lu ms (spoczynek: %s). Zapisuje %lu s...\n", (unsigned long)(millis() - t),
       idle ? "wysoko" : "nisko", (unsigned long)secs);
  uint32_t t1 = millis();
  while (millis() - t1 < secs * 1000UL && nT < MAXT) { ArduinoOTA.handle(); yield(); }
  detachInterrupt(digitalPinToInterrupt(PIN_RX));
  uint16_t n = nT;
  outf("Zboczy: %u%s. Kolejne stany (H=wysoko, L=nisko) i czas trwania:\n", n, n >= MAXT ? " (bufor pelny)" : "");
  String line;
  for (uint16_t i = 1; i < n; i++) {           // i=0 to czas oczekiwania na pierwsze zbocze
    uint32_t d = tDur[i];
    char b[24];
    if (d >= 10000) snprintf(b, sizeof(b), "%c%lums ", tLevel[i] ? 'H' : 'L', (unsigned long)(d / 1000));
    else snprintf(b, sizeof(b), "%c%luus ", tLevel[i] ? 'H' : 'L', (unsigned long)d);
    line += b;
    if (line.length() > 200) { out(line + "\n"); line = ""; yield(); }
  }
  outf("%s\nTeraz linia: %s\n", line.c_str(), digitalRead(PIN_RX) ? "wysoko" : "nisko");
}

void stopDump() {
  if (dumping) { bus.end(); dumping = false; }
  if (hwDump) {                              // UART0 z powrotem na USB
    Serial.swap();
    Serial.begin(115200);
    hwDump = false;
  }
}

// h<baud>: zrzut sprzętowym UART0 przełączonym (Serial.swap) na GPIO13 = D7. Pewny przy 115200.
// Tylko odbiór (SERIAL_RX_ONLY). Na D8 (GPIO15, tam trafiałby TX) i tak nic nie podłączamy.
void startHw(uint32_t b) {
  stopDump();
  if (b < 300) { out("Podaj predkosc, np. h115200\n"); return; }
  baud = b;
  gapUs = 3UL * 12UL * 1000000UL / baud;
  if (gapUs < 1000) gapUs = 1000;
  outf("Zrzut sprzetowy przy %lu %s (bajt z bledem parzystosci/ramki oznaczony !)\n",
       (unsigned long)baud, PAR_NAME[parMode]);
  Serial.flush();
  Serial.end();
  Serial.setRxBufferSize(4096);
  SerialConfig cfg = parMode == 1 ? SERIAL_8E1 : parMode == 2 ? SERIAL_8O1 : SERIAL_8N1;
  Serial.begin(baud, cfg, SERIAL_RX_ONLY);   // nadajnik wyłączony
  Serial.swap();                             // RX = GPIO13 (D7)
  while (Serial.available()) Serial.read();
  hwDump = true; hwErrors = 0; frameLen = 0; lastByteUs = micros(); lastFrameMs = millis();
}

void probe(bool waitForActivity) {
  stopDump();
  pinMode(PIN_RX, INPUT);
  if (waitForActivity) {
    out("Czekam do 60 s na sygnal... teraz wybierz na panelu 15. Panel zdalny\n");
    int idle = digitalRead(PIN_RX);
    uint32_t t = millis();
    while (digitalRead(PIN_RX) == idle) {
      if (millis() - t > 60000UL) { out("Przez 60 s linia sie nie zmienila.\n"); return; }
      ArduinoOTA.handle(); yield();
    }
    outf("Sygnal po %lu ms. Mierze 3 s...\n", (unsigned long)(millis() - t));
  } else {
    outf("Linia teraz: %s\n", digitalRead(PIN_RX) ? "wysoko (spoczynek UART)" : "nisko");
  }
  noInterrupts(); edges = 0; nDeltas = 0; lastEdgeUs = micros(); interrupts();
  attachInterrupt(digitalPinToInterrupt(PIN_RX), onEdge, CHANGE);
  delay(3000);
  detachInterrupt(digitalPinToInterrupt(PIN_RX));
  outf("Zboczy w 3 s: %lu\n", (unsigned long)edges);
  if (edges < 10) { out("Brak (wystarczajacej) transmisji na tej linii.\n"); return; }
  analyse();
}

// ---------- zrzut ramek
void startDump(uint32_t b) {
  stopDump();
  if (b < 300) { out("Podaj predkosc, np. b9600\n"); return; }
  baud = b;
  gapUs = 3UL * 11UL * 1000000UL / baud;
  if (gapUs < 2000) gapUs = 2000;
  bus.begin(baud, parMode == 1 ? SWSERIAL_8E1 : parMode == 2 ? SWSERIAL_8O1 : SWSERIAL_8N1, PIN_RX, -1, false, 512);
  dumping = true; frameLen = 0; lastByteUs = micros(); lastFrameMs = millis();
  outf("Zrzut ramek przy %lu %s\n", (unsigned long)baud, PAR_NAME[parMode]);
}

// ---------- dekoder ramek eLider (komenda d): EA×5 | 11 | LEN | 00 02 01 0B 61 | N | N×(ID, lo, hi) | CS
bool decodeMode = false;
int32_t vals[256];
uint32_t valAt[256];
bool seen[256];
uint32_t framesOk = 0, framesBad = 0;

void printTable() {
  out("Aktualne wartosci (ID = surowa / ÷10, sekund temu):\n");
  uint32_t now = millis();
  for (int id = 0; id < 256; id++) if (seen[id])
    outf("  %02X = %ld  (%ld.%ld)  %lus\n", id, (long)vals[id], (long)(vals[id] / 10), (long)abs(vals[id] % 10),
         (unsigned long)((now - valAt[id]) / 1000));
  outf("Ramek dobrych: %lu, niepasujacych: %lu\n", (unsigned long)framesOk, (unsigned long)framesBad);
}

// CRC-8/MAXIM (Dallas 1-Wire): 0x31 odbity = 0x8C, init 0, bez xorout
uint8_t crc8(const uint8_t* d, uint8_t len) {
  uint8_t crc = 0;
  while (len--) {
    crc ^= *d++;
    for (uint8_t b = 0; b < 8; b++) crc = (crc & 1) ? (crc >> 1) ^ 0x8C : crc >> 1;
  }
  return crc;
}

// true = ramka rozpoznana, CRC się zgadza (wypisuje tylko zmiany wartości)
bool decodeFrame() {
  uint8_t p = 0;
  while (p < frameLen && frame[p] == 0xEA) p++;
  if (p < 3 || p + 8 > frameLen || frame[p] != 0x11) return false;
  uint8_t len = frame[p + 1];
  uint8_t n = frame[p + 7];
  if (len != 5 + 3 * n || p + 8 + 3 * n + 1 > frameLen) return false;
  if (crc8(frame + p + 2, 6 + 3 * n) != frame[p + 8 + 3 * n]) return false;
  uint8_t r = p + 8;
  for (uint8_t i = 0; i < n; i++, r += 3) {
    uint8_t id = frame[r];
    int32_t v = (int16_t)(frame[r + 1] | (frame[r + 2] << 8));
    if (!seen[id] || vals[id] != v) {
      outf("[%lu] %02X = %ld  (%ld.%ld)%s\n", (unsigned long)(millis() / 1000), id, (long)v, (long)(v / 10),
           (long)abs(v % 10), seen[id] ? "" : "  NOWE");
    }
    seen[id] = true; vals[id] = v; valAt[id] = millis();
  }
  framesOk++;
  return true;
}

void flushFrame() {
  if (!frameLen) return;
  if (decodeMode) {
    if (!decodeFrame() && frameLen > 2) framesBad++;
    for (uint8_t i = 0; i < frameLen; i++) frameErr[i] = false;
    frameLen = 0; lastFrameMs = millis();
    return;
  }
  uint32_t now = millis();
  String s = "[" + String(now) + "] (+" + String(now - lastFrameMs) + ") " + String(frameLen) + ": ";
  char h[4];
  for (uint8_t i = 0; i < frameLen; i++) { snprintf(h, sizeof(h), frameErr[i] ? "%02X!" : "%02X ", frame[i]); s += h; frameErr[i] = false; }
  out(s + "\n");
  lastFrameMs = now;
  frameLen = 0;
}

// ---------- komendy
void handle(String c) {
  c.trim();
  if (!c.length()) return;
  if (c == "p") probe(false);
  else if (c == "w") probe(true);
  else if (c == "e") { parMode = (parMode + 1) % 3; outf("Format: %s\n", PAR_NAME[parMode]); }
  else if (c.startsWith("h")) { decodeMode = false; startHw(c.substring(1).toInt()); }
  else if (c == "d") { decodeMode = true; parMode = 2; startHw(115200); out("Dekoder: wypisuje zmiany wartosci, t = tabela, s = stop\n"); }
  else if (c == "t") printTable();
  else if (c == "s") { flushFrame(); stopDump(); decodeMode = false; out("Stop\n"); }
  else if (c == "i") outf("IP %s, Wi-Fi %d dBm (stan %d, zerwan %lu), dziala %lu s, zrzut: %s\n", WiFi.localIP().toString().c_str(),
                          WiFi.RSSI(), (int)WiFi.status(), (unsigned long)wifiDrops, (unsigned long)(millis() / 1000), dumping ? "tak" : "nie");
  else if (c == "n") {
    int n = WiFi.scanNetworks();
    outf("Sieci: %d\n", n);
    for (int i = 0; i < n; i++)
      if (WiFi.SSID(i) == WIFI_SSID) outf("  nasza: kanal %d, %d dBm, BSSID %s, szyfr %d\n", WiFi.channel(i), WiFi.RSSI(i), WiFi.BSSIDstr(i).c_str(), WiFi.encryptionType(i));
    WiFi.scanDelete();
  }
  else if (c.startsWith("b")) startDump(c.substring(1).toInt());
  else if (c.startsWith("l")) trace(c.substring(1).toInt());
  else out("Komendy: d | t | p | w | l<sekundy> | h<predkosc> | b<predkosc> | e | s | i\n");
}

void readCmds(Stream& in, String& buf) {
  while (in.available()) {
    char ch = in.read();
    if (ch == '\n' || ch == '\r') { handle(buf); buf = ""; }
    else if (buf.length() < 32) buf += ch;
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_RX, INPUT);
  delay(200);
  Serial.println("\neLider sniffer Wi-Fi");
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setSleepMode(WIFI_NONE_SLEEP);      // bez uśpienia radia - stabilniejsze połączenie
  WiFi.setAutoReconnect(true);
  WiFi.hostname(HOSTNAME);
  wifiConnectBest();
  uint32_t t = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t < 20000) { delay(250); Serial.print('.'); }
  if (WiFi.status() == WL_CONNECTED) Serial.printf("\nPolaczono, IP %s\n", WiFi.localIP().toString().c_str());
  else Serial.println("\nBrak Wi-Fi - sprawdz nazwe i haslo. Dziala dalej przez USB.");
  MDNS.begin(HOSTNAME);
  ArduinoOTA.setHostname(HOSTNAME);
  ArduinoOTA.setPassword(OTA_PASS);
  ArduinoOTA.onStart([]() { stopDump(); });
  ArduinoOTA.begin();
  server.begin();
  server.setNoDelay(true);
}

// Mesh nadaje tę samą nazwę z kilku punktów i potrafi „przerzucać” klienta.
// Łączymy się wprost z najsilniejszym punktem (BSSID + kanał), bez szukania od nowa przez ESP.
void wifiConnectBest() {
  int n = WiFi.scanNetworks();
  int best = -1;
  for (int i = 0; i < n; i++)
    if (WiFi.SSID(i) == WIFI_SSID && (best < 0 || WiFi.RSSI(i) > WiFi.RSSI(best))) best = i;
  if (best >= 0) {
    uint8_t bssid[6]; memcpy(bssid, WiFi.BSSID(best), 6);
    int ch = WiFi.channel(best);
    Serial.printf("Punkt %s, kanal %d, %d dBm\n", WiFi.BSSIDstr(best).c_str(), ch, WiFi.RSSI(best));
    WiFi.scanDelete();
    WiFi.begin(WIFI_SSID, WIFI_PASS, ch, bssid);
  } else {
    WiFi.scanDelete();
    WiFi.begin(WIFI_SSID, WIFI_PASS);
  }
}

// Gdy Wi-Fi zniknie na dłużej niż 15 s - zaczyna łączenie od nowa (ESP sam często nie wraca).
void wifiWatch() {
  if (WiFi.status() == WL_CONNECTED) { wifiLostMs = 0; return; }
  if (!wifiLostMs) { wifiLostMs = millis(); wifiDrops++; return; }
  if (millis() - wifiLostMs > 15000UL) {
    WiFi.disconnect();
    wifiConnectBest();
    wifiLostMs = millis();
  }
}

void loop() {
  wifiWatch();
  ArduinoOTA.handle();
  MDNS.update();
  if (server.hasClient()) {
    if (client && client.connected()) client.stop();
    client = server.accept();
    client.print("eLider sniffer. Komendy: d | t | p | w | l<sekundy> | h<predkosc> | b<predkosc> | e | s | i\r\n");
  }
  if (!hwDump) readCmds(Serial, cmdSerial);
  if (client && client.connected()) readCmds(client, cmdNet);

  if (hwDump) {
    while (Serial.available()) {
      if (frameLen >= sizeof(frame) - 1) flushFrame();
      bool err = Serial.hasRxError();
      frame[frameLen] = Serial.read();
      frameErr[frameLen++] = err;
      if (err) hwErrors++;
      lastByteUs = micros();
    }
    if (frameLen && micros() - lastByteUs > gapUs) flushFrame();
    return;
  }
  if (!dumping) return;
  while (bus.available()) {
    if (frameLen >= sizeof(frame)) flushFrame();
    frame[frameLen++] = bus.read();
    lastByteUs = micros();
  }
  if (frameLen && micros() - lastByteUs > gapUs) flushFrame();
}

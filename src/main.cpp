/*
 * Crypto Ticker - ESP32 + pantalla redonda táctil 240x240 (GC9A01 + CST816S)
 *
 *  - Muestra 3 criptomonedas configurables (precio + variación 24h) desde CoinGecko.
 *  - Ajustes táctiles: elegir monedas, divisa, auto-rotación y red WiFi.
 *  - WiFi: escaneo de redes + teclado selector en pantalla, o configuración
 *    desde el móvil (punto de acceso "CryptoTicker" + portal web).
 *
 * Nota: las fuentes de la pantalla solo tienen ASCII, por eso los textos que
 * se dibujan en el display no llevan tildes ni "ñ".
 */
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <vector>
#include "board.h"

// ============================ Ajustes generales ============================
static const char*    AP_NAME            = "CryptoTicker";
// Intervalos de actualización elegibles en Ajustes (segundos). No bajes de 30 s:
// la API gratuita de CoinGecko limita el número de peticiones por minuto.
static const uint16_t REFRESH_OPTS_S[]   = {30, 60, 120, 300, 600, 900};
static const int      NUM_REFRESH_OPTS   = sizeof(REFRESH_OPTS_S) / sizeof(REFRESH_OPTS_S[0]);
static const int      REFRESH_DEFAULT    = 1;       // 60 s
static const uint32_t RETRY_MS           = 15000;   // reintento si falla
static const uint32_t ROTATE_MS          = 8000;    // cambio automático de moneda
static const uint32_t CONNECT_TIMEOUT_MS = 20000;

// Colores (RGB888)
static const uint32_t C_BG    = 0x000000;
static const uint32_t C_FG    = 0xFFFFFF;
static const uint32_t C_GREY  = 0x8A8F98;
static const uint32_t C_DARK  = 0x1C2027;
static const uint32_t C_BTN   = 0x2B313B;
static const uint32_t C_GREEN = 0x16C784;
static const uint32_t C_RED   = 0xEA3943;
static const uint32_t C_ACC   = 0xF7931A;

// Monedas disponibles (id de CoinGecko, símbolo, nombre). Añade las que quieras.
struct Coin { const char* id; const char* sym; const char* name; };
static const Coin COINS[] = {
  {"bitcoin",          "BTC",  "Bitcoin"},
  {"ethereum",         "ETH",  "Ethereum"},
  {"solana",           "SOL",  "Solana"},
  {"binancecoin",      "BNB",  "BNB"},
  {"ripple",           "XRP",  "XRP"},
  {"cardano",          "ADA",  "Cardano"},
  {"dogecoin",         "DOGE", "Dogecoin"},
  {"tron",             "TRX",  "TRON"},
  {"the-open-network", "TON",  "Toncoin"},
  {"avalanche-2",      "AVAX", "Avalanche"},
  {"chainlink",        "LINK", "Chainlink"},
  {"polkadot",         "DOT",  "Polkadot"},
  {"litecoin",         "LTC",  "Litecoin"},
  {"bitcoin-cash",     "BCH",  "Bitcoin Cash"},
  {"stellar",          "XLM",  "Stellar"},
  {"monero",           "XMR",  "Monero"},
  {"sui",              "SUI",  "Sui"},
  {"near",             "NEAR", "NEAR"},
  {"uniswap",          "UNI",  "Uniswap"},
  {"shiba-inu",        "SHIB", "Shiba Inu"},
  {"pepe",             "PEPE", "Pepe"},
};
static const int NUM_COINS = sizeof(COINS) / sizeof(COINS[0]);

static const char* FIATS[] = {"usd", "eur", "mxn", "ars", "clp", "brl", "gbp"};
static const int NUM_FIATS = sizeof(FIATS) / sizeof(FIATS[0]);

// Juegos de caracteres para escribir la clave WiFi
static const char* CHARSETS[] = {
  "abcdefghijklmnopqrstuvwxyz",
  "ABCDEFGHIJKLMNOPQRSTUVWXYZ",
  "0123456789",
  " !@#$%&*-_.,?+=/:;()'\"<>[]{}^~`|\\",
};
static const char* MODE_LBL[] = {"abc", "ABC", "123", "#+="};

// ================================ Estado ===================================
enum Screen { SCR_MAIN, SCR_MENU, SCR_COINS, SCR_WIFI_LIST, SCR_WIFI_PASS, SCR_PORTAL };
static Screen screen = SCR_MAIN;
static bool needRedraw = true;

static LGFX tft;
static LGFX_Sprite canvas(&tft);
static bool useSprite = false;
static Preferences prefs;
static DNSServer dns;
static WebServer web(80);

// Configuración persistente
static int    coinSel[3] = {0, 1, 2};
static int    fiatIdx    = 0;
static bool   autoRotate = true;
static int    refreshIdx = REFRESH_DEFAULT;
static String savedSsid, savedPass;

static uint32_t refreshMs() { return (uint32_t)REFRESH_OPTS_S[refreshIdx] * 1000UL; }
static String refreshLabel() {
  uint16_t s = REFRESH_OPTS_S[refreshIdx];
  return s < 60 ? String(s) + " s" : String(s / 60) + " min";
}

struct Quote { double price = 0; double change = 0; bool valid = false; };
static Quote    quotes[3];
static int      curCoin     = 0;
static uint32_t nextFetchAt = 0;
static uint32_t lastRotate  = 0;
static bool     lastConn    = false;

struct WifiItem { String ssid; int rssi; bool open; uint8_t kind; };  // kind: 0 red, 1 portal, 2 reescanear
static std::vector<WifiItem> wifiItems;
static int wifiScroll = 0;

static String passSsid, passText;
static int    passMode = 0;
static int    passIdx[4] = {0, 0, 0, 0};

static bool     portalGot = false;
static String   portalSsid, portalPass;
static uint32_t portalGotAt = 0;

// ============================ Utilidades UI ================================
struct Rect {
  int x, y, w, h;
  bool hit(int px, int py, int m = 5) const {
    return px >= x - m && px < x + w + m && py >= y - m && py < y + h + m;
  }
  int cx() const { return x + w / 2; }
  int cy() const { return y + h / 2; }
};

static inline LovyanGFX& G() { return useSprite ? (LovyanGFX&)canvas : (LovyanGFX&)tft; }
static void beginFrame() { G().fillScreen(C_BG); }
static void endFrame() { if (useSprite) canvas.pushSprite(0, 0); }

static void text(const String& s, int x, int y, const lgfx::IFont* f, uint32_t col,
                 uint8_t datum = middle_center) {
  auto& g = G();
  g.setFont(f);
  g.setTextColor(col);
  g.setTextDatum(datum);
  g.drawString(s.c_str(), x, y);
}

static String fitText(const String& s, int maxW, const lgfx::IFont* f) {
  auto& g = G();
  g.setFont(f);
  if (g.textWidth(s.c_str()) <= maxW) return s;
  String t = s;
  while (t.length() > 1 && g.textWidth((t + "..").c_str()) > maxW) t.remove(t.length() - 1);
  return t + "..";
}

static void button(const Rect& r, const String& label, uint32_t bg = C_BTN, uint32_t fg = C_FG,
                   const lgfx::IFont* f = &fonts::FreeSans9pt7b) {
  G().fillRoundRect(r.x, r.y, r.w, r.h, r.h / 2 > 12 ? 12 : r.h / 2, bg);
  text(label, r.cx(), r.cy(), f, fg);
}

// dir: -1 izq, 1 der, -2 arriba, 2 abajo
static void arrowBtn(const Rect& r, int dir) {
  auto& g = G();
  g.fillRoundRect(r.x, r.y, r.w, r.h, 8, C_BTN);
  int cx = r.cx(), cy = r.cy();
  switch (dir) {
    case -1: g.fillTriangle(cx - 5, cy, cx + 4, cy - 8, cx + 4, cy + 8, C_FG); break;
    case  1: g.fillTriangle(cx + 5, cy, cx - 4, cy - 8, cx - 4, cy + 8, C_FG); break;
    case -2: g.fillTriangle(cx, cy - 5, cx - 8, cy + 4, cx + 8, cy + 4, C_FG); break;
    case  2: g.fillTriangle(cx, cy + 5, cx - 8, cy - 4, cx + 8, cy - 4, C_FG); break;
  }
}

// Arco centrado en pantalla; 0 grados = derecha, sentido horario. Maneja el paso por 360.
static void arcSweep(int rOut, int rIn, float a0, float sweep, uint32_t col) {
  while (a0 < 0) a0 += 360;
  while (a0 >= 360) a0 -= 360;
  float a1 = a0 + sweep;
  if (a1 <= 360) {
    G().fillArc(120, 120, rOut, rIn, a0, a1, col);
  } else {
    G().fillArc(120, 120, rOut, rIn, a0, 360, col);
    G().fillArc(120, 120, rOut, rIn, 0, a1 - 360, col);
  }
}
static void ringArc(float a0, float sweep, uint32_t col) { arcSweep(119, 113, a0, sweep, col); }

static String fiatUpper() { String f = FIATS[fiatIdx]; f.toUpperCase(); return f; }

static String groupInt(uint64_t v) {
  if (v == 0) return "0";
  String o; int n = 0;
  while (v) {
    if (n && n % 3 == 0) o = String(',') + o;
    o = String(char('0' + v % 10)) + o;
    v /= 10; n++;
  }
  return o;
}

static String fmtPrice(double p) {
  char b[24];
  if (p >= 10000) return groupInt((uint64_t)llround(p));
  if (p >= 1000) {
    uint64_t cents = (uint64_t)llround(p * 100);
    snprintf(b, sizeof b, ".%02u", (unsigned)(cents % 100));
    return groupInt(cents / 100) + b;
  }
  if (p >= 1)    { snprintf(b, sizeof b, "%.2f", p); return b; }
  if (p >= 0.01) { snprintf(b, sizeof b, "%.4f", p); return b; }
  snprintf(b, sizeof b, "%.8f", p);
  return b;
}

static void drawStatus(const String& l1, const String& l2, uint32_t col, int spinAngle = -1) {
  beginFrame();
  if (spinAngle >= 0) {
    G().fillArc(120, 120, 62, 56, 0, 360, C_DARK);
    arcSweep(62, 56, spinAngle, 80, C_ACC);
  }
  text(l1, 120, spinAngle >= 0 ? 120 : 105, &fonts::FreeSansBold12pt7b, col);
  text(fitText(l2, 180, &fonts::FreeSans9pt7b), 120, spinAngle >= 0 ? 200 : 140,
       &fonts::FreeSans9pt7b, C_GREY);
  endFrame();
}

// ============================== Persistencia ===============================
static void loadSettings() {
  prefs.begin("ticker", false);
  savedSsid  = prefs.getString("ssid", "");
  savedPass  = prefs.getString("pass", "");
  for (int i = 0; i < 3; i++) {
    int v = prefs.getUChar(("c" + String(i)).c_str(), i);
    coinSel[i] = (v < NUM_COINS) ? v : i;
  }
  fiatIdx    = prefs.getUChar("fiat", 0);
  if (fiatIdx >= NUM_FIATS) fiatIdx = 0;
  autoRotate = prefs.getBool("rot", true);
  refreshIdx = prefs.getUChar("ref", REFRESH_DEFAULT);
  if (refreshIdx >= NUM_REFRESH_OPTS) refreshIdx = REFRESH_DEFAULT;
}

static void saveCoins() {
  for (int i = 0; i < 3; i++) prefs.putUChar(("c" + String(i)).c_str(), coinSel[i]);
  prefs.putUChar("fiat", fiatIdx);
}

static void saveWifi(const String& s, const String& p) {
  savedSsid = s; savedPass = p;
  prefs.putString("ssid", s);
  prefs.putString("pass", p);
}

// ================================ Precios ==================================
static bool fetchPrices() {
  if (WiFi.status() != WL_CONNECTED) return false;

  String ids;
  for (int i = 0; i < 3; i++) { if (i) ids += ","; ids += COINS[coinSel[i]].id; }
  String fiat = FIATS[fiatIdx];
  String url  = "https://api.coingecko.com/api/v3/simple/price?ids=" + ids +
                "&vs_currencies=" + fiat + "&include_24hr_change=true";

  WiFiClientSecure client;
  client.setInsecure();               // sin verificar certificado (suficiente para un ticker)
  HTTPClient http;
  http.setTimeout(8000);
  if (!http.begin(client, url)) return false;
  http.addHeader("Accept", "application/json");
  http.setUserAgent("esp32-crypto-ticker");
  int code = http.GET();
  if (code != 200) {
    Serial.printf("[precios] HTTP %d\n", code);
    http.end();
    return false;
  }
  String body = http.getString();
  http.end();

  JsonDocument doc;
  if (deserializeJson(doc, body)) { Serial.println("[precios] JSON invalido"); return false; }

  String chKey = fiat + "_24h_change";
  for (int i = 0; i < 3; i++) {
    JsonVariant c = doc[COINS[coinSel[i]].id];
    if (c.isNull() || c[fiat].isNull()) { quotes[i].valid = false; continue; }
    quotes[i].price  = c[fiat].as<double>();
    quotes[i].change = c[chKey] | 0.0;
    quotes[i].valid  = true;
  }
  Serial.println("[precios] actualizados");
  return true;
}

// =============================== Pantallas =================================
// --- Principal ---
static void drawMain() {
  auto& g = G();
  beginFrame();
  const Coin& c = COINS[coinSel[curCoin]];
  const Quote& q = quotes[curCoin];
  bool conn = WiFi.status() == WL_CONNECTED;
  uint32_t acc = !q.valid ? C_GREY : (q.change >= 0 ? C_GREEN : C_RED);

  // Aro exterior: el arco de color crece con la variación 24h (lleno = 10%)
  g.fillArc(120, 120, 119, 113, 0, 360, C_DARK);
  if (q.valid) {
    float sweep = fabs(q.change) / 10.0f * 360.0f;
    sweep = constrain(sweep, 4.0f, 360.0f);
    ringArc(q.change >= 0 ? 270 : 270 - sweep, sweep, acc);
  }

  // Icono de menú
  for (int i = 0; i < 3; i++) g.fillRoundRect(110, 20 + i * 6, 20, 3, 1, C_GREY);

  text(c.name, 120, 56, &fonts::FreeSans9pt7b, C_GREY);
  text(c.sym, 120, 84, &fonts::FreeSansBold18pt7b, C_FG);

  String p = q.valid ? fmtPrice(q.price) : String("--");
  const lgfx::IFont* pf[] = {&fonts::FreeSansBold24pt7b, &fonts::FreeSansBold18pt7b,
                             &fonts::FreeSansBold12pt7b};
  for (int i = 0; i < 3; i++) {
    g.setFont(pf[i]);
    if (g.textWidth(p.c_str()) <= 196 || i == 2) { text(p, 120, 124, pf[i], C_FG); break; }
  }

  if (conn) text(fiatUpper(), 120, 158, &fonts::FreeSans9pt7b, C_GREY);
  else      text("Sin WiFi", 120, 158, &fonts::FreeSans9pt7b, C_RED);

  if (q.valid) {
    char b[16];
    snprintf(b, sizeof b, "%+.2f%%", q.change);
    g.setFont(&fonts::FreeSansBold12pt7b);
    int w = g.textWidth(b);
    int x0 = 120 - (w + 18) / 2, cy = 186;
    if (q.change >= 0) g.fillTriangle(x0, cy + 5, x0 + 12, cy + 5, x0 + 6, cy - 6, acc);
    else               g.fillTriangle(x0, cy - 5, x0 + 12, cy - 5, x0 + 6, cy + 6, acc);
    text(b, x0 + 18, cy, &fonts::FreeSansBold12pt7b, acc, middle_left);
  } else if (conn) {
    text("Cargando...", 120, 186, &fonts::FreeSans9pt7b, C_GREY);
  }

  for (int i = 0; i < 3; i++) g.fillCircle(106 + i * 14, 214, 4, i == curCoin ? C_FG : C_BTN);
  endFrame();
}

static void gotoMain() { screen = SCR_MAIN; lastRotate = millis(); needRedraw = true; }

// --- Menú de ajustes ---
static const Rect M_COINS{40, 46, 160, 32};
static const Rect M_WIFI {40, 84, 160, 32};
static const Rect M_ROT  {40, 122, 160, 32};
static const Rect M_REF  {40, 160, 160, 32};
static const Rect M_BACK {78, 198, 84, 26};

static void drawMenu() {
  beginFrame();
  text("Ajustes", 120, 26, &fonts::FreeSansBold9pt7b, C_FG);
  button(M_COINS, "Monedas");
  String w = (WiFi.status() == WL_CONNECTED) ? WiFi.SSID() : String("sin conectar");
  button(M_WIFI, fitText("WiFi: " + w, 148, &fonts::FreeSans9pt7b));
  button(M_ROT, autoRotate ? "Auto-rotar: SI" : "Auto-rotar: NO");
  button(M_REF, "Actualizar: " + refreshLabel());
  button(M_BACK, "Volver", C_ACC, C_BG);
  endFrame();
}

// --- Selección de monedas ---
static int  rowY(int i) { return 66 + i * 36; }
static Rect rowL(int i) { return Rect{28, rowY(i) - 15, 40, 30}; }
static Rect rowR(int i) { return Rect{172, rowY(i) - 15, 40, 30}; }
static const Rect C_OK{80, 196, 80, 28};

static void drawCoins() {
  beginFrame();
  text("Monedas", 120, 30, &fonts::FreeSansBold12pt7b, C_FG);
  for (int i = 0; i < 4; i++) {
    arrowBtn(rowL(i), -1);
    arrowBtn(rowR(i), 1);
    if (i < 3) {
      text(String(i + 1), 78, rowY(i), &fonts::FreeSans9pt7b, C_GREY);
      text(COINS[coinSel[i]].sym, 124, rowY(i), &fonts::FreeSansBold12pt7b, C_FG);
    } else {
      text(fiatUpper(), 120, rowY(i), &fonts::FreeSansBold12pt7b, C_ACC);
    }
  }
  button(C_OK, "OK", C_ACC, C_BG, &fonts::FreeSansBold9pt7b);
  endFrame();
}

// --- Lista de redes WiFi ---
static Rect wifiRow(int i) { return Rect{26, 46 + i * 36, 182, 32}; }
static const Rect W_UP  {210, 84, 24, 32};
static const Rect W_DN  {210, 124, 24, 32};
static const Rect W_BACK{80, 194, 80, 28};

static void scanWifi() {
  drawStatus("Buscando redes", "un momento...", C_FG);
  if (WiFi.status() != WL_CONNECTED) WiFi.disconnect();
  if (WiFi.getMode() == WIFI_OFF) WiFi.mode(WIFI_STA);
  int n = WiFi.scanNetworks();
  wifiItems.clear();
  wifiItems.push_back({"Config. desde movil", 0, true, 1});
  for (int i = 0; i < n && wifiItems.size() < 25; i++) {
    String s = WiFi.SSID(i);
    if (s.isEmpty()) continue;
    bool dup = false;
    for (auto& it : wifiItems) if (it.kind == 0 && it.ssid == s) { dup = true; break; }
    if (dup) continue;
    wifiItems.push_back({s, (int)WiFi.RSSI(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN, 0});
  }
  WiFi.scanDelete();
  wifiItems.push_back({"Buscar de nuevo", 0, true, 2});
  wifiScroll = 0;
}

static void enterWifiList() {
  scanWifi();
  screen = SCR_WIFI_LIST;
  needRedraw = true;
}

static void drawWifiList() {
  auto& g = G();
  beginFrame();
  text("Redes WiFi", 120, 28, &fonts::FreeSansBold12pt7b, C_FG);
  String cur = (WiFi.status() == WL_CONNECTED) ? WiFi.SSID() : String("");
  for (int i = 0; i < 4; i++) {
    int idx = wifiScroll + i;
    if (idx >= (int)wifiItems.size()) break;
    const WifiItem& it = wifiItems[idx];
    Rect r = wifiRow(i);
    g.fillRoundRect(r.x, r.y, r.w, r.h, 10, C_DARK);
    if (it.kind == 1) { text(it.ssid, r.cx(), r.cy(), &fonts::FreeSans9pt7b, C_ACC); continue; }
    if (it.kind == 2) { text(it.ssid, r.cx(), r.cy(), &fonts::FreeSans9pt7b, C_GREY); continue; }
    uint32_t col = (it.ssid == cur) ? C_GREEN : C_FG;
    text(fitText(it.ssid, 128, &fonts::FreeSans9pt7b), r.x + 10, r.cy(), &fonts::FreeSans9pt7b,
         col, middle_left);
    int bars = it.rssi > -60 ? 3 : (it.rssi > -75 ? 2 : 1);
    int bx = r.x + r.w - 30;
    for (int b = 0; b < 3; b++) {
      int h = 4 + b * 4;
      g.fillRect(bx + b * 6, r.cy() + 6 - h, 4, h, b < bars ? C_FG : C_BTN);
    }
    if (!it.open) g.fillCircle(bx - 8, r.cy(), 2, C_GREY);  // punto = protegida
  }
  if (wifiItems.size() > 4) { arrowBtn(W_UP, -2); arrowBtn(W_DN, 2); }
  button(W_BACK, "Volver");
  endFrame();
}

static void scrollWifi(int d) {
  int maxScroll = max(0, (int)wifiItems.size() - 4);
  wifiScroll = constrain(wifiScroll + d, 0, maxScroll);
  needRedraw = true;
}

// --- Escribir clave WiFi ---
static const Rect P_BOX   {28, 46, 184, 32};
static const Rect P_LEFT  {26, 90, 46, 44};
static const Rect P_CHAR  {76, 90, 88, 44};
static const Rect P_RIGHT {168, 90, 46, 44};
static const Rect P_MODE  {28, 142, 60, 30};
static const Rect P_ADD   {92, 142, 56, 30};
static const Rect P_DEL   {152, 142, 60, 30};
static const Rect P_CANCEL{44, 182, 74, 30};
static const Rect P_OK    {122, 182, 74, 30};

static char passCurChar() { return CHARSETS[passMode][passIdx[passMode]]; }

static void passStep(int d) {
  int n = strlen(CHARSETS[passMode]);
  passIdx[passMode] = (passIdx[passMode] + d + n) % n;
  needRedraw = true;
}

static void drawPass() {
  auto& g = G();
  beginFrame();
  text(fitText(passSsid, 150, &fonts::FreeSans9pt7b), 120, 30, &fonts::FreeSans9pt7b, C_GREY);

  g.fillRoundRect(P_BOX.x, P_BOX.y, P_BOX.w, P_BOX.h, 8, C_DARK);
  String shown = passText + "_";
  g.setFont(&fonts::FreeSans12pt7b);
  bool cut = false;
  while (shown.length() > 1 && g.textWidth(shown.c_str()) > P_BOX.w - 20) { shown.remove(0, 1); cut = true; }
  if (cut) shown = ".." + shown.substring(2);
  text(shown, P_BOX.cx(), P_BOX.cy(), &fonts::FreeSans12pt7b, C_FG);

  arrowBtn(P_LEFT, -1);
  arrowBtn(P_RIGHT, 1);
  char ch = passCurChar();
  if (ch == ' ') text("espacio", P_CHAR.cx(), P_CHAR.cy(), &fonts::FreeSans9pt7b, C_ACC);
  else           text(String(ch), P_CHAR.cx(), P_CHAR.cy(), &fonts::FreeSansBold24pt7b, C_ACC);

  button(P_MODE, MODE_LBL[passMode]);
  button(P_ADD, "+", C_BTN, C_FG, &fonts::FreeSansBold12pt7b);
  button(P_DEL, "Borrar");
  button(P_CANCEL, "Salir");
  button(P_OK, "Unir", C_ACC, C_BG, &fonts::FreeSansBold9pt7b);
  endFrame();
}

// --- Configuración desde el móvil (portal) ---
static const Rect PT_CANCEL{70, 184, 100, 30};

static void drawPortal() {
  beginFrame();
  text("Desde el movil", 120, 36, &fonts::FreeSansBold12pt7b, C_FG);
  text("1. Conectate a la red", 120, 72, &fonts::FreeSans9pt7b, C_GREY);
  text(AP_NAME, 120, 96, &fonts::FreeSansBold12pt7b, C_ACC);
  text("2. Abre en el navegador", 120, 128, &fonts::FreeSans9pt7b, C_GREY);
  text(WiFi.softAPIP().toString(), 120, 152, &fonts::FreeSansBold12pt7b, C_ACC);
  button(PT_CANCEL, "Cancelar");
  endFrame();
}

static String htmlEsc(const String& s) {
  String o;
  for (unsigned i = 0; i < s.length(); i++) {
    char c = s[i];
    switch (c) {
      case '&':  o += "&amp;";  break;
      case '<':  o += "&lt;";   break;
      case '>':  o += "&gt;";   break;
      case '"':  o += "&quot;"; break;
      case '\'': o += "&#39;";  break;
      default:   o += c;
    }
  }
  return o;
}

static const char PAGE_HEAD[] PROGMEM = R"(<!DOCTYPE html><html lang="es"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Crypto Ticker WiFi</title>
<style>body{font-family:system-ui,sans-serif;background:#111;color:#eee;max-width:420px;margin:auto;padding:24px}
input,button{width:100%;padding:12px;margin:6px 0 14px;border-radius:8px;border:1px solid #444;background:#222;color:#eee;font-size:16px;box-sizing:border-box}
button{background:#f7931a;color:#000;font-weight:bold;border:0}label{font-size:14px;color:#aaa}</style></head><body>)";

static void handleRoot() {
  String h = FPSTR(PAGE_HEAD);
  h += "<h2>Conectar Crypto Ticker a WiFi</h2><form method='POST' action='/save'>"
       "<label>Red (elige o escribe)</label><input name='ssid' list='nets' required autocomplete='off'>"
       "<datalist id='nets'>";
  for (auto& it : wifiItems) if (it.kind == 0) h += "<option value='" + htmlEsc(it.ssid) + "'>";
  h += "</datalist><label>Contraseña</label><input name='pass' type='password'>"
       "<button type='submit'>Guardar y conectar</button></form></body></html>";
  web.send(200, "text/html; charset=utf-8", h);
}

static void handleSave() {
  String s = web.arg("ssid");
  s.trim();
  if (s.isEmpty()) { web.send(400, "text/plain; charset=utf-8", "Falta el nombre de la red"); return; }
  portalSsid = s;
  portalPass = web.arg("pass");
  String h = FPSTR(PAGE_HEAD);
  h += "<h2>Listo</h2><p>El dispositivo se está conectando a <b>" + htmlEsc(s) +
       "</b>. Mira la pantalla para ver el resultado.</p></body></html>";
  web.send(200, "text/html; charset=utf-8", h);
  portalGot = true;
  portalGotAt = millis();
}

static void startPortal() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_NAME);
  delay(100);
  dns.start(53, "*", WiFi.softAPIP());
  web.begin();
  screen = SCR_PORTAL;
  needRedraw = true;
}

static void stopPortal() {
  web.stop();
  dns.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
}

// ================================ WiFi =====================================
static bool connectWifi(const String& ssid, const String& pass) {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);
  WiFi.begin(ssid.c_str(), pass.c_str());
  uint32_t t0 = millis();
  int a = 0;
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < CONNECT_TIMEOUT_MS) {
    if (WiFi.status() == WL_CONNECT_FAILED && millis() - t0 > 4000) break;
    drawStatus("Conectando", ssid, C_FG, a);
    a = (a + 24) % 360;
    delay(60);
  }
  return WiFi.status() == WL_CONNECTED;
}

static void restoreSavedWifi() {
  if (WiFi.status() != WL_CONNECTED && savedSsid.length()) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(savedSsid.c_str(), savedPass.c_str());
  }
}

// Intenta conectar a una red nueva; si funciona la guarda.
static void applyNewWifi(const String& ssid, const String& pass, bool backToPass) {
  if (connectWifi(ssid, pass)) {
    saveWifi(ssid, pass);
    drawStatus("Conectado", WiFi.localIP().toString(), C_GREEN);
    delay(1200);
    nextFetchAt = millis();
    gotoMain();
  } else {
    drawStatus("No se pudo", "revisa la clave o la senal", C_RED);
    delay(1800);
    if (ssid != savedSsid) restoreSavedWifi();
    screen = backToPass ? SCR_WIFI_PASS : SCR_WIFI_LIST;
    needRedraw = true;
  }
}

// ================================= Táctil ==================================
struct TouchState {
  bool down = false;
  int sx = 0, sy = 0, lx = 0, ly = 0;
  uint32_t t0 = 0, lastSeen = 0;
  bool consumed = false;
  int repeatDir = 0;
  uint32_t repeatAt = 0;
} tch;

static void onPress(int x, int y) {
  if (screen == SCR_WIFI_PASS) {
    int d = P_LEFT.hit(x, y) ? -1 : (P_RIGHT.hit(x, y) ? 1 : 0);
    if (d) {
      passStep(d);
      tch.consumed = true;
      tch.repeatDir = d;
      tch.repeatAt = millis() + 450;
    }
  }
}

static void onHold(uint32_t now) {
  // Mantener pulsado en la pantalla principal -> menú
  if (screen == SCR_MAIN && !tch.consumed && now - tch.t0 > 900 &&
      abs(tch.lx - tch.sx) < 20 && abs(tch.ly - tch.sy) < 20) {
    tch.consumed = true;
    screen = SCR_MENU;
    needRedraw = true;
  }
  // Repetición al mantener las flechas del selector de caracteres
  if (tch.repeatDir && (int32_t)(now - tch.repeatAt) >= 0) {
    passStep(tch.repeatDir);
    tch.repeatAt = now + 90;
  }
}

static void nextCoin(int d) {
  curCoin = (curCoin + d + 3) % 3;
  lastRotate = millis();
  needRedraw = true;
}

// h: +1 = deslizar a la izquierda (siguiente). v: +1 = deslizar hacia arriba
static void onSwipe(int h, int v) {
  if (screen == SCR_MAIN && h) nextCoin(h);
  else if (screen == SCR_WIFI_LIST && v) scrollWifi(v * 3);
  else if (screen == SCR_MAIN && v < 0) { screen = SCR_MENU; needRedraw = true; }  // bajar = menú
}

static void onTap(int x, int y) {
  switch (screen) {
    case SCR_MAIN:
      if (y < 60)        { screen = SCR_MENU; needRedraw = true; }
      else if (x < 90)   nextCoin(-1);
      else if (x > 150)  nextCoin(1);
      break;

    case SCR_MENU:
      if (M_COINS.hit(x, y, 2))     { screen = SCR_COINS; needRedraw = true; }
      else if (M_WIFI.hit(x, y, 2)) enterWifiList();
      else if (M_ROT.hit(x, y, 2))  { autoRotate = !autoRotate; prefs.putBool("rot", autoRotate); needRedraw = true; }
      else if (M_REF.hit(x, y, 2)) {
        refreshIdx = (refreshIdx + 1) % NUM_REFRESH_OPTS;
        prefs.putUChar("ref", refreshIdx);
        nextFetchAt = millis() + refreshMs();
        needRedraw = true;
      }
      else if (M_BACK.hit(x, y, 2)) gotoMain();
      break;

    case SCR_COINS:
      for (int i = 0; i < 4; i++) {
        int d = rowL(i).hit(x, y, 2) ? -1 : (rowR(i).hit(x, y, 2) ? 1 : 0);
        if (!d) continue;
        if (i < 3) coinSel[i] = (coinSel[i] + d + NUM_COINS) % NUM_COINS;
        else       fiatIdx = (fiatIdx + d + NUM_FIATS) % NUM_FIATS;
        needRedraw = true;
      }
      if (C_OK.hit(x, y)) {
        saveCoins();
        for (auto& q : quotes) q.valid = false;
        nextFetchAt = millis();
        gotoMain();
      }
      break;

    case SCR_WIFI_LIST: {
      if (W_BACK.hit(x, y, 2)) { restoreSavedWifi(); screen = SCR_MENU; needRedraw = true; break; }
      if (wifiItems.size() > 4) {
        if (W_UP.hit(x, y, 2)) { scrollWifi(-1); break; }
        if (W_DN.hit(x, y, 2)) { scrollWifi(1); break; }
      }
      for (int i = 0; i < 4; i++) {
        int idx = wifiScroll + i;
        if (idx >= (int)wifiItems.size() || !wifiRow(i).hit(x, y, 1)) continue;
        WifiItem it = wifiItems[idx];
        if (it.kind == 1)      startPortal();
        else if (it.kind == 2) enterWifiList();
        else if (it.open)      applyNewWifi(it.ssid, "", false);
        else {
          passSsid = it.ssid;
          passText = (it.ssid == savedSsid) ? savedPass : String("");
          screen = SCR_WIFI_PASS;
          needRedraw = true;
        }
        break;
      }
      break;
    }

    case SCR_WIFI_PASS:
      if (P_CHAR.hit(x, y, 0) || P_ADD.hit(x, y, 2)) { if (passText.length() < 63) passText += passCurChar(); needRedraw = true; }
      else if (P_MODE.hit(x, y, 2))   { passMode = (passMode + 1) % 4; needRedraw = true; }
      else if (P_DEL.hit(x, y, 2))    { if (passText.length()) passText.remove(passText.length() - 1); needRedraw = true; }
      else if (P_CANCEL.hit(x, y, 2)) { screen = SCR_WIFI_LIST; needRedraw = true; }
      else if (P_OK.hit(x, y, 2))     applyNewWifi(passSsid, passText, true);
      break;

    case SCR_PORTAL:
      if (PT_CANCEL.hit(x, y)) { stopPortal(); restoreSavedWifi(); enterWifiList(); }
      break;
  }
}

static void pollTouch() {
  int32_t x, y;
  uint32_t now = millis();
  if (tft.getTouch(&x, &y)) {
    if (!tch.down) {
      tch.down = true;
      tch.sx = tch.lx = x;
      tch.sy = tch.ly = y;
      tch.t0 = now;
      tch.consumed = false;
      tch.repeatDir = 0;
      onPress(x, y);
    } else {
      tch.lx = x;
      tch.ly = y;
    }
    tch.lastSeen = now;
    onHold(now);
  } else if (tch.down && now - tch.lastSeen > 80) {   // el CST816S da lecturas intermitentes
    tch.down = false;
    tch.repeatDir = 0;
    if (tch.consumed) return;
    int dx = tch.lx - tch.sx, dy = tch.ly - tch.sy;
    if (abs(dx) >= 45 && abs(dx) > abs(dy)) onSwipe(dx < 0 ? 1 : -1, 0);
    else if (abs(dy) >= 45)                 onSwipe(0, dy < 0 ? 1 : -1);
    else                                    onTap(tch.sx, tch.sy);
  }
}

// ============================== setup / loop ===============================
void setup() {
  Serial.begin(115200);
  tft.init();
  tft.setBrightness(200);
  tft.fillScreen(C_BG);

  // Búfer de pantalla completa para evitar parpadeo (16 bits si hay memoria, si no 8 bits)
  canvas.setPsram(psramFound());
  canvas.setColorDepth(16);
  if (canvas.createSprite(240, 240) && ESP.getFreeHeap() > 90000) {
    useSprite = true;
  } else {
    canvas.deleteSprite();
    canvas.setColorDepth(8);
    useSprite = canvas.createSprite(240, 240) != nullptr;
  }
  Serial.printf("Sprite: %s, heap libre: %u\n", useSprite ? "si" : "no", ESP.getFreeHeap());

  loadSettings();

  WiFi.persistent(false);
  WiFi.setAutoReconnect(true);
  WiFi.mode(WIFI_STA);

  web.on("/", handleRoot);
  web.on("/save", HTTP_POST, handleSave);
  web.onNotFound([]() {   // portal cautivo: cualquier URL lleva al formulario
    web.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/", true);
    web.send(302, "text/plain", "");
  });

  if (savedSsid.length()) {
    connectWifi(savedSsid, savedPass);   // si falla, sigue intentando en segundo plano
    nextFetchAt = millis();
    gotoMain();
  } else {
    enterWifiList();                     // primer arranque: elegir red
  }
}

void loop() {
  pollTouch();
  uint32_t now = millis();

  if (screen == SCR_PORTAL) {
    dns.processNextRequest();
    web.handleClient();
    if (portalGot && now - portalGotAt > 800) {
      portalGot = false;
      stopPortal();
      applyNewWifi(portalSsid, portalPass, false);
    }
  }

  bool conn = WiFi.status() == WL_CONNECTED;
  if (conn != lastConn) {
    lastConn = conn;
    if (conn) nextFetchAt = now;
    if (screen == SCR_MAIN || screen == SCR_MENU) needRedraw = true;
  }

  if (screen == SCR_MAIN) {
    if (conn && (int32_t)(now - nextFetchAt) >= 0 && !tch.down) {
      bool ok = fetchPrices();
      nextFetchAt = millis() + (ok ? refreshMs() : RETRY_MS);
      needRedraw = true;
    }
    if (autoRotate && now - lastRotate > ROTATE_MS && !tch.down) nextCoin(1);
  }

  if (needRedraw) {
    needRedraw = false;
    switch (screen) {
      case SCR_MAIN:      drawMain();     break;
      case SCR_MENU:      drawMenu();     break;
      case SCR_COINS:     drawCoins();    break;
      case SCR_WIFI_LIST: drawWifiList(); break;
      case SCR_WIFI_PASS: drawPass();     break;
      case SCR_PORTAL:    drawPortal();   break;
    }
  }
  delay(10);
}

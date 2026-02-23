#include <Arduino.h>
#include <LiquidCrystal.h>
#include <Arduino_LED_Matrix.h>
#include <WiFiS3.h>
#include <ArduinoHttpClient.h>
#include <ArduinoJson.h>
#include <FspTimer.h>
#include "../include/secrets.h"   // WiFi + Spotify credentials (not in git)

LiquidCrystal lcd(12, 11, 5, 4, 3, 2);
ArduinoLEDMatrix matrix;

// ================= USER CONFIGURATION =================
char ssid[]         = SECRET_SSID;
char password[]     = SECRET_PASS;
char clientId[]     = SECRET_CLIENT_ID;
char clientSecret[] = SECRET_CLIENT_SECRET;
#define SPOTIFY_REFRESH_TOKEN SECRET_REFRESH_TOKEN
#define COUNTRY_CODE "BE"
#define SCOPE        "user-read-currently-playing"
// =======================================================

char accessToken[350]    = "";
char refreshTokenBuf[300] = "";
unsigned long tokenExpiry = 0;
unsigned long lastUpdate  = 0;
#define UPDATE_MS 10000

#define REDIRECT_URI "http://127.0.0.1:8888/callback"
byte frame[8][12];

// ---------- Base64 encoder ----------
void b64encode(const char* in, char* out) {
  const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  int len = strlen(in), outPos = 0;
  for (int i = 0; i < len; i += 3) {
    unsigned int b = (unsigned char)in[i] << 16;
    if (i+1 < len) b |= (unsigned char)in[i+1] << 8;
    if (i+2 < len) b |= (unsigned char)in[i+2];
    out[outPos++] = t[(b >> 18) & 63];
    out[outPos++] = t[(b >> 12) & 63];
    out[outPos++] = (i+1 < len) ? t[(b >> 6) & 63] : '=';
    out[outPos++] = (i+2 < len) ? t[b & 63]        : '=';
  }
  out[outPos] = '\0';
}

// ---------- URL encoder ----------
void urlEncode(const char* in, char* out) {
  while (*in) {
    if (isAlphaNumeric(*in) || *in=='-' || *in=='_' || *in=='.' || *in=='~') {
      *out++ = *in++;
    } else {
      sprintf(out, "%%%02X", (unsigned char)*in++);
      out += 3;
    }
  }
  *out = '\0';
}

// ---------- URL decoder (in-place) ----------
void urlDecode(char* str) {
  char* src = str, *dst = str;
  while (*src) {
    if (*src == '%' && isxdigit(src[1]) && isxdigit(src[2])) {
      char hex[3] = {src[1], src[2], '\0'};
      *dst++ = (char)strtol(hex, NULL, 16);
      src += 3;
    } else {
      *dst++ = *src++;
    }
  }
  *dst = '\0';
}

// ---------- Spotify: exchange auth code for tokens ----------
bool exchangeCode(const char* code) {
  WiFiSSLClient ssl;
  HttpClient http(ssl, "accounts.spotify.com", 443);

  char creds[100], encoded[150], authHdr[180];
  snprintf(creds, sizeof(creds), "%s:%s", clientId, clientSecret);
  b64encode(creds, encoded);
  snprintf(authHdr, sizeof(authHdr), "Basic %s", encoded);

  char encodedRedirect[80];
  urlEncode(REDIRECT_URI, encodedRedirect);

  char body[600];
  snprintf(body, sizeof(body),
    "grant_type=authorization_code&code=%s&redirect_uri=%s",
    code, encodedRedirect);

  http.beginRequest();
  http.post("/api/token");
  http.sendHeader("Content-Type",   "application/x-www-form-urlencoded");
  http.sendHeader("Content-Length", strlen(body));
  http.sendHeader("Authorization",  authHdr);
  http.endRequest();
  http.write((const byte*)body, strlen(body));

  int status = http.responseStatusCode();
  Serial.print("Exchange status: "); Serial.println(status);

  if (status == 200) {
    StaticJsonDocument<768> doc;
    deserializeJson(doc, http.responseBody());
    strncpy(accessToken,      doc["access_token"]  | "", sizeof(accessToken) - 1);
    strncpy(refreshTokenBuf,  doc["refresh_token"] | "", sizeof(refreshTokenBuf) - 1);
    accessToken[sizeof(accessToken) - 1]           = '\0';
    refreshTokenBuf[sizeof(refreshTokenBuf) - 1]   = '\0';
    tokenExpiry = millis() + doc["expires_in"].as<unsigned long>() * 1000UL;
    return strlen(accessToken) > 0;
  }
  return false;
}

// ---------- Spotify: refresh access token ----------
bool doRefresh() {
  WiFiSSLClient ssl;
  ssl.setTimeout(8000);
  HttpClient http(ssl, "accounts.spotify.com", 443);
  http.setTimeout(8000);

  char creds[100], encoded[150], authHdr[180];
  snprintf(creds, sizeof(creds), "%s:%s", clientId, clientSecret);
  b64encode(creds, encoded);
  snprintf(authHdr, sizeof(authHdr), "Basic %s", encoded);

  char body[400];
  snprintf(body, sizeof(body),
    "grant_type=refresh_token&refresh_token=%s", refreshTokenBuf);

  http.beginRequest();
  http.post("/api/token");
  http.sendHeader("Content-Type",   "application/x-www-form-urlencoded");
  http.sendHeader("Content-Length", strlen(body));
  http.sendHeader("Authorization",  authHdr);
  http.endRequest();
  http.write((const byte*)body, strlen(body));

  int status = http.responseStatusCode();
  bool ok = false;
  if (status == 200) {
    StaticJsonDocument<512> doc;
    deserializeJson(doc, http.responseBody());
    strncpy(accessToken, doc["access_token"] | "", sizeof(accessToken) - 1);
    accessToken[sizeof(accessToken) - 1] = '\0';
    tokenExpiry = millis() + doc["expires_in"].as<unsigned long>() * 1000UL;
    const char* nr = doc["refresh_token"];
    if (nr && strlen(nr) > 0) {
      strncpy(refreshTokenBuf, nr, sizeof(refreshTokenBuf) - 1);
      refreshTokenBuf[sizeof(refreshTokenBuf) - 1] = '\0';
    }
    ok = strlen(accessToken) > 0;
  } else {
    http.responseBody(); // drain so connection can close cleanly
  }
  ssl.stop();
  return ok;
}

// ---------- LED matrix (timer-driven, runs during blocking calls) ----------
static float dotX = 0, dotY = 0;
static float dotDX = 1, dotDY = 1;
FspTimer dot_timer;

void dot_timer_isr(timer_callback_args_t __attribute__((unused)) *p_args) {
  dotX += dotDX;
  dotY += dotDY;

  if      (dotX <= 0)  { dotX = 0;  dotDX =  1; }
  else if (dotX >= 11) { dotX = 11; dotDX = -1; }
  if      (dotY <= 0)  { dotY = 0;  dotDY =  1; }
  else if (dotY >= 7)  { dotY = 7;  dotDY = -1; }

  memset(frame, 0, sizeof(frame));
  frame[(int)dotY][(int)dotX] = 1;
  matrix.renderBitmap(frame, 8, 12);
}

void startDotAnimation() {
  uint8_t timer_type = GPT_TIMER;
  int8_t tindex = FspTimer::get_available_timer(timer_type);
  if (tindex < 0) {
    timer_type = AGT_TIMER;
    tindex = FspTimer::get_available_timer(timer_type);
  }
  // 12.5 Hz  →  80 ms per step, matching the original delay(80)
  dot_timer.begin(TIMER_MODE_PERIODIC, timer_type, tindex, 12.5f, 0.0f, dot_timer_isr);
  dot_timer.setup_overflow_irq();
  dot_timer.open();
  dot_timer.start();
}

// Show "..." on the LCD while the Spotify fetch is in progress
void showSpotifyCheckingDots() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("...");
}

// ---------- OAuth2 authorization flow (one-time, manual code entry) ----------
void doOAuthFlow() {
  char authUrl[450];
  snprintf(authUrl, sizeof(authUrl),
    "https://accounts.spotify.com/authorize"
    "?client_id=%s&response_type=code&redirect_uri=" REDIRECT_URI "&scope=%s",
    clientId, SCOPE);

  lcd.setCursor(0, 0);
  lcd.print("See Serial Mon.");

  Serial.println("\n=== Spotify Authorization ===");
  Serial.println("Step 1: In Spotify Dashboard > App Settings, add this redirect URI:");
  Serial.println("  " REDIRECT_URI);
  Serial.println("Step 2: Open this URL in your browser:");
  Serial.println(authUrl);
  Serial.println("Step 3: Authorize, then copy the 'code' value from the URL bar.");
  Serial.println("  (URL will look like: http://localhost?code=XXXXXX&state=...)");
  Serial.println("Step 4: Paste the code here and press Enter:");

  // Wait for user to paste the code into Serial Monitor
  char code[300] = "";
  int idx = 0;
  while (true) {
    if (Serial.available()) {
      char c = Serial.read();
      if (c == '\n' || c == '\r') {
        if (idx > 0) break;       // got a full line
      } else if (idx < (int)sizeof(code) - 1) {
        code[idx++] = c;
      }
    }
    // dot animation handled by timer ISR
  }
  code[idx] = '\0';
  urlDecode(code);

  Serial.print("Exchanging code... ");
  lcd.clear();
  lcd.print("Exchanging...");

  if (exchangeCode(code)) {
    Serial.println("OK");
    lcd.clear();
    lcd.print("Auth OK!");
  } else {
    Serial.println("FAILED");
    lcd.clear();
    lcd.print("Auth failed!");
  }
}

// ---------- Spotify: get currently playing ----------
void updateTrack() {
  // Reconnect WiFi if it dropped
  if (WiFi.status() != WL_CONNECTED) {
    lcd.clear(); lcd.print("WiFi lost...");
    WiFi.begin(ssid, password);
    unsigned long t = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t < 15000UL) { /* dot by ISR */ }
    if (WiFi.status() != WL_CONNECTED) return;
  }

  // Refresh token only if it has been set and is about to expire
  if (tokenExpiry > 0 && millis() + 60000UL >= tokenExpiry) doRefresh();

  WiFiSSLClient ssl;
  ssl.setTimeout(8000);
  HttpClient http(ssl, "api.spotify.com", 443);
  http.setTimeout(8000);

  char authHdr[380];
  snprintf(authHdr, sizeof(authHdr), "Bearer %s", accessToken);

  Serial.println("Connecting to Spotify...");
  http.beginRequest();
  http.get("/v1/me/player/currently-playing?market=" COUNTRY_CODE);
  http.sendHeader("Authorization", authHdr);
  http.endRequest();

  int status = http.responseStatusCode();
  

  if (status == 200) {
    StaticJsonDocument<96> filter;
    filter["item"]["name"] = true;
    filter["item"]["artists"][0]["name"] = true;

    StaticJsonDocument<512> doc;
    deserializeJson(doc, http.responseBody(),
                    DeserializationOption::Filter(filter));

    lcd.setCursor(0, 0);
    lcd.print(doc["item"]["name"].as<const char*>());
    lcd.setCursor(0, 1);
    lcd.print(doc["item"]["artists"][0]["name"].as<const char*>());
  } else if (status == 204) {
    http.responseBody(); // drain
    lcd.clear();
    lcd.print("Nothing playing");
  } else if (status == -3) {
    lcd.print("Timeout...");
  } else {
    http.responseBody(); // drain
    lcd.clear();
    lcd.print("API error: ");
    lcd.print(status);
  }
  ssl.stop();
  Serial.println("Clear SSL to Spotify...");
}

// ---------- Setup / Loop ----------
void setup() {
  Serial.begin(9600);
  lcd.begin(16, 2);
  matrix.begin();
  startDotAnimation();   // dot now bounces independently via ISR

  Serial.println("Connecting to WiFi...");
  lcd.print("Connecting WiFi");
  WiFi.begin(ssid, password);

  while (WiFi.status() != WL_CONNECTED) {
    Serial.print("WiFi status: ");
    Serial.println(WiFi.status());
    delay(80);           // pace the status prints; dot runs via ISR
  }
  while (WiFi.localIP() == IPAddress(0, 0, 0, 0)) delay(500);

  Serial.print("IP: ");
  Serial.println(WiFi.localIP());

  // If a refresh token is hardcoded, use it directly (skip OAuth flow)
  if (strlen(SPOTIFY_REFRESH_TOKEN) > 0) {
    strncpy(refreshTokenBuf, SPOTIFY_REFRESH_TOKEN, sizeof(refreshTokenBuf) - 1);
    refreshTokenBuf[sizeof(refreshTokenBuf) - 1] = '\0';
    lcd.clear();
    lcd.print("Getting token...");
    if (doRefresh()) {
      lcd.clear(); lcd.print("Spotify Ready!");
      Serial.println("Token refreshed OK");
    } else {
      lcd.clear(); lcd.print("Token failed!");
      Serial.println("Token refresh failed");
    }
  } else {
    // No token yet — run the OAuth flow (requires get_spotify_token.py first)
    Serial.println("No refresh token set.");
    Serial.println("Run get_spotify_token.py on your PC, then paste the token");
    Serial.println("into #define SPOTIFY_REFRESH_TOKEN in main.cpp");
    lcd.clear(); lcd.print("Run py script!");
    while (true) { /* dot by ISR; halt until token is configured */ }
  }
  delay(1000);
}

void loop() {
  if (millis() - lastUpdate > UPDATE_MS) {
    showSpotifyCheckingDots();   // show "..." on LCD while fetching
    updateTrack();
    lastUpdate = millis();
  }
  // dot animation handled by timer ISR — no delay needed here
}

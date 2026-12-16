// Desk buddy - stage 5: album cover, mood faces, look-around eyes, reactions, idle clock
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <SPI.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include <U8g2lib.h>
#include <JPEGDEC.h>
#include "secrets.h"

// ---------- pins ----------
#define TFT_SCK   12
#define TFT_MISO  13
#define TFT_MOSI  11
#define TFT_CS    10
#define TFT_DC    14
#define TFT_RST   21
#define OLED_SDA   8
#define OLED_SCL   9

// ---------- screen layout (320 x 240 landscape) ----------
#define ART_X     10
#define ART_Y     16
#define ART_SIZE  150
#define TEXT_X    170
#define BAR_X     14
#define BAR_Y     178
#define BAR_W     292
#define MAX_ART_BYTES 150000

// ---------- idle clock ----------
#define TZ_INFO          "<+06>-6"        // Asia/Dhaka, UTC+6, no daylight saving
#define CLOCK_24H        false            // true = 18:05, false = 6:05 PM
#define PAUSE_TO_CLOCK_MS (5UL * 60 * 1000)   // show the clock after 5 minutes on pause

Adafruit_ILI9341 tft(&SPI, TFT_DC, TFT_CS, TFT_RST);
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);   // use the SH1106 line if that is what worked for you
JPEGDEC jpeg;

// ---------- moods ----------
enum Mood { HAPPY, LOVE, COOL, CALM, WOW, GROOVY, SLEEPY };
const char* moodNames[] = {"happy", "in love", "cool", "calm", "wow", "groovy", "sleepy"};

// ---------- state ----------
WiFiClientSecure apiTls, artTls;
String   accessToken;
String   refreshToken = SPOTIFY_REFRESH_TOKEN;
uint32_t tokenGoodUntil = 0;

struct NowPlaying {
  String   id, title, artist, artUrl;
  uint32_t progressMs = 0, durationMs = 0, stampedAt = 0;
  bool     playing = false, hasTrack = false;
  Mood     mood = HAPPY;
  uint16_t accent = ILI9341_GREEN;
} now;

bool     clockMode = false;            // TFT is showing the clock instead of a track
uint32_t pausedSince = 0;

// colour statistics gathered while the cover is decoded
uint32_t sumR, sumG, sumB, sumN;

// ---------- face reactions ----------
// A reaction is a short animation that temporarily replaces the mood face.
enum Reaction { NONE, SURPRISED, LOOK_DOWN, WAKE_UP, DOZE_OFF };
Reaction reaction = NONE;
uint32_t reactionStart = 0, reactionMs = 0;
uint32_t nextGlanceAt = 8000;          // millis() of the next look-around

void react(Reaction r, uint32_t ms) { reaction = r; reactionStart = millis(); reactionMs = ms; }

// ---------- helpers ----------
String asciiOnly(const char* s) {
  String out;
  if (!s) return out;
  for (const uint8_t* p = (const uint8_t*)s; *p; p++) {
    if (*p < 128) out += (char)*p;
    else if ((*p & 0xC0) != 0x80) out += '?';
  }
  return out;
}

String mmss(uint32_t ms) {
  uint32_t s = ms / 1000;
  char buf[8];
  snprintf(buf, sizeof(buf), "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
  return buf;
}

// word-wrapped text; returns the y position after the last line
int wrapPrint(String s, int x, int y, int cols, int maxLines, int lineH) {
  for (int line = 0; line < maxLines && s.length(); line++) {
    String out;
    if ((int)s.length() <= cols) { out = s; s = ""; }
    else {
      int cut = s.lastIndexOf(' ', cols);
      if (cut <= 0) cut = cols;
      out = s.substring(0, cut);
      s = s.substring(cut);
      s.trim();
      if (line == maxLines - 1 && s.length()) {
        if ((int)out.length() > cols - 3) out = out.substring(0, cols - 3);
        out += "...";
      }
    }
    tft.setCursor(x, y);
    tft.print(out);
    y += lineH;
  }
  return y;
}

void status(const char* line1, const char* line2 = "") {
  tft.fillScreen(ILI9341_BLACK);
  tft.setTextSize(2);
  tft.setTextColor(ILI9341_WHITE);
  tft.setCursor(14, 96);   tft.print(line1);
  tft.setTextColor(ILI9341_LIGHTGREY);
  tft.setCursor(14, 124);  tft.print(line2);
  Serial.printf("%s %s\n", line1, line2);
}

// ---------- idle clock ----------
// force = redraw now; otherwise only when the minute changes
void drawClock(bool force) {
  static int lastMin = -1;
  if (force) lastMin = -1;

  struct tm tmNow;
  if (!getLocalTime(&tmNow, 10)) {                 // time not synced yet
    if (force) status("Nothing playing", "clock is syncing...");
    return;
  }
  if (tmNow.tm_min == lastMin) return;
  lastMin = tmNow.tm_min;

  char timeStr[8], dateStr[24];
  int hour = tmNow.tm_hour;
  const char* suffix = "";
  if (!CLOCK_24H) {
    suffix = hour >= 12 ? "PM" : "AM";
    hour = hour % 12;
    if (hour == 0) hour = 12;
  }
  snprintf(timeStr, sizeof(timeStr), CLOCK_24H ? "%02d:%02d" : "%d:%02d", hour, tmNow.tm_min);
  strftime(dateStr, sizeof(dateStr), "%a, %d %b %Y", &tmNow);

  tft.fillScreen(ILI9341_BLACK);
  tft.setTextWrap(false);

  int timeW = strlen(timeStr) * 48;                // size 8 characters are 48 px wide
  int x = (320 - timeW) / 2 - (CLOCK_24H ? 0 : 16);
  tft.setTextSize(8);
  tft.setTextColor(ILI9341_WHITE);
  tft.setCursor(x, 52);
  tft.print(timeStr);

  if (!CLOCK_24H) {
    tft.setTextSize(2);
    tft.setTextColor(ILI9341_LIGHTGREY);
    tft.setCursor(x + timeW + 6, 94);
    tft.print(suffix);
  }

  tft.setTextSize(2);
  tft.setTextColor(ILI9341_GREEN);
  tft.setCursor((320 - (int)strlen(dateStr) * 12) / 2, 142);
  tft.print(dateStr);

  tft.setTextSize(1);
  tft.setTextColor(ILI9341_DARKGREY);
  const char* note = now.hasTrack ? "Paused on Spotify" : "Nothing playing on Spotify";
  tft.setCursor((320 - (int)strlen(note) * 6) / 2, 212);
  tft.print(note);
}

// ---------- mood from the cover ----------
// Spotify no longer gives new apps the "energy / happiness" numbers for a song,
// so the mood is a guess from the cover's average colour plus a few title words.
void pickMood() {
  String t = now.title;  t.toLowerCase();
  float r = 0, g = 0, b = 0;
  if (sumN) { r = sumR / (float)sumN / 255; g = sumG / (float)sumN / 255; b = sumB / (float)sumN / 255; }
  float mx = max(r, max(g, b)), mn = min(r, min(g, b));
  float v = mx, s = mx > 0 ? (mx - mn) / mx : 0, h = 0;
  if (mx - mn > 0.001f) {
    if (mx == r)      h = 60 * fmodf((g - b) / (mx - mn), 6);
    else if (mx == g) h = 60 * ((b - r) / (mx - mn) + 2);
    else              h = 60 * ((r - g) / (mx - mn) + 4);
    if (h < 0) h += 360;
  }

  if (t.indexOf("love") >= 0 || t.indexOf("heart") >= 0)        now.mood = LOVE;
  else if (t.indexOf("sleep") >= 0 || t.indexOf("dream") >= 0)  now.mood = CALM;
  else if (!sumN)          now.mood = HAPPY;      // no cover available
  else if (v < 0.22f)      now.mood = COOL;       // dark cover
  else if (s < 0.15f)      now.mood = CALM;       // grey or washed-out cover
  else if (h < 20 || h >= 300) now.mood = LOVE;   // red, pink
  else if (h < 70)         now.mood = HAPPY;      // orange, yellow
  else if (h < 170)        now.mood = GROOVY;     // green
  else if (h < 260)        now.mood = CALM;       // blue
  else                     now.mood = WOW;        // purple

  // accent colour for the progress bar: the cover's colour, brightened
  if (sumN && s >= 0.15f && mx > 0) {
    float k = 1.0f / mx;
    now.accent = tft.color565((uint8_t)(r * k * 255), (uint8_t)(g * k * 255), (uint8_t)(b * k * 255));
  } else now.accent = ILI9341_GREEN;

  Serial.printf("Cover colour h=%.0f s=%.2f v=%.2f -> mood: %s\n", h, s, v, moodNames[now.mood]);
}

// ---------- album cover ----------
int artOffX = 0, artOffY = 0;

int jpegDraw(JPEGDRAW* d) {
  tft.drawRGBBitmap(d->x, d->y, d->pPixels, d->iWidth, d->iHeight);
  int n = d->iWidth * d->iHeight;
  for (int i = 0; i < n; i += 5) {              // sample every 5th pixel
    uint16_t p = d->pPixels[i];
    sumR += ((p >> 11) & 0x1F) << 3;
    sumG += ((p >> 5) & 0x3F) << 2;
    sumB += (p & 0x1F) << 3;
    sumN++;
  }
  return 1;
}

bool showCover(const String& url) {
  sumR = sumG = sumB = sumN = 0;
  if (url.isEmpty()) return false;

  HTTPClient http;
  http.setReuse(false);
  http.begin(artTls, url);
  int code = http.GET();
  if (code != 200) { Serial.printf("Cover download failed: HTTP %d\n", code); http.end(); return false; }

  int len = http.getSize();
  if (len <= 0 || len > MAX_ART_BYTES) { Serial.printf("Cover size not usable: %d\n", len); http.end(); return false; }
  uint8_t* buf = (uint8_t*)malloc(len);
  if (!buf) { Serial.println("Not enough memory for the cover"); http.end(); return false; }

  WiFiClient* in = http.getStreamPtr();
  int got = 0;
  uint32_t lastData = millis();
  while (got < len && millis() - lastData < 5000) {
    int n = in->read(buf + got, len - got);
    if (n > 0) { got += n; lastData = millis(); }
    else delay(2);
  }
  http.end();

  bool ok = false;
  if (got == len && jpeg.openRAM(buf, len, jpegDraw)) {
    int w = jpeg.getWidth();
    int scale = 0, outW = w;
    if (w > 400)      { scale = JPEG_SCALE_QUARTER; outW = w / 4; }
    else if (w > 200) { scale = JPEG_SCALE_HALF;    outW = w / 2; }
    int off = (ART_SIZE - outW) / 2;
    if (off < 0) off = 0;
    tft.fillRect(ART_X, ART_Y, ART_SIZE + 10, ART_SIZE, ILI9341_BLACK);
    jpeg.setPixelType(RGB565_LITTLE_ENDIAN);
    ok = jpeg.decode(ART_X + off, ART_Y + off, scale);
    jpeg.close();
    Serial.printf("Cover: %d bytes, %d px wide, %s\n", len, w, ok ? "drawn" : "decode failed");
  } else Serial.println("Cover download incomplete or not a JPEG this decoder can read");
  free(buf);
  return ok;
}

// ---------- TFT drawing ----------
void drawText() {
  tft.fillRect(TEXT_X - 4, 0, 320 - TEXT_X + 4, 172, ILI9341_BLACK);
  tft.setTextWrap(false);

  tft.setTextSize(1);
  tft.setTextColor(now.accent);
  tft.setCursor(TEXT_X, 18);
  tft.print(now.playing ? "NOW PLAYING" : "PAUSED");

  tft.setTextSize(2);
  tft.setTextColor(ILI9341_WHITE);
  int y = wrapPrint(now.title, TEXT_X, 36, 12, 3, 20);

  tft.setTextSize(1);
  tft.setTextColor(ILI9341_LIGHTGREY);
  wrapPrint(now.artist, TEXT_X, y + 8, 24, 2, 12);

  tft.setTextColor(now.accent);
  tft.setCursor(TEXT_X, 154);
  tft.print("mood: ");
  tft.print(moodNames[now.playing ? now.mood : SLEEPY]);
}

void drawProgress() {
  if (clockMode || !now.hasTrack || now.durationMs == 0) return;
  uint32_t p = now.progressMs + (now.playing ? millis() - now.stampedAt : 0);
  if (p > now.durationMs) p = now.durationMs;
  int w = (int)((float)BAR_W * p / now.durationMs);

  tft.fillRect(BAR_X + w, BAR_Y, BAR_W - w, 6, ILI9341_DARKGREY);
  tft.fillRect(BAR_X, BAR_Y, w, 6, now.accent);

  tft.fillRect(BAR_X, BAR_Y + 16, BAR_W, 18, ILI9341_BLACK);
  tft.setTextSize(2);
  tft.setTextColor(ILI9341_LIGHTGREY);
  tft.setCursor(BAR_X, BAR_Y + 18);
  tft.print(mmss(p));
  String d = mmss(now.durationMs);
  tft.setCursor(BAR_X + BAR_W - d.length() * 12, BAR_Y + 18);
  tft.print(d);
}

// ---------- OLED faces ----------
void erase(bool on) { oled.setDrawColor(on ? 0 : 1); }

void smile() {
  oled.drawDisc(64, 46, 9);
  erase(true);  oled.drawBox(54, 36, 21, 10);  erase(false);
}
void arcEyes(int dy) {
  oled.drawDisc(40, 30 + dy, 14);  oled.drawDisc(88, 30 + dy, 14);
  erase(true);
  oled.drawDisc(40, 37 + dy, 14);  oled.drawDisc(88, 37 + dy, 14);
  erase(false);
}
void heart(int cx, int cy, int s) {
  oled.drawDisc(cx - s / 2, cy - s / 3, s / 2 + 1);
  oled.drawDisc(cx + s / 2, cy - s / 3, s / 2 + 1);
  oled.drawTriangle(cx - s - 1, cy, cx + s + 1, cy, cx, cy + s + 3);
}
void note(int x, int y) {
  oled.drawDisc(x, y, 3);
  oled.drawVLine(x + 3, y - 12, 12);
  oled.drawLine(x + 3, y - 12, x + 8, y - 9);
}

// open eyes with dark pupils shifted by (px, py)
void pupilEyes(int px, int py) {
  for (int cx : {40, 88}) {
    oled.drawRBox(cx - 14, 12, 28, 32, 9);
    erase(true);  oled.drawDisc(cx + px, 28 + py, 6);  erase(false);
  }
}

// eyes at a given openness: h = 4 (shut) to 32 (fully open)
void lidEyes(int h) {
  h = constrain(h, 4, 32);
  int r = min(8, h / 2);
  oled.drawRBox(26, 28 - h / 2, 28, h, r);
  oled.drawRBox(74, 28 - h / 2, 28, h, r);
}

void drawFace(uint32_t f) {
  uint32_t t = millis();
  oled.clearBuffer();

  // 1. a reaction in progress wins over everything else
  if (reaction != NONE) {
    uint32_t e = t - reactionStart;
    if (e < reactionMs) {
      switch (reaction) {
        case SURPRISED:                               // new song: wide eyes, "o" mouth
          for (int cx : {40, 88}) {
            oled.drawDisc(cx, 26, 13);
            erase(true);  oled.drawDisc(cx, 26, 10);  erase(false);
            oled.drawDisc(cx, 26, 4);
          }
          oled.drawDisc(64, 53, 5);
          erase(true);  oled.drawDisc(64, 53, 3);  erase(false);
          break;
        case LOOK_DOWN:                               // watching the cover load below
          pupilEyes(0, 9);
          oled.drawHLine(58, 52, 12);
          break;
        case WAKE_UP:                                 // eyelids open
          lidEyes(4 + (int)(28UL * e / reactionMs));
          oled.drawHLine(58, 52, 12);
          break;
        case DOZE_OFF:                                // eyelids close
          lidEyes(32 - (int)(28UL * e / reactionMs));
          oled.drawHLine(58, 52, 12);
          break;
        default: break;
      }
      oled.sendBuffer();
      return;
    }
    reaction = NONE;
    nextGlanceAt = t + random(6000, 12000);           // no glance right after a reaction
  }

  bool active = now.hasTrack && now.playing;

  // 2. every so often: look left, look right, blink, peek down at the big screen
  if (active && (int32_t)(t - nextGlanceAt) >= 0) {
    uint32_t e = t - nextGlanceAt;
    if (e < 3000) {
      if (e > 1650 && e < 1800) lidEyes(4);           // blink between looks
      else if (e < 850)         pupilEyes(-7, 0);     // left
      else if (e < 1650)        pupilEyes(7, 0);      // right
      else                      pupilEyes(0, 9);      // down
      smile();
      oled.sendBuffer();
      return;
    }
    nextGlanceAt = t + random(9000, 16000);
  }

  // 3. otherwise the mood face for this song
  Mood m = active ? now.mood : SLEEPY;
  int bob = (f / 3) % 2 ? 0 : 2;
  switch (m) {
    case HAPPY:
      arcEyes(bob);  smile();
      break;
    case LOVE: {
      int s = 9 + ((f / 3) % 2) * 2;
      heart(40, 24, s);  heart(88, 24, s);  smile();
      break;
    }
    case COOL: {
      oled.drawRBox(20, 16 + bob, 38, 22, 6);  oled.drawRBox(70, 16 + bob, 38, 22, 6);
      oled.drawBox(58, 20 + bob, 12, 4);
      oled.drawLine(20, 20 + bob, 8, 16 + bob);  oled.drawLine(107, 20 + bob, 119, 16 + bob);
      erase(true);
      int g = (f * 2) % 30;
      oled.drawLine(24 + g, 34 + bob, 30 + g, 20 + bob);
      oled.drawLine(74 + g, 34 + bob, 80 + g, 20 + bob);
      erase(false);
      oled.drawLine(54, 52, 70, 52);  oled.drawLine(70, 52, 76, 48);
      break;
    }
    case CALM: {
      int sway = (f / 4) % 2 ? -2 : 2;
      oled.drawRBox(26 + sway, 16, 28, 26, 8);  oled.drawRBox(74 + sway, 16, 28, 26, 8);
      erase(true);  oled.drawBox(20, 14, 90, 13);  erase(false);    // half-closed lids
      oled.drawBox(26 + sway, 27, 28, 2);  oled.drawBox(74 + sway, 27, 28, 2);
      smile();
      break;
    }
    case WOW:
      for (int cx : {40, 88}) {
        oled.drawDisc(cx, 26, 13);
        erase(true);  oled.drawDisc(cx, 26, 10);  erase(false);
        oled.drawDisc(cx, 26, 3 + (f / 2) % 3);
      }
      oled.drawDisc(64, 53, 5);
      erase(true);  oled.drawDisc(64, 53, 3);  erase(false);
      break;
    case GROOVY:
      arcEyes((f / 2) % 2 ? 0 : 3);  smile();
      note(6, 34 - (f % 12));  note(116, 40 - ((f + 6) % 12));
      break;
    case SLEEPY:
      oled.drawBox(26, 30, 28, 3);  oled.drawBox(74, 30, 28, 3);
      oled.drawHLine(58, 50, 12);
      oled.setFont(u8g2_font_9x15_tr);
      oled.drawStr(108, 20 - (f % 4), "z");
      break;
  }
  oled.sendBuffer();
}

// ---------- Spotify calls ----------
bool refreshAccessToken() {
  HTTPClient http;
  http.begin(apiTls, "https://accounts.spotify.com/api/token");
  http.setAuthorization(SPOTIFY_CLIENT_ID, SPOTIFY_CLIENT_SECRET);
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  int code = http.POST("grant_type=refresh_token&refresh_token=" + refreshToken);
  String body = http.getString();
  http.end();

  if (code != 200) { Serial.printf("Token refresh failed: HTTP %d %s\n", code, body.c_str()); return false; }
  JsonDocument doc;
  if (deserializeJson(doc, body)) return false;
  accessToken = doc["access_token"].as<String>();
  uint32_t lifeSec = doc["expires_in"] | 3600;
  tokenGoodUntil = millis() + (lifeSec - 60) * 1000UL;
  if (doc["refresh_token"].is<const char*>()) refreshToken = doc["refresh_token"].as<String>();
  Serial.println("Access token refreshed.");
  return true;
}

uint32_t pollSpotify() {
  if (accessToken.isEmpty() || (int32_t)(millis() - tokenGoodUntil) > 0) {
    if (!refreshAccessToken()) { status("Spotify login failed", "see serial monitor"); return 15000; }
  }

  HTTPClient http;
  http.begin(apiTls, "https://api.spotify.com/v1/me/player/currently-playing");
  http.addHeader("Authorization", "Bearer " + accessToken);
  const char* wanted[] = {"Retry-After"};
  http.collectHeaders(wanted, 1);
  int code = http.GET();

  if (code == 204) {
    http.end();
    if (now.hasTrack || now.id != "-") {
      if (now.hasTrack && now.playing) react(DOZE_OFF, 1500);
      now.hasTrack = false;  now.playing = false;  now.id = "-";
      Serial.println("Nothing playing, showing the clock");
      clockMode = true;
      drawClock(true);
    }
    return 8000;
  }
  if (code == 401) { http.end(); accessToken = ""; return 500; }
  if (code == 429) {
    int waitSec = http.header("Retry-After").toInt();
    http.end();
    Serial.printf("Rate limited, waiting %d s\n", waitSec);
    return (uint32_t)max(waitSec, 5) * 1000UL;
  }
  if (code != 200) {
    Serial.printf("Spotify returned HTTP %d %s\n", code, http.getString().c_str());
    http.end();
    return 8000;
  }
  String body = http.getString();
  http.end();

  JsonDocument filter;
  filter["is_playing"] = true;
  filter["progress_ms"] = true;
  filter["item"]["id"] = true;
  filter["item"]["name"] = true;
  filter["item"]["duration_ms"] = true;
  filter["item"]["artists"][0]["name"] = true;
  filter["item"]["album"]["images"][0]["url"] = true;
  filter["item"]["album"]["images"][0]["width"] = true;

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body, DeserializationOption::Filter(filter));
  if (err) { Serial.printf("JSON error: %s\n", err.c_str()); return 5000; }

  bool   playing      = doc["is_playing"] | false;
  String id           = doc["item"]["id"] | "";
  bool   trackChanged = (id != now.id) || !now.hasTrack || (clockMode && playing);
  bool   stateChanged = (playing != now.playing);
  if (trackChanged || stateChanged) pausedSince = millis();

  now.playing    = playing;
  now.progressMs = doc["progress_ms"] | 0;
  now.durationMs = doc["item"]["duration_ms"] | 0;
  now.stampedAt  = millis();
  now.hasTrack   = true;

  if (trackChanged) {
    clockMode  = false;
    now.id     = id;
    now.title  = id.isEmpty() ? String("Podcast or local file") : asciiOnly(doc["item"]["name"]);
    now.artist = asciiOnly(doc["item"]["artists"][0]["name"]);

    // prefer the 300 px cover; otherwise take the first one listed
    String url;
    JsonArray images = doc["item"]["album"]["images"];
    for (JsonObject img : images) {
      if (url.isEmpty()) url = img["url"] | "";
      if ((img["width"] | 0) == 300) { url = img["url"] | ""; break; }
    }
    now.artUrl = url;
    Serial.printf("%s  %s - %s\n", playing ? ">" : "||", now.title.c_str(), now.artist.c_str());

    tft.fillScreen(ILI9341_BLACK);
    tft.drawRect(ART_X, ART_Y, ART_SIZE, ART_SIZE, ILI9341_DARKGREY);
    now.accent = ILI9341_GREEN;
    drawText();                       // text first, so something shows while the cover loads
    react(LOOK_DOWN, 6000);           // eyes look down at the TFT while the cover downloads
    drawFace(0);
    showCover(now.artUrl);
    pickMood();
    react(SURPRISED, 1300);           // then a quick "ooh, new song"
    drawText();                       // again, now with the cover's colour and mood
    tft.fillRect(BAR_X, BAR_Y, BAR_W, 6, ILI9341_DARKGREY);
  } else if (stateChanged) {
    react(playing ? WAKE_UP : DOZE_OFF, playing ? 1200 : 1500);
    if (!clockMode) drawText();
  }
  drawProgress();
  return 3000;
}

// ---------- setup / loop ----------
void setup() {
  Serial.begin(115200);

  SPI.begin(TFT_SCK, TFT_MISO, TFT_MOSI, TFT_CS);
  tft.begin();
  tft.setRotation(1);

  Wire.begin(OLED_SDA, OLED_SCL);
  oled.setBusClock(400000);
  oled.begin();
  drawFace(0);

  status("Connecting to Wi-Fi", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  uint32_t started = millis();
  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    if (millis() - started > 20000) {
      status("Wi-Fi failed", "check name, password, 2.4 GHz");
      started = millis();
      WiFi.disconnect();
      WiFi.begin(WIFI_SSID, WIFI_PASS);
    }
  }
  Serial.printf("Wi-Fi connected, IP %s\n", WiFi.localIP().toString().c_str());

  // get the time from the internet for the idle clock
  configTzTime(TZ_INFO, "pool.ntp.org", "time.google.com");

  // TEST ONLY: skips checking the TLS certificates. Replaced before the final build.
  apiTls.setInsecure();
  artTls.setInsecure();

  status("Asking Spotify...", "");
}

void loop() {
  static uint32_t nextPoll = 0, nextBar = 0, nextFace = 0, frame = 0;
  uint32_t t = millis();

  if ((int32_t)(t - nextPoll) >= 0) {
    if (WiFi.status() == WL_CONNECTED) nextPoll = millis() + pollSpotify();
    else { status("Wi-Fi lost", "reconnecting"); WiFi.reconnect(); nextPoll = millis() + 5000; }
  }
  if ((int32_t)(t - nextBar) >= 0) {
    // paused for a while: swap the track screen for the clock
    if (!clockMode && now.hasTrack && !now.playing && millis() - pausedSince > PAUSE_TO_CLOCK_MS) {
      clockMode = true;
      drawClock(true);
    }
    if (clockMode) drawClock(false);
    else           drawProgress();
    nextBar = t + 1000;
  }
  if ((int32_t)(t - nextFace) >= 0) { drawFace(frame++);  nextFace = t + 150;  }
}
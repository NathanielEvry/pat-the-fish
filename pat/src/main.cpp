// Pat the Fish: a gooey little fish living on a 2.8" ESP32-32E touch display.
//
// This file is Pat's *body*: hardware, touch, physics and rendering. Pat's *brain*
// (states, emotes, flows, presence, command language) lives in rig.cpp / pat.h.
//
// Rendering: a metaball field computed at half resolution (120x160), scaled 2x and
// pushed in 240x40 strips. Two strip buffers ping-pong: the CPU fills one while DMA
// sends the other. 1/d^2 comes from lookup tables (float divide is slow here).
//
// Hardware: LCD ILI9341 on HSPI (TFT_eSPI). Touch XPT2046 bit-banged on CLK25 MOSI32
// MISO39 CS33. Speaker: DAC2 (GPIO26) -> onboard 8002 amp (see sound.cpp). MicroSD on VSPI 18/19/23 CS5 (probed read-only). RGB LED 22/16/17
// (active low). Backlight 21.
//
// Touch calibration: 3 taps on first boot (stored in NVS); hold a finger still 6 s
// anywhere to redo it.

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <Preferences.h>
#include <SPI.h>
#include <SD.h>
#include "net.h"
#include "pat.h"
#include "sound.h"

// ---------- pins ----------
constexpr int PIN_BL = 21;
constexpr int PIN_LED_R = 22, PIN_LED_G = 16, PIN_LED_B = 17;
constexpr int T_CLK = 25, T_MOSI = 32, T_MISO = 39, T_CS = 33;
constexpr int SD_SCK = 18, SD_MISO = 19, SD_MOSI = 23, SD_CS = 5;
constexpr int CH_R = 0, CH_G = 1, CH_B = 2, CH_BL = 3;   // LEDC channels

// ---------- geometry ----------
constexpr int W = 240, H = 320;
constexpr int SW = W / 2;
constexpr int STRIP_H = 40;
constexpr int NB = 7;            // 0 body, 1 tail base, 2/3 tail fork, 4 dorsal, 5 belly fin, 6 goo
constexpr int LUT_N = 64;
constexpr float LUT_SCALE = 32.0f;

TFT_eSPI tft;
TFT_eSprite spr[2] = {TFT_eSprite(&tft), TFT_eSprite(&tft)};
Preferences prefs;

// ---------- colour ----------
struct RGB { float r, g, b; };
static RGB hex(uint32_t c) { return {float((c >> 16) & 255), float((c >> 8) & 255), float(c & 255)}; }
static RGB mix(RGB a, RGB b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
static RGB scale(RGB a, float k) { return {a.r * k, a.g * k, a.b * k}; }
static uint16_t to565(RGB c) {
  auto cl = [](float v) { return (uint16_t)constrain((int)v, 0, 255); };
  return ((cl(c.r) & 0xF8) << 8) | ((cl(c.g) & 0xFC) << 3) | (cl(c.b) >> 3);
}
static uint16_t swap16(uint16_t v) { return (v >> 8) | (v << 8); }

struct Palette { RGB bg, glow, rim, body, core; };
static Palette pal(uint32_t bg, uint32_t glow, uint32_t rim, uint32_t body, uint32_t core) {
  return {hex(bg), hex(glow), hex(rim), hex(body), hex(core)};
}
static Palette mixPal(const Palette& a, const Palette& b, float t) {
  return {mix(a.bg, b.bg, t), mix(a.glow, b.glow, t), mix(a.rim, b.rim, t), mix(a.body, b.body, t), mix(a.core, b.core, t)};
}
//                         water      water glow  rim        body       core
const Palette CALM   = pal(0x05192A, 0x0E3A52, 0xFFD9A8, 0xFF8A4C, 0xFFE7C4);
const Palette EXCITE = pal(0x071A33, 0x15466A, 0xFFF1A8, 0xFF5F7A, 0xFFF3D6);
const Palette SLEEPY = pal(0x020B16, 0x0A2032, 0x8F9AD8, 0x5A5FA8, 0xB4B8F0);
const Palette ALARM  = pal(0x2A0508, 0x5A0F14, 0xFFE0A0, 0xFF2A2A, 0xFFD0C0);   // SCREAM
Palette cur;

// field -> colour curve, precomputed once; the palette (and water depth) is applied per strip
uint8_t lutKind[LUT_N]; float lutT[LUT_N];
uint16_t lut[LUT_N];
static void initLutCurve() {
  for (int i = 0; i < LUT_N; i++) {
    float f = i / LUT_SCALE;
    if (f < 0.55f)      { lutKind[i] = 0; lutT[i] = powf(f / 0.55f, 2.0f) * 0.35f; }
    else if (f < 1.0f)  { lutKind[i] = 1; lutT[i] = powf((f - 0.55f) / 0.45f, 1.5f); }
    else if (f < 1.09f) { lutKind[i] = 2; lutT[i] = 0; }
    else                { lutKind[i] = 3; lutT[i] = min(1.0f, (f - 1.09f) / 0.9f); }
  }
}
static void buildLut(const Palette& p, float depth) {   // depth 0 = surface, 1 = floor
  float k = 1.3f - 0.65f * depth;
  RGB bg = scale(p.bg, k), glow = scale(p.glow, k), haze = mix(bg, glow, 0.35f);
  for (int i = 0; i < LUT_N; i++) {
    RGB c;
    switch (lutKind[i]) {
      case 0: c = mix(bg, glow, lutT[i]); break;
      case 1: c = mix(haze, glow, lutT[i]); break;
      case 2: c = p.rim; break;
      default: c = mix(p.body, p.core, lutT[i]); break;
    }
    lut[i] = swap16(to565(c));
  }
}

// 1/d^2 lookup: fine steps near blobs, coarse far away
constexpr int INV_N = 2048;
float invNear[INV_N], invFar[INV_N];
static void buildInv() {
  for (int i = 0; i < INV_N; i++) {
    invNear[i] = 1.0f / max(0.5f, i * 0.25f + 0.125f);   // d2 in [0, 512)
    invFar[i] = 1.0f / (i * 16.0f + 8.0f);               // d2 in [0, 32768)
  }
}

// ---------- touch (bit-banged XPT2046) ----------
struct Cal { uint32_t magic; bool swap; float ax, bx, ay, by; } cal;
constexpr uint32_t CAL_MAGIC = 0xB10B0001;
constexpr uint16_t Z_THRESH = 350;

static uint16_t xptRead(uint8_t cmd) {
  digitalWrite(T_CS, LOW);
  for (int i = 7; i >= 0; i--) {
    digitalWrite(T_MOSI, (cmd >> i) & 1); delayMicroseconds(1);
    digitalWrite(T_CLK, HIGH); delayMicroseconds(1); digitalWrite(T_CLK, LOW);
  }
  uint16_t v = 0;
  for (int i = 0; i < 16; i++) {
    digitalWrite(T_CLK, HIGH); delayMicroseconds(1);
    v = (v << 1) | digitalRead(T_MISO);
    digitalWrite(T_CLK, LOW); delayMicroseconds(1);
  }
  digitalWrite(T_CS, HIGH);
  return v >> 3;
}
static uint16_t touchZ() {
  int z = xptRead(0xB1) + 4095 - xptRead(0xC1);
  xptRead(0x90);
  return z < 0 ? 0 : z;
}
static void touchRaw(uint16_t* x, uint16_t* y) {
  xptRead(0xD1); xptRead(0x91);
  uint32_t ax = 0, ay = 0;
  for (int i = 0; i < 4; i++) { ax += xptRead(0xD1); ay += xptRead(0x91); }
  xptRead(0x90);
  *x = ax / 4; *y = ay / 4;
}
static bool touched() { return touchZ() > Z_THRESH; }

static void calPoint(int sx, int sy, uint16_t& ox, uint16_t& oy) {
  for (;;) {
    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(0xFE6A, TFT_BLACK);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("hi, i'm pat. tap the +", W / 2, H / 2 - 10, 2);
    tft.drawString("(calibrating touch)", W / 2, H / 2 + 12, 2);
    tft.drawFastHLine(sx - 12, sy, 25, TFT_WHITE);
    tft.drawFastVLine(sx, sy - 12, 25, TFT_WHITE);
    tft.drawCircle(sx, sy, 6, 0xFC60);
    while (touched()) delay(10);
    delay(150);
    while (!touched()) delay(10);
    delay(60);
    uint32_t ax = 0, ay = 0; int n = 0;
    while (touched() && n < 32) { uint16_t x, y; touchRaw(&x, &y); ax += x; ay += y; n++; delay(6); }
    while (touched()) delay(10);
    if (n >= 6) { ox = ax / n; oy = ay / n; return; }
  }
}
static void calibrate() {
  const int P[3][2] = {{30, 30}, {210, 30}, {30, 290}};
  for (;;) {
    uint16_t rx[3], ry[3];
    for (int i = 0; i < 3; i++) calPoint(P[i][0], P[i][1], rx[i], ry[i]);
    bool swap = abs((int)ry[1] - (int)ry[0]) > abs((int)rx[1] - (int)rx[0]);
    float u0 = swap ? ry[0] : rx[0], u1 = swap ? ry[1] : rx[1];
    float v0 = swap ? rx[0] : ry[0], v2 = swap ? rx[2] : ry[2];
    if (fabsf(u1 - u0) < 300 || fabsf(v2 - v0) < 300) continue;
    cal.magic = CAL_MAGIC; cal.swap = swap;
    cal.ax = (P[1][0] - P[0][0]) / (u1 - u0); cal.bx = P[0][0] - cal.ax * u0;
    cal.ay = (P[2][1] - P[0][1]) / (v2 - v0); cal.by = P[0][1] - cal.ay * v0;
    prefs.putBytes("cal", &cal, sizeof(cal));
    netlog("cal: swap=%d ax=%.4f bx=%.1f ay=%.4f by=%.1f\n", swap, cal.ax, cal.bx, cal.ay, cal.by);
    tft.fillScreen(TFT_BLACK);
    return;
  }
}
static bool readTouch(float& x, float& y) {
  if (!touched()) return false;
  uint16_t rx, ry; touchRaw(&rx, &ry);
  if (!touched()) return false;
  float u = cal.swap ? ry : rx, v = cal.swap ? rx : ry;
  x = constrain(cal.ax * u + cal.bx, 0.0f, W - 1.0f);
  y = constrain(cal.ay * v + cal.by, 0.0f, H - 1.0f);
  return true;
}

// ---------- microSD (read-only probe: mount + list, never writes) ----------
SPIClass sdSpi(VSPI);
String sdInfo = "sd: not probed";
static void sdProbe() {
  sdSpi.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
  if (!SD.begin(SD_CS, sdSpi, 20000000)) { sdInfo = "sd: mount failed (no card, or not FAT32?)"; return; }
  const char* types[] = {"none", "MMC", "SDSC", "SDHC/XC", "unknown"};
  uint8_t t = SD.cardType();
  sdInfo = String("sd: ") + types[t > 4 ? 4 : t] + ", " + String((uint32_t)(SD.cardSize() >> 20)) + " MB card, " +
           String((uint32_t)(SD.usedBytes() >> 20)) + "/" + String((uint32_t)(SD.totalBytes() >> 20)) + " MB used\n  files:";
  File root = SD.open("/");
  int n = 0;
  for (File f = root.openNextFile(); f && n < 20; f = root.openNextFile(), n++)
    sdInfo += String(" ") + f.name() + (f.isDirectory() ? "/" : "");
  if (n == 0) sdInfo += " (empty)";
}
const char* bootInfo() { return sdInfo.c_str(); }

// ---------- body state ----------
struct Blob { float x, y, vx, vy, r; };
Blob b[NB];
float facing = 1, facingTarget = 1;      // +1 right, -1 left (eased: Pat turns through itself)
float wagPhase = 0, flash = 0, bodyR = 30;

struct Bubble { float x, y, r, vy, ph; bool live; } bubbles[28];
struct Zed { float x, y, age; bool live; } zeds[4];
float nextAmbientBubble = 1;

bool wasTouching = false;
float holdTime = 0, holdX = 0, holdY = 0;

// ---------- world: food flakes + ball ----------
struct Food { float x, y, vy, ph, age; bool live; } food[12];
constexpr float BALL_R = 11;
struct Ball { bool on; float x, y, vx, vy, ang, spin; } ball = {true, 60, 80, 0, 0, 0, 0};
bool grabbing = false, downOnPat = false, pendingAte = false, swallow = false;
float touchStartT = 0, touchStartX = 0, touchStartY = 0, touchMoved = 0, lastFX = 0, lastFY = 0, fingerVX = 0, fingerVY = 0;
float lastBallHit = -99;

void worldFood(int n, float x, float y) {
  for (int i = 0; i < n; i++)
    for (auto& fd : food) if (!fd.live) {
      fd = {constrain(x + (esp_random() % 31) - 15.0f, 8.0f, W - 8.0f), y + (esp_random() % 11) - 5.0f, 10.0f + (esp_random() % 10), (esp_random() % 628) / 100.0f, 0, true};
      break;
    }
}
void worldBall(int mode) {
  if (mode == 0) { ball.on = false; grabbing = false; return; }
  if (!ball.on) { ball = {true, W / 2.0f, 40, 0, 0, 0, 0}; }
  if (mode == 2) { float a = (esp_random() % 628) / 100.0f; ball.vx = cosf(a) * 260; ball.vy = sinf(a) * 260; }
}
int worldFoodCount() { int n = 0; for (auto& fd : food) n += fd.live; return n; }

static float frand(float a, float b) { return a + (b - a) * (esp_random() / 4294967295.0f); }

static void spawnBubble(float x, float y, float r, float vy) {
  for (auto& bb : bubbles) if (!bb.live) { bb = {x, y, r, vy, frand(0, 6.28f), true}; return; }
}

static void ledWrite(RGB c, float k) {
  ledcWrite(CH_R, 255 - constrain((int)(c.r * k), 0, 255));
  ledcWrite(CH_G, 255 - constrain((int)(c.g * k), 0, 255));
  ledcWrite(CH_B, 255 - constrain((int)(c.b * k), 0, 255));
}

static void mouthPos(float& mx, float& my) { mx = b[0].x + facing * bodyR * 0.8f; my = b[0].y + bodyR * 0.15f; }

static void spring(Blob& bl, float ax, float ay, float k, float damp, float dt) {
  bl.vx += ((ax - bl.x) * k - bl.vx * damp) * dt;
  bl.vy += ((ay - bl.y) * k - bl.vy * damp) * dt;
}

static void step(float t, float dt) {
  // ---- touch -> brain ----
  PatInput in{};
  float tx = lastFX, ty = lastFY;
  bool touching = readTouch(tx, ty);
  bool down = touching && !wasTouching, up = !touching && wasTouching;
  if (down && pat.screenOff) swallow = true;            // the tap that wakes the screen does nothing else
  if (down) {
    touchStartT = t; touchStartX = tx; touchStartY = ty; touchMoved = 0; fingerVX = fingerVY = 0;
    grabbing = ball.on && hypotf(tx - ball.x, ty - ball.y) < BALL_R + 12;     // ball first,
    downOnPat = !grabbing && hypotf(tx - b[0].x, ty - b[0].y) < bodyR * 1.4f;   // then Pat
    if (swallow) grabbing = downOnPat = false;
  }
  if (touching) {
    if (!down && dt > 0) { fingerVX = fingerVX * 0.5f + (tx - lastFX) / dt * 0.5f; fingerVY = fingerVY * 0.5f + (ty - lastFY) / dt * 0.5f; }
    touchMoved = max(touchMoved, hypotf(tx - touchStartX, ty - touchStartY));
    lastFX = tx; lastFY = ty;
  }
  if (up) {
    if (grabbing) {                                   // fling
      ball.vx = constrain(fingerVX * 0.8f, -420.0f, 420.0f); ball.vy = constrain(fingerVY * 0.8f, -420.0f, 420.0f);
      in.ballThrown = true;
    } else if (!swallow && !downOnPat && t - touchStartT < 0.35f && touchMoved < 12) worldFood(3, lastFX, lastFY);   // tap on water = food
    grabbing = false; swallow = false;
  }
  in.touching = touching; in.tx = tx; in.ty = ty;
  in.touchDown = down;
  in.boopedBody = down && downOnPat;
  in.grabbingBall = grabbing && touching;
  if (in.touching && !in.grabbingBall) {
    if (in.touchDown || fabsf(tx - holdX) > 14 || fabsf(ty - holdY) > 14) { holdTime = 0; holdX = tx; holdY = ty; }
    else holdTime += dt;
  } else holdTime = 0;
  wasTouching = in.touching;
  if (holdTime > 6 && !grabbing) { calibrate(); holdTime = 0; wasTouching = false; return; }
  in.bodyX = b[0].x; in.bodyY = b[0].y;
  in.ballOn = ball.on; in.ballX = ball.x; in.ballY = ball.y;
  in.ballHit = t - lastBallHit < 0.05f;
  in.ate = pendingAte; pendingAte = false;
  {
    float best = 1e9;
    for (auto& fd : food) if (fd.live) { float d = hypotf(fd.x - b[0].x, fd.y - b[0].y); if (d < best) { best = d; in.foodX = fd.x; in.foodY = fd.y; in.foodVisible = true; } }
  }

  patUpdate(t, dt, in);
  const float* ch = pat.ch;

  // ---- body: floaty spring toward the brain's goal ----
  float k = pat.goalK, damp = 1.2f * sqrtf(k);
  spring(b[0], pat.goalX, pat.goalY, k, damp, dt);
  float sp = hypotf(b[0].vx, b[0].vy);
  if (sp > 170) { b[0].vx *= 170 / sp; b[0].vy *= 170 / sp; }

  if (b[0].vx > 10) facingTarget = 1; else if (b[0].vx < -10) facingTarget = -1;
  else if (pat.lookActive && fabsf(pat.lookX - b[0].x) > 20) facingTarget = pat.lookX > b[0].x ? 1 : -1;
  facing += (facingTarget - facing) * min(1.0f, dt * 3.0f);

  float breathe = sinf(t * (1.2f - ch[CH_SLEEP] * 0.6f)) * (1.5f + ch[CH_SLEEP] * 1.5f);
  bodyR = 30 * ch[CH_SIZE] + breathe + ch[CH_EXCITE] * 3 - ch[CH_SQUISH] * 7;
  b[0].r = bodyR;

  // ---- fins, tail fork, goo: anchored to the body, sprung so they lag (gooey) ----
  float r = bodyR, f = facing;
  wagPhase += dt * (2.2f + ch[CH_WAG] * 5 + sp * 0.03f);
  float amp = 2 + ch[CH_WAG] * 6;
  float flap = sinf(t * (2 + ch[CH_FLAP] * 4)) * ch[CH_FLAP];
  float ga = t * (0.5f + ch[CH_SPIN] * 1.4f);
  struct { float x, y, r; } anchor[NB] = {
    {0, 0, 0},
    {b[0].x - f * r * 0.95f, b[0].y + sinf(wagPhase) * 3, r * 0.5f},
    {b[0].x - f * r * 1.55f, b[0].y - r * 0.38f + sinf(wagPhase + 0.6f) * amp, r * 0.42f},
    {b[0].x - f * r * 1.55f, b[0].y + r * 0.38f + sinf(wagPhase + 0.6f) * amp, r * 0.42f},
    {b[0].x - f * r * 0.1f, b[0].y - r * 0.8f - flap * 3, r * (0.34f + flap * 0.05f)},
    {b[0].x + f * r * 0.05f, b[0].y + r * 0.78f + flap * 2, r * 0.3f},
    {b[0].x + cosf(ga) * r * 1.15f, b[0].y + sinf(ga) * r * 1.15f, r * 0.26f},
  };
  for (int i = 1; i < NB; i++) { spring(b[i], anchor[i].x, anchor[i].y, 30, 6.5f, dt); b[i].r = anchor[i].r; }

  // ---- one-shot events from the brain ----
  if (pat.impulse > 0) {
    for (int i = 1; i < NB; i++) {
      float ox = b[i].x - b[0].x, oy = b[i].y - b[0].y, d = hypotf(ox, oy) + 0.01f;
      b[i].vx += ox / d * 380 * pat.impulse; b[i].vy += oy / d * 380 * pat.impulse;
    }
    flash = 1; pat.impulse = 0;
  }
  while (pat.bubbles > 0) { float mx, my; mouthPos(mx, my); spawnBubble(mx + frand(-3, 3), my, frand(2, 5), frand(25, 45)); pat.bubbles--; }
  while (pat.zeds > 0) {
    for (auto& z : zeds) if (!z.live) { z = {b[0].x + f * 14, b[0].y - r - 6, 0, true}; break; }
    pat.zeds--;
  }

  for (auto& bl : b) {
    bl.x += bl.vx * dt; bl.y += bl.vy * dt;
    if (bl.x < 8) { bl.x = 8; bl.vx = fabsf(bl.vx) * 0.4f; }
    if (bl.x > W - 8) { bl.x = W - 8; bl.vx = -fabsf(bl.vx) * 0.4f; }
    if (bl.y < 8) { bl.y = 8; bl.vy = fabsf(bl.vy) * 0.4f; }
    if (bl.y > H - 8) { bl.y = H - 8; bl.vy = -fabsf(bl.vy) * 0.4f; }
  }

  // ---- food: flakes sink, wobble, settle, dissolve; Pat eats them when hungry ----
  {
    float mx, my; mouthPos(mx, my);
    for (auto& fd : food) if (fd.live) {
      fd.age += dt;
      if (fd.y < H - 14) { fd.y += fd.vy * dt; fd.x += sinf(t * 1.7f + fd.ph) * dt * 9; }
      if (fd.age > 60) fd.live = false;
      else if (pat.wantsFood && hypotf(fd.x - mx, fd.y - my) < 11) { fd.live = false; pendingAte = true; spawnBubble(mx, my, 2, 30); }
    }
  }

  // ---- ball: floats, drags, bounces off walls and off Pat; can be grabbed and flung ----
  if (ball.on) {
    if (grabbing && touching) {
      ball.vx = (tx - ball.x) * 14; ball.vy = (ty - ball.y) * 14;
    } else {
      float drag = expf(-0.55f * dt);
      ball.vx *= drag; ball.vy *= drag;
      ball.vy -= 4 * dt;                               // a little buoyant
    }
    ball.x += ball.vx * dt; ball.y += ball.vy * dt;
    if (ball.x < BALL_R) { ball.x = BALL_R; ball.vx = fabsf(ball.vx) * 0.75f; }
    if (ball.x > W - BALL_R) { ball.x = W - BALL_R; ball.vx = -fabsf(ball.vx) * 0.75f; }
    if (ball.y < BALL_R) { ball.y = BALL_R; ball.vy = fabsf(ball.vy) * 0.75f; }
    if (ball.y > H - BALL_R) { ball.y = H - BALL_R; ball.vy = -fabsf(ball.vy) * 0.75f; }
    float dx = ball.x - b[0].x, dy = ball.y - b[0].y, d = hypotf(dx, dy) + 0.01f, minD = BALL_R + bodyR * 0.85f;
    if (d < minD && !grabbing) {
      float nx = dx / d, ny = dy / d;
      ball.x = b[0].x + nx * minD; ball.y = b[0].y + ny * minD;
      float vn = (ball.vx - b[0].vx) * nx + (ball.vy - b[0].vy) * ny;
      if (vn < 0) {
        ball.vx -= 1.8f * vn * nx; ball.vy -= 1.8f * vn * ny;
        ball.vx += b[0].vx * 0.3f; ball.vy += b[0].vy * 0.3f;
        if (-vn > 20 && t - lastBallHit > 0.5f) { lastBallHit = t; soundPlay("pop"); }
      }
    }
    ball.spin = ball.spin * 0.98f + ball.vx * 0.002f;
    ball.ang += ball.spin * dt * 6;
  }

  // ---- water: bubbles drift up and wobble ----
  if ((nextAmbientBubble -= dt) <= 0) { spawnBubble(frand(10, W - 10), H + 6, frand(1.5f, 3.5f), frand(14, 30)); nextAmbientBubble = frand(0.6f, 2.0f); }
  for (auto& bb : bubbles) if (bb.live) {
    bb.y -= bb.vy * dt; bb.x += sinf(t * 2 + bb.ph) * dt * 10;
    if (bb.y < -8) bb.live = false;
  }
  for (auto& z : zeds) if (z.live) { z.age += dt; z.y -= dt * 14; z.x += sinf(z.age * 3) * dt * 10; if (z.age > 3) z.live = false; }

  // ---- mood -> palette, LED, backlight ----
  flash = max(0.0f, flash - dt * 3);
  cur = mixPal(mixPal(CALM, EXCITE, ch[CH_EXCITE]), SLEEPY, ch[CH_SLEEP]);
  float alarm = constrain(ch[CH_ALARM], 0.0f, 1.0f);
  if (alarm > 0) cur = mixPal(cur, ALARM, alarm * (0.75f + 0.25f * sinf(t * 40)));   // strobing red
  float pulse = 0.5f + 0.5f * sinf(t * (ch[CH_SLEEP] > 0.5f ? 0.8f : 2.0f));
  float lit = pat.screenOff ? 0 : pat.brightness;
  if (alarm > 0.1f) ledWrite({255, 0, 0}, lit * alarm * (sinf(t * 40) > 0 ? 1.0f : 0.2f));
  else ledWrite(mix(cur.body, {255, 255, 255}, flash * 0.7f), lit * (0.04f + 0.25f * constrain(ch[CH_GLOW], 0.0f, 1.5f) * (0.5f + pulse * 0.5f) + flash * 0.6f));
  ledcWrite(CH_BL, (int)(255 * (1 - ch[CH_SLEEP] * 0.55f) * lit));
}

static void render(float t) {
  float hx[NB], hy[NB], hr2[NB];
  for (int i = 0; i < NB; i++) { hx[i] = b[i].x * 0.5f; hy[i] = b[i].y * 0.5f; hr2[i] = sq(b[i].r * 0.5f); }
  const float* ch = pat.ch;
  float r = bodyR, f = facing, s = r / 30.0f;

  // eyes: sit toward the front; pupils follow the look target, else heading + gaze
  float ecx = b[0].x + f * r * 0.3f + ch[CH_GAZEX] * 3, ey = b[0].y - r * 0.2f + ch[CH_SQUISH] * 3;
  float lx, ly;
  if (pat.lookActive) { lx = pat.lookX - ecx; ly = pat.lookY - ey; }
  else { lx = f * 0.6f + ch[CH_GAZEX]; ly = ch[CH_GAZEY] + 0.1f; }
  float ll = hypotf(lx, ly) + 0.001f;
  float px = lx / ll * 3.2f * s, py = ly / ll * 3.2f * s;
  float open = constrain(ch[CH_EYE_OPEN], 0.0f, 1.2f);
  float eyeR = (6.5f + ch[CH_EXCITE] * 1.5f) * ch[CH_EYE_SIZE] * s;
  float mx, my; mouthPos(mx, my);

  uint16_t white = to565(mix(cur.core, {255, 255, 255}, 0.7f));
  uint16_t pupil = to565(scale(cur.bg, 0.4f));
  uint16_t rimC = to565(cur.rim);
  uint16_t mouthC = to565(scale(cur.body, 0.35f));

  // speech bubble: word-wrapped once per new message, revealed by the typewriter
  static uint32_t wrappedId = 0;
  static uint8_t lineStart[5], lineLen[5], nLines = 0;
  static int textW = 0;
  bool talking = pat.sayLen > 0 && (pat.sayShown < pat.sayLen || pat.sayLeft > 0);
  if (talking && wrappedId != pat.sayId) {
    wrappedId = pat.sayId; nLines = 0; textW = 0;
    String txt(pat.say);
    int i = 0, n = txt.length();
    while (i < n && nLines < 5) {
      while (i < n && txt[i] == ' ') i++;
      int end = i, lastFit = -1;
      while (end <= n) {
        int sp = txt.indexOf(' ', end); if (sp < 0) sp = n;
        if (tft.textWidth(txt.substring(i, sp), 2) > 196 && lastFit > i) break;
        lastFit = sp; end = sp + 1;
        if (sp >= n) break;
      }
      if (lastFit <= i) lastFit = min(n, i + 26);          // one huge word: hard break
      lineStart[nLines] = i; lineLen[nLines] = lastFit - i;
      textW = max(textW, (int)tft.textWidth(txt.substring(i, lastFit), 2));
      nLines++; i = lastFit;
    }
  }
  int sbW = 0, sbH = 0, sbX = 0, sbY = 0;
  if (talking) {
    sbW = min(W - 8, textW + 16); sbH = nLines * 16 + 8;
    sbX = constrain((int)b[0].x - sbW / 2, 4, W - 4 - sbW);
    sbY = (int)(b[0].y - r - 18 - sbH);
    if (sbY < 4) sbY = (int)(b[0].y + r + 18);
  }

  tft.startWrite();
  for (int sy = 0, k = 0; sy < H; sy += STRIP_H, k ^= 1) {
    TFT_eSprite& sp = spr[k];     // the other buffer may still be going out over DMA
    uint16_t* buf = (uint16_t*)sp.getPointer();
    buildLut(cur, (sy + STRIP_H / 2) / (float)H);

    for (int rr = 0; rr < STRIP_H / 2; rr++) {
      float y = (sy / 2) + rr + 0.5f;
      float dy2[NB];
      for (int i = 0; i < NB; i++) dy2[i] = sq(y - hy[i]) + 0.5f;
      uint16_t* row0 = buf + (rr * 2) * W;
      uint16_t* row1 = row0 + W;
      for (int c = 0; c < SW; c++) {
        float x = c + 0.5f, fsum = 0;
        for (int i = 0; i < NB; i++) {
          float dx = x - hx[i];
          float d2 = dx * dx + dy2[i];
          fsum += hr2[i] * (d2 < 512.0f ? invNear[(int)(d2 * 4.0f)] : invFar[min((int)(d2 * 0.0625f), INV_N - 1)]);
        }
        int idx = (int)(fsum * LUT_SCALE);
        uint16_t v = lut[idx < LUT_N ? idx : LUT_N - 1];
        row0[c * 2] = row0[c * 2 + 1] = row1[c * 2] = row1[c * 2 + 1] = v;
      }
    }

    // food flakes
    for (auto& fd : food) if (fd.live) {
      int cy = (int)(fd.y - sy);
      if (cy < -3 || cy > STRIP_H + 3) continue;
      float fade = fd.age > 50 ? (60 - fd.age) / 10 : 1;
      sp.fillRect((int)fd.x - 1, cy - 1, 3, 3, to565(mix(cur.bg, {214, 140, 60}, fade)));
      sp.drawPixel((int)fd.x - 1, cy - 1, to565(mix(cur.bg, {255, 210, 140}, fade)));
    }
    // ball: three spinning wedges + outline + highlight (beach ball)
    if (ball.on) {
      int cy = (int)(ball.y - sy);
      if (cy > -BALL_R - 2 && cy < STRIP_H + BALL_R + 2) {
        static const uint16_t wedge[3] = {0xF8C3, 0xFEA0, 0xFFFF};
        int cx = (int)ball.x;
        for (int wv = 0; wv < 3; wv++) {
          float a0 = ball.ang + wv * 2.094f, a1 = a0 + 1.047f, a2 = a0 + 2.094f;
          int x0 = cx + (int)(cosf(a0) * BALL_R), y0 = cy + (int)(sinf(a0) * BALL_R);
          int x1 = cx + (int)(cosf(a1) * BALL_R), y1 = cy + (int)(sinf(a1) * BALL_R);
          int x2 = cx + (int)(cosf(a2) * BALL_R), y2 = cy + (int)(sinf(a2) * BALL_R);
          sp.fillTriangle(cx, cy, x0, y0, x1, y1, wedge[wv]);
          sp.fillTriangle(cx, cy, x1, y1, x2, y2, wedge[wv]);
        }
        sp.drawCircle(cx, cy, (int)BALL_R, to565(scale(cur.bg, 0.5f)));
        sp.fillCircle(cx - 4, cy - 4, 2, TFT_WHITE);
      }
    }

    // eyes
    for (int e = -1; e <= 1; e += 2) {
      float ex = ecx + e * 9 * s;
      int cy = (int)(ey - sy);
      if (cy < -20 || cy > STRIP_H + 20) continue;
      if (open < 0.15f) sp.fillRect((int)(ex - eyeR), cy, (int)(eyeR * 2), 2, rimC);
      else {
        sp.fillEllipse((int)ex, cy, (int)eyeR, max(1, (int)(eyeR * min(open, 1.0f))), white);
        float pr = (2.6f + ch[CH_EXCITE]) * s;
        sp.fillEllipse((int)(ex + px), (int)(cy + py * open), (int)pr, max(1, (int)min(pr, eyeR * open - 1)), pupil);
      }
    }
    // mouth: a small line, or an "o" when open
    {
      int cy = (int)(my - sy);
      if (cy > -12 && cy < STRIP_H + 12) {
        if (ch[CH_MOUTH] > 0.15f) sp.fillEllipse((int)mx, cy, (int)((2 + ch[CH_MOUTH] * 2.5f) * s), (int)((1.5f + ch[CH_MOUTH] * 3) * s), mouthC);
        else sp.drawFastHLine((int)(mx - 3 * s), cy, (int)(6 * s), mouthC);
      }
    }
    // bubbles
    uint16_t bubC = to565(mix(cur.bg, {200, 235, 255}, 0.55f)), bubHi = to565(mix(cur.bg, {255, 255, 255}, 0.85f));
    for (auto& bb : bubbles) if (bb.live) {
      int cy = (int)(bb.y - sy);
      if (cy < -8 || cy > STRIP_H + 8) continue;
      sp.drawCircle((int)bb.x, cy, (int)bb.r, bubC);
      sp.drawPixel((int)(bb.x - bb.r * 0.4f), (int)(cy - bb.r * 0.4f), bubHi);
    }
    // Zs
    sp.setTextDatum(MC_DATUM);
    for (auto& z : zeds) if (z.live) {
      int zy = (int)(z.y - sy);
      if (zy < -16 || zy > STRIP_H + 16) continue;
      float a = z.age < 0.5f ? z.age * 2 : 1 - (z.age - 0.5f) / 2.5f;
      sp.setTextColor(to565(mix(cur.bg, cur.rim, max(0.0f, a))));
      sp.drawString(z.age < 1 ? "z" : "Z", (int)z.x, zy, z.age < 1 ? 2 : 4);
    }
    // speech bubble
    if (talking && sbY - sy < STRIP_H + 2 && sbY + sbH + 8 - sy > -2) {
      uint16_t paper = to565(mix(cur.core, {255, 255, 255}, 0.6f)), ink = to565(scale(cur.bg, 0.6f));
      sp.fillRoundRect(sbX, sbY - sy, sbW, sbH, 8, paper);
      int tx0 = constrain((int)b[0].x, sbX + 10, sbX + sbW - 10);
      bool above = sbY < b[0].y;
      if (above) sp.fillTriangle(tx0 - 5, sbY + sbH - 1 - sy, tx0 + 5, sbY + sbH - 1 - sy, tx0, sbY + sbH + 7 - sy, paper);
      else sp.fillTriangle(tx0 - 5, sbY - sy, tx0 + 5, sbY - sy, tx0, sbY - 7 - sy, paper);
      sp.setTextDatum(TL_DATUM);
      sp.setTextColor(ink);
      for (int li = 0; li < nLines; li++) {
        int shown = constrain((int)pat.sayShown - lineStart[li], 0, (int)lineLen[li]);
        if (!shown) break;
        sp.drawString(String(pat.say).substring(lineStart[li], lineStart[li] + shown), sbX + 8, sbY + 4 + li * 16 - sy, 2);
      }
    }
    // name + state
    if (sy + STRIP_H > H - 16) {
      sp.setTextDatum(BL_DATUM);
      sp.setTextColor(to565(mix(cur.bg, cur.rim, 0.45f)));
      sp.drawString(String("pat ~ ") + pat.stateName, 6, H - 4 - sy, 2);
    }

    tft.pushImageDMA(0, sy, W, STRIP_H, buf);
  }
  tft.dmaWait();
  tft.endWrite();
}

void setup() {
  Serial.begin(115200);
  netlog("\npat: hello\n");

  ledcSetup(CH_R, 5000, 8); ledcAttachPin(PIN_LED_R, CH_R);
  ledcSetup(CH_G, 5000, 8); ledcAttachPin(PIN_LED_G, CH_G);
  ledcSetup(CH_B, 5000, 8); ledcAttachPin(PIN_LED_B, CH_B);
  ledWrite({0, 0, 0}, 0);

  pinMode(T_CS, OUTPUT); digitalWrite(T_CS, HIGH);
  pinMode(T_CLK, OUTPUT); digitalWrite(T_CLK, LOW);
  pinMode(T_MOSI, OUTPUT); pinMode(T_MISO, INPUT);
  pinMode(SD_CS, OUTPUT); digitalWrite(SD_CS, HIGH);

  tft.init();
  tft.setRotation(0);
  tft.fillScreen(TFT_BLACK);
  ledcSetup(CH_BL, 5000, 8); ledcAttachPin(PIN_BL, CH_BL); ledcWrite(CH_BL, 255);
  tft.setSwapBytes(false);
  if (!tft.initDMA()) netlog("pat: DMA init FAILED\n");
  for (auto& sp : spr) {
    sp.setColorDepth(16);
    if (!sp.createSprite(W, STRIP_H)) netlog("pat: sprite alloc FAILED\n");
  }
  buildInv();
  initLutCurve();

  prefs.begin("blob", false);   // keep the old namespace so the calibration survives the rename
  if (prefs.getBytes("cal", &cal, sizeof(cal)) != sizeof(cal) || cal.magic != CAL_MAGIC) calibrate();

  sdProbe();
  for (int i = 0; i < NB; i++) b[i] = {W / 2.0f + frand(-20, 20), H / 2.0f + frand(-20, 20), 0, 0, 10};
  patBegin();
  soundBegin();
  netBegin(&tft);
}

void loop() {
  static uint32_t last = millis(), frames = 0, lastReport = millis();
  uint32_t now = millis();
  float dt = min(0.05f, (now - last) / 1000.0f);
  last = now;
  float t = now / 1000.0f;

  netLoop();
  step(t, dt);
  if (!pat.screenOff) render(t);
  else delay(30);   // screen off at night: keep sensing touch, skip drawing

  frames++;
  if (now - lastReport > 10000) {
    netlog("pat: %.1f fps, %s, heap %u\n", frames * 1000.0f / (now - lastReport), pat.stateName, ESP.getFreeHeap());
    frames = 0; lastReport = now;
  }
}

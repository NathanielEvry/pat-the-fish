#include "sound.h"
#include "net.h"
#include <driver/dac.h>
#include <hal/dac_ll.h>

static constexpr int RATE = 16000;
static constexpr int RING = 1024;                   // 64 ms of audio
static constexpr float HARD_CAP = 0.5f;             // max swing: +-64 of 128 around mid-rail

static volatile uint8_t ring[RING];
static volatile uint32_t rHead = 0, rTail = 0;      // task writes head, ISR reads tail
static volatile uint32_t ticks = 0, nonMid = 0;     // diagnostics: ISR calls, non-silent samples written
static hw_timer_t* timer;
static int volumePct = 40;
// Amp enable: GPIO4, LOW = on (LCDWiki E32R28T docs, confirmed by ear 2026-12-14).
// On while sound is queued/playing; stays on (idle hiss accepted) until 30 s of silence, so
// back-to-back sounds never wait for the amp to wake.
static constexpr int PIN_AMP_EN = 4;
static volatile uint32_t lastSoundMs = 0;
static bool ampForced = false;
static void ampOn() { lastSoundMs = millis(); digitalWrite(PIN_AMP_EN, LOW); }
static bool muted = false, nightMuted = false;

enum Wave : uint8_t { SINE, TRI, SQR };
struct Note { float f0, f1; uint16_t ms; float vol; Wave wave; float vib; };
static QueueHandle_t q;
static volatile bool flush = false;

static float sineTab[256];

static void IRAM_ATTR onTick() {
  ticks++;
  uint32_t t = rTail;
  if (t != rHead) { uint8_t v = ring[t]; if (v != 128) nonMid++; dac_ll_update_output_value(DAC_CHANNEL_2, v); rTail = (t + 1) % RING; }
}

static void synthTask(void*) {
  Note n; bool active = false;
  float phase = 0, elapsed = 0, dur = 0;
  for (;;) {
    if (flush) { xQueueReset(q); active = false; flush = false; }
    while (((rHead + 1) % RING) != rTail) {
      if (!active && xQueueReceive(q, &n, 0) == pdTRUE) { active = true; elapsed = 0; dur = n.ms / 1000.0f; }
      float s = 0;
      if (active) {
        float u = elapsed / dur;
        float f = n.f0 * powf(n.f1 / n.f0, u);                // exponential glide
        if (n.vib > 0) f *= 1 + 0.03f * n.vib * sinf(elapsed * 38);
        phase += f / RATE; phase -= (int)phase;
        float w;
        switch (n.wave) {
          case TRI: w = 4 * fabsf(phase - 0.5f) - 1; break;
          case SQR: w = (phase < 0.5f ? 0.8f : -0.8f); break;
          default: w = sineTab[(int)(phase * 256) & 255]; break;
        }
        float env = min(1.0f, elapsed / 0.006f) * powf(1 - u, 1.4f);  // quick attack, soft decay
        s = w * env * n.vol;
        elapsed += 1.0f / RATE;
        if (elapsed >= dur) active = false;
      }
      float gain = (muted || nightMuted) ? 0 : HARD_CAP * volumePct / 100.0f;
      int v = 128 + (int)(s * gain * 127);
      ring[rHead] = (uint8_t)constrain(v, 0, 255);
      rHead = (rHead + 1) % RING;
    }
    if (!ampForced && !active && uxQueueMessagesWaiting(q) == 0 && millis() - lastSoundMs > 30000) digitalWrite(PIN_AMP_EN, HIGH);
    if (active) lastSoundMs = millis();
    vTaskDelay(pdMS_TO_TICKS(8));
  }
}

void soundBegin() {
  for (int i = 0; i < 256; i++) sineTab[i] = sinf(i * 2 * PI / 256);
  pinMode(PIN_AMP_EN, OUTPUT); digitalWrite(PIN_AMP_EN, HIGH);   // amp off until needed
  dac_output_enable(DAC_CHANNEL_2);              // GPIO26 only; GPIO25 (touch clock) untouched
  dac_ll_update_output_value(DAC_CHANNEL_2, 128);
  for (auto& r : ring) r = 128;
  q = xQueueCreate(24, sizeof(Note));
  xTaskCreatePinnedToCore(synthTask, "synth", 3072, nullptr, 2, nullptr, 0);
  timer = timerBegin(1, 80, true);               // 1 MHz tick
  timerAttachInterrupt(timer, &onTick, true);
  timerAlarmWrite(timer, 1000000 / RATE, true);
  timerAlarmEnable(timer);
}

static void push(float f0, float f1, int ms, float vol, Wave w = SINE, float vib = 0) {
  if (muted || nightMuted) return;   // don't even wake the amp (no hiss at night)
  Note n{f0, f1, (uint16_t)ms, vol, w, vib};
  ampOn();   // wakes during the ring buffer's ~64 ms latency, so the first note isn't clipped
  xQueueSend(q, &n, 0);
}
static void rest(int ms) { push(100, 100, ms, 0); }

void soundBeep(float hz, int ms, float vol) { push(hz, hz, constrain(ms, 10, 3000), constrain(vol, 0.0f, 1.0f)); }
void soundStop() { flush = true; }
void soundVolume(int pct) { volumePct = constrain(pct, 0, 100); }
int soundVolume() { return volumePct; }
void soundMute(bool m) { muted = m; if (m) flush = true; }
void soundNightMute(bool m) { if (m && !nightMuted) flush = true; nightMuted = m; }

// Gibber-speak (Animal Crossing x Banjo-Kazooie): every letter is a pitched blip on a pentatonic
// scale, vowels a touch longer and wobblier, plus a little random detune so it never sounds robotic.
void soundSyllable(char c, float mul, float vol) {
  static const int steps[7] = {0, 2, 4, 7, 9, 12, 14};
  char l = tolower(c);
  int idx = isdigit((unsigned char)l) ? (l - '0') % 7 : ((l - 'a') % 7 + 7) % 7;
  float f = 340 * mul * powf(2, steps[idx] / 12.0f) * (1 + ((int)(esp_random() % 100) - 50) / 1500.0f);
  if (strchr("aeiouy", l)) push(f * 0.95f, f * 1.06f, 70, vol, TRI, 0.6f);
  else push(f * 1.18f, f, 42, vol * 0.85f, TRI);
}
bool soundMuted() { return muted; }

// Pat's voice. Watery sine glides, mostly.
struct Named { const char* name; void (*fn)(); };
static const Named SOUNDS[] = {
  {"test",   [] { push(440, 440, 400, 1); }},
  {"bloop",  [] { push(260, 820, 140, 1); }},
  {"pop",    [] { push(900, 2200, 45, 0.6f); }},
  {"bloops", [] { push(300, 700, 90, .8f); rest(60); push(380, 900, 80, .7f); rest(50); push(450, 1100, 70, .6f); }},
  {"boop",   [] { push(520, 1250, 90, 1, TRI); push(1250, 700, 110, .8f, TRI); }},
  {"eep",    [] { push(1300, 2600, 70, 1, TRI); rest(30); push(2400, 1900, 90, .7f, TRI); }},
  {"yawn",   [] { push(420, 520, 300, .7f, SINE, 1); push(520, 190, 900, .7f, SINE, 1); }},
  {"happy",  [] { push(520, 560, 90, .8f, TRI); rest(30); push(660, 700, 90, .8f, TRI); rest(30); push(880, 940, 140, .8f, TRI); }},
  {"wiggle", [] { for (int i = 0; i < 4; i++) { push(500 + i * 60, 700 + i * 60, 60, .6f, TRI); rest(25); } }},
  {"whirl",  [] { push(300, 1400, 600, .6f, SINE, 1); push(1400, 500, 500, .5f, SINE, 1); }},
  {"hm",     [] { push(300, 260, 160, .6f, TRI); rest(60); push(300, 330, 160, .6f, TRI); }},
  {"hmm?",   [] { push(280, 270, 200, .6f, TRI); push(270, 480, 220, .6f, TRI); }},
  {"snore",  [] { push(95, 120, 900, .45f, TRI, 1); rest(250); push(140, 90, 700, .35f, TRI); }},
  {"scream", [] { push(700, 1500, 180, 1, SQR, 1); push(1500, 1250, 650, 1, SQR, 2); push(1250, 450, 450, 1, SQR, 1); }},
  {"huff",   [] { push(240, 160, 220, .7f, TRI); }},
  {"nom",    [] { push(330, 420, 60, .7f, TRI); rest(40); push(300, 380, 60, .7f, TRI); }},
  {"hello",  [] { push(400, 640, 120, .9f, TRI); rest(40); push(640, 520, 160, .9f, TRI); }},
};

bool soundPlay(const String& name) {
  for (auto& s : SOUNDS) if (name == s.name) { s.fn(); return true; }
  return false;
}
String soundList() { String r; for (auto& s : SOUNDS) { r += s.name; r += ' '; } return r; }

String soundDebug() {
  return String("isr ticks ") + ticks + ", non-silent samples " + nonMid + ", ring " + ((rHead - rTail + RING) % RING) +
         ", volume " + volumePct + (muted ? " (muted)" : "");
}

// amp on|auto|off: force the amp on, return to automatic, or force it off.
String soundAmp(const String& m) {
  if (m == "on") { ampForced = true; digitalWrite(PIN_AMP_EN, LOW); }
  else if (m == "auto") { ampForced = false; }
  else if (m == "off") { ampForced = true; digitalWrite(PIN_AMP_EN, HIGH); }
  else return "err amp on|auto|off";
  return "ok amp " + m;
}

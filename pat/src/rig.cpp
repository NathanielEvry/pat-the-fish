// Pat the Fish: rig / brain. See include/pat.h for the model.
#include "pat.h"
#include "net.h"
#include "sound.h"
#include <vector>

PatOut pat;

static constexpr float W = 240, H = 320;
static const char* const CH_NAMES[CH_COUNT] = {
  "excite", "sleep", "eye_open", "eye_size", "squish", "size", "wag", "flap",
  "glow", "spin", "bob", "offx", "offy", "gazex", "gazey", "mouth", "alarm"};

static float frand(float a, float b) { return a + (b - a) * (esp_random() / 4294967295.0f); }
static float smooth(float x) { return x * x * (3 - 2 * x); }

// =====================================================================
// Actions (emotes): keyframe tracks on channels + timed events
// =====================================================================
struct Key { float t, v; };
struct Track { Ch ch; const Key* k; uint8_t n; };
enum Ev : uint8_t { EV_IMPULSE, EV_BUBBLES, EV_ZED };
struct Event { float t; Ev type; float a; };
struct Action { const char* name; float dur; const Track* tr; uint8_t ntr; const Event* ev; uint8_t nev; bool listed; };
#define LEN(a) (uint8_t)(sizeof(a) / sizeof(a[0]))
#define TRACK(ch, keys) {ch, keys, LEN(keys)}

// blink
static const Key kBlink[] = {{0, 0}, {.07f, -1}, {.16f, 0}};
static const Track tBlink[] = {TRACK(CH_EYE_OPEN, kBlink)};
// boop: squash + wide eyes + goo flies out
static const Key kBoopSq[] = {{0, 0}, {.05f, 1}, {.7f, 0}};
static const Key kBoopEye[] = {{0, 0}, {.05f, .4f}, {.7f, 0}};
static const Track tBoop[] = {TRACK(CH_SQUISH, kBoopSq), TRACK(CH_EYE_SIZE, kBoopEye)};
static const Event eBoop[] = {{0, EV_IMPULSE, 1}, {.1f, EV_BUBBLES, 2}};
// wiggle
static const Key kWigWag[] = {{0, 0}, {.2f, 1.5f}, {1.2f, 1.5f}, {1.5f, 0}};
static const Key kWigSpin[] = {{0, 0}, {.2f, 1}, {1.3f, 0}};
static const Track tWiggle[] = {TRACK(CH_WAG, kWigWag), TRACK(CH_SPIN, kWigSpin)};
// startle
static const Key kStEye[] = {{0, .7f}, {.9f, 0}};
static const Key kStSq[] = {{0, -.6f}, {.25f, .3f}, {.8f, 0}};
static const Key kStMouth[] = {{0, 1}, {.8f, 0}};
static const Track tStartle[] = {TRACK(CH_EYE_SIZE, kStEye), TRACK(CH_SQUISH, kStSq), TRACK(CH_MOUTH, kStMouth)};
static const Event eStartle[] = {{0, EV_IMPULSE, 1.4f}, {0, EV_BUBBLES, 6}};
// yawn
static const Key kYawnEye[] = {{0, 0}, {.4f, -.7f}, {1.6f, -.7f}, {2, 0}};
static const Key kYawnSize[] = {{0, 0}, {.8f, .12f}, {1.6f, .12f}, {2, 0}};
static const Key kYawnMouth[] = {{0, 0}, {.5f, 1}, {1.5f, 1}, {2, 0}};
static const Track tYawn[] = {TRACK(CH_EYE_OPEN, kYawnEye), TRACK(CH_SIZE, kYawnSize), TRACK(CH_MOUTH, kYawnMouth)};
static const Event eYawn[] = {{1.1f, EV_BUBBLES, 1}};
// bubbles
static const Key kBubMouth[] = {{0, 0}, {.1f, 1}, {.8f, 1}, {1, 0}};
static const Track tBubbles[] = {TRACK(CH_MOUTH, kBubMouth)};
static const Event eBubbles[] = {{.15f, EV_BUBBLES, 2}, {.4f, EV_BUBBLES, 2}, {.65f, EV_BUBBLES, 2}};
// nod
static const Key kNod[] = {{0, 0}, {.2f, 10}, {.45f, -4}, {.7f, 8}, {1, 0}};
static const Track tNod[] = {TRACK(CH_OFFY, kNod)};
// spin (goo whirl)
static const Key kSpin[] = {{0, 0}, {.2f, 3}, {1.4f, 3}, {1.8f, 0}};
static const Track tSpin[] = {TRACK(CH_SPIN, kSpin)};
// happy: squinty ^^ eyes, extra wag
static const Key kHapEye[] = {{0, 0}, {.2f, -.5f}, {1.6f, -.5f}, {1.9f, 0}};
static const Key kHapEx[] = {{0, 0}, {.2f, .6f}, {1.6f, .6f}, {1.9f, 0}};
static const Key kHapWag[] = {{0, 0}, {.2f, .8f}, {1.6f, .8f}, {1.9f, 0}};
static const Track tHappy[] = {TRACK(CH_EYE_OPEN, kHapEye), TRACK(CH_EXCITE, kHapEx), TRACK(CH_WAG, kHapWag)};
// peek: look around
static const Key kPeek[] = {{0, 0}, {.3f, -1}, {.9f, -1}, {1.2f, 1}, {1.8f, 1}, {2.1f, 0}};
static const Track tPeek[] = {TRACK(CH_GAZEX, kPeek)};
// dance (loops nicely)
static const Key kDanX[] = {{0, 0}, {.25f, 14}, {.5f, 0}, {.75f, -14}, {1, 0}};
static const Key kDanY[] = {{0, 0}, {.125f, -6}, {.25f, 0}, {.375f, -6}, {.5f, 0}, {.625f, -6}, {.75f, 0}, {.875f, -6}, {1, 0}};
static const Key kDanWag[] = {{0, 1}, {1, 1}};
static const Track tDance[] = {TRACK(CH_OFFX, kDanX), TRACK(CH_OFFY, kDanY), TRACK(CH_WAG, kDanWag)};
// snore (loop while asleep)
static const Key kSnore[] = {{0, 0}, {1.5f, .08f}, {3, 0}};
static const Track tSnore[] = {TRACK(CH_SIZE, kSnore)};
static const Event eSnore[] = {{.5f, EV_ZED, 1}, {2.2f, EV_BUBBLES, 1}};

// SCREAM (rare reaction to touches Pat doesn't like)
static const Key kScrEye[] = {{0, 0}, {.06f, 1.3f}, {1.2f, 1.1f}, {1.5f, 0}};
static const Key kScrMouth[] = {{0, 0}, {.06f, 1}, {1.25f, 1}, {1.5f, 0}};
static const Key kScrSq[] = {{0, 0}, {.06f, -.8f}, {1.2f, -.5f}, {1.5f, 0}};
static const Key kScrAlarm[] = {{0, 0}, {.05f, 1}, {1.1f, 1}, {1.5f, 0}};
static const Key kScrShake[] = {{0, 0}, {.05f, 7}, {.1f, -7}, {.15f, 7}, {.2f, -7}, {.25f, 7}, {.3f, -7}, {.35f, 7}, {.4f, -7},
  {.45f, 7}, {.5f, -7}, {.55f, 7}, {.6f, -7}, {.65f, 6}, {.7f, -6}, {.75f, 5}, {.8f, -5}, {.9f, 4}, {1.0f, -3}, {1.2f, 2}, {1.5f, 0}};
static const Track tScream[] = {TRACK(CH_EYE_SIZE, kScrEye), TRACK(CH_MOUTH, kScrMouth), TRACK(CH_SQUISH, kScrSq),
  TRACK(CH_ALARM, kScrAlarm), TRACK(CH_OFFX, kScrShake)};
static const Event eScream[] = {{0, EV_IMPULSE, 1.6f}, {0, EV_BUBBLES, 8}};
// huff: annoyed squint + small shake (the usual reaction to touches Pat doesn't like)
static const Key kHufEye[] = {{0, 0}, {.1f, -.45f}, {1.0f, -.45f}, {1.3f, 0}};
static const Key kHufShake[] = {{0, 0}, {.1f, 4}, {.2f, -4}, {.3f, 3}, {.4f, -3}, {.55f, 0}};
static const Track tHuff[] = {TRACK(CH_EYE_OPEN, kHufEye), TRACK(CH_OFFX, kHufShake)};
// chomp (eating a flake)
static const Key kChomp[] = {{0, 0}, {.08f, 1}, {.16f, 0}, {.24f, 1}, {.32f, 0}};
static const Track tChomp[] = {TRACK(CH_MOUTH, kChomp)};

static const Action ACTIONS[] = {
  {"scream", 1.5f, tScream, LEN(tScream), eScream, LEN(eScream), true},
  {"huff", 1.3f, tHuff, LEN(tHuff), nullptr, 0, true},
  {"chomp", .32f, tChomp, LEN(tChomp), nullptr, 0, true},
  {"blink", .16f, tBlink, LEN(tBlink), nullptr, 0, false},
  {"boop", .7f, tBoop, LEN(tBoop), eBoop, LEN(eBoop), true},
  {"wiggle", 1.5f, tWiggle, LEN(tWiggle), nullptr, 0, true},
  {"startle", .9f, tStartle, LEN(tStartle), eStartle, LEN(eStartle), true},
  {"yawn", 2, tYawn, LEN(tYawn), eYawn, LEN(eYawn), true},
  {"bubbles", 1, tBubbles, LEN(tBubbles), eBubbles, LEN(eBubbles), true},
  {"nod", 1, tNod, LEN(tNod), nullptr, 0, true},
  {"spin", 1.8f, tSpin, LEN(tSpin), nullptr, 0, true},
  {"happy", 1.9f, tHappy, LEN(tHappy), nullptr, 0, true},
  {"peek", 2.1f, tPeek, LEN(tPeek), nullptr, 0, true},
  {"dance", 1, tDance, LEN(tDance), nullptr, 0, true},
  {"snore", 3, tSnore, LEN(tSnore), eSnore, LEN(eSnore), true},
};
static const Action* findAction(const String& n) {
  for (auto& a : ACTIONS) if (n == a.name) return &a;
  return nullptr;
}

// emote -> Pat's voice (sound.cpp)
static const char* voiceFor(const char* emote) {
  static const char* const MAP[][2] = {{"boop", "boop"}, {"startle", "eep"}, {"yawn", "yawn"}, {"bubbles", "bloops"},
    {"happy", "happy"}, {"wiggle", "wiggle"}, {"spin", "whirl"}, {"nod", "hm"}, {"peek", "hmm?"},
    {"scream", "scream"}, {"huff", "huff"}, {"chomp", "nom"}};
  for (auto& m : MAP) if (!strcmp(emote, m[0])) return m[1];
  return nullptr;
}

struct Playing { const Action* a; float t, prevT, fade; bool loop, stopping; };
static Playing playing[8];

static void play(const Action* a, bool loop = false, bool voice = true) {
  if (voice) if (const char* v = voiceFor(a->name)) soundPlay(v);
  for (auto& p : playing) if (p.a == a) { p.t = 0; p.prevT = -1; p.fade = 1; p.loop = loop; p.stopping = false; return; }
  for (auto& p : playing) if (!p.a) { p = {a, 0, -1, 1, loop, false}; return; }
  playing[0] = {a, 0, -1, 1, loop, false};   // full: steal the oldest slot
}
static void stopAction(const Action* a) { for (auto& p : playing) if (p.a && (!a || p.a == a)) p.stopping = true; }
static bool isPlaying(const Action* a) { for (auto& p : playing) if (p.a == a && !p.stopping) return true; return false; }

static float sampleTrack(const Track& tr, float t) {
  if (t <= tr.k[0].t) return tr.k[0].v;
  for (int i = 1; i < tr.n; i++)
    if (t <= tr.k[i].t) {
      float u = (t - tr.k[i - 1].t) / (tr.k[i].t - tr.k[i - 1].t);
      return tr.k[i - 1].v + (tr.k[i].v - tr.k[i - 1].v) * smooth(u);
    }
  return tr.k[tr.n - 1].v;
}

static void fireEvent(const Event& e) {
  switch (e.type) {
    case EV_IMPULSE: pat.impulse = max(pat.impulse, e.a); break;
    case EV_BUBBLES: pat.bubbles += (int)e.a; break;
    case EV_ZED: pat.zeds += (int)e.a; soundPlay("snore"); break;
  }
}

// =====================================================================
// State machine + presence
// =====================================================================
enum State : uint8_t { ST_IDLE, ST_CURIOUS, ST_PLAYFUL, ST_SLEEPY, ST_ASLEEP, ST_STARTLED, ST_COUNT };
static const char* const ST_NAMES[ST_COUNT] = {"idle", "curious", "playful", "sleepy", "asleep", "startled"};

static State state = ST_IDLE;
static float stateT = 0;
static bool autonomy = true;
static float presence = 1, lastSeen = 0, lastTouch = 0, nextIdleEmote = 8, nextBlink = 2;
static float satiety = .6f;                 // 0 starving .. 1 full (.. 1.5 stuffed); drains over ~40 min
static float screamChance = .15f;           // odds a disliked touch gets a SCREAM instead of a huff
static float boopTimes[4] = {-99, -99, -99, -99};
static float playLeft = 0, nextPlay = 20, nextHungryAsk = 30, lastBallJoy = -99;
static float now_t = 0;

// speech: typewriter + gibber
static float sayClock = 0, sayPause = 0, talkMouth = 0;
static void sayText(const char* text, bool voiced) {
  strlcpy(pat.say, text, sizeof(pat.say));
  pat.sayLen = strlen(pat.say);
  pat.sayShown = voiced ? 0 : pat.sayLen;
  pat.sayId++;
  sayClock = 0; sayPause = 0;
  pat.sayLeft = pat.sayLen ? 2.2f + pat.sayLen * 0.05f : 0;
}
static void gibber(char c) {
  float prog = (float)pat.sayShown / max<int>(1, pat.sayLen);
  bool q = strchr(pat.say, '?'), ex = strchr(pat.say, '!');
  float mul = 1 + (q ? 0.3f * prog * prog : 0) + (ex ? 0.12f : 0) + pat.ch[CH_EXCITE] * 0.1f - pat.ch[CH_SLEEP] * 0.2f;
  soundSyllable(c, mul, isupper((unsigned char)c) ? 1.0f : 0.75f);
  talkMouth = 1;
}

// look pad: a direction, not a point
static float gazeDX = 0, gazeDY = 0, gazeLeft = 0;

// night mode: silent + dim after nightStart; an interaction brings the screen back (still silent);
// 60 s after the last interaction the screen goes off until the next one.
enum NightMode : uint8_t { NM_AUTO, NM_FORCE, NM_DISABLED };
enum NightPhase : uint8_t { NP_DAY, NP_DIM, NP_AWAKE, NP_OFF };
static const char* const NM_NAMES[] = {"auto", "forced", "disabled"};
static const char* const NP_NAMES[] = {"day", "dim", "awake", "off"};
static NightMode nightMode = NM_AUTO;
static NightPhase nightPhase = NP_DAY;
static int nightStart = 23, nightEnd = 7, curHour = -1, curMin = -1;
static float lastInteract = -999, timeCheck = 0;
static bool inSeq = false;                  // commands run by `seq` are automation, not interaction
static void interacted() { lastInteract = now_t; }

static void stateTargets(State s, float* o) {
  const float def[CH_COUNT] = {.1f, 0, 1, 1, 0, 1, .5f, .5f, .5f, .4f, .5f, 0, 0, 0, 0, 0};
  memcpy(o, def, sizeof(def));
  switch (s) {
    case ST_IDLE: break;
    case ST_CURIOUS: o[CH_EXCITE] = .35f; o[CH_EYE_SIZE] = 1.25f; o[CH_WAG] = .6f; o[CH_FLAP] = .7f; o[CH_GLOW] = .65f; o[CH_SPIN] = .5f; break;
    case ST_PLAYFUL: o[CH_EXCITE] = 1; o[CH_EYE_SIZE] = 1.2f; o[CH_WAG] = 1; o[CH_FLAP] = 1; o[CH_GLOW] = 1; o[CH_SPIN] = 1; o[CH_BOB] = .4f; break;
    case ST_SLEEPY: o[CH_EXCITE] = 0; o[CH_SLEEP] = .6f; o[CH_EYE_OPEN] = .45f; o[CH_WAG] = .25f; o[CH_FLAP] = .3f; o[CH_GLOW] = .3f; o[CH_SPIN] = .2f; o[CH_BOB] = .8f; break;
    case ST_ASLEEP: o[CH_EXCITE] = 0; o[CH_SLEEP] = 1; o[CH_EYE_OPEN] = 0; o[CH_WAG] = .1f; o[CH_FLAP] = .15f; o[CH_GLOW] = .12f; o[CH_SPIN] = .1f; o[CH_BOB] = 1; break;
    case ST_STARTLED: o[CH_EXCITE] = 1; o[CH_EYE_SIZE] = 1.5f; o[CH_WAG] = 1.4f; o[CH_FLAP] = 1.4f; o[CH_GLOW] = 1; o[CH_SPIN] = 1.6f; break;
    default: break;
  }
}

static void enterState(State s) {
  if (s == state) { stateT = 0; return; }
  State prev = state;
  netlog("pat: %s -> %s\n", ST_NAMES[prev], ST_NAMES[s]);
  if (prev == ST_ASLEEP) stopAction(findAction("snore"));
  state = s; stateT = 0;
  switch (s) {
    case ST_PLAYFUL: if (prev == ST_IDLE || prev == ST_CURIOUS) play(findAction("wiggle"), false, false); break;
    case ST_STARTLED: play(findAction("startle")); break;
    case ST_SLEEPY: play(findAction("yawn")); break;
    case ST_ASLEEP: play(findAction("snore"), true); break;
    case ST_CURIOUS: play(findAction(prev == ST_ASLEEP ? "yawn" : "peek")); break;
    default: break;
  }
}

static void autonomous(float dt, const PatInput& in) {
  float sinceTouch = stateT;  // only used as a fallback below
  (void)sinceTouch;
  switch (state) {
    case ST_STARTLED: if (stateT > 1.2f) enterState(ST_PLAYFUL); break;
    case ST_PLAYFUL: if (!in.touching && lastTouch > 4) enterState(ST_IDLE); break;
    case ST_CURIOUS: if (stateT > 10) enterState(ST_IDLE); break;
    case ST_IDLE:
      if (presence < .15f && stateT > 15) enterState(ST_SLEEPY);
      else if ((nextIdleEmote -= dt) <= 0) {
        static const char* idleEmotes[] = {"bubbles", "peek", "nod", "wiggle", "spin", "happy", "bubbles"};
        play(findAction(idleEmotes[esp_random() % 7]), false, presence > .25f);   // only chatter when someone's around
        nextIdleEmote = frand(6, 14);
      }
      break;
    case ST_SLEEPY: if (presence > .4f) enterState(ST_CURIOUS); else if (stateT > 10) enterState(ST_ASLEEP); break;
    case ST_ASLEEP: if (presence > .4f) enterState(ST_CURIOUS); break;
    default: break;
  }
}

// =====================================================================
// Flows (where Pat swims)
// =====================================================================
enum Flow : uint8_t { FL_WANDER, FL_FOLLOW, FL_HOLD, FL_ORBIT, FL_PATROL, FL_PATH, FL_HOME, FL_COUNT };
static const char* const FL_NAMES[FL_COUNT] = {"wander", "follow", "hold", "orbit", "patrol", "path", "home"};
static Flow flow = FL_WANDER;
static float holdX = W / 2, holdY = H / 2, orbR = 60, orbSp = .5f, patrolY = H / 2;
static float pathX[8], pathY[8]; static int pathN = 0, pathI = 0;
static float lastTX = W / 2, lastTY = H / 2;

static void flowGoal(float t, const PatInput& in, float& gx, float& gy, float& k) {
  float awake = 1 - pat.ch[CH_SLEEP];
  k = 1.6f;                                   // floaty by default
  switch (flow) {
    case FL_WANDER:
      gx = W / 2 + (sinf(t * .21f) * 70 + sinf(t * .53f) * 16) * awake;
      gy = H / 2 + (sinf(t * .13f + 1) * 95 + sinf(t * .41f) * 20) * awake + pat.ch[CH_SLEEP] * 55;
      break;
    case FL_FOLLOW: gx = lastTX; gy = lastTY; k = 2.4f; break;
    case FL_HOLD: gx = holdX; gy = holdY; k = 2.2f; break;
    case FL_ORBIT: gx = W / 2 + cosf(t * orbSp) * orbR; gy = H / 2 + sinf(t * orbSp) * orbR * 1.2f; k = 2.4f; break;
    case FL_PATROL: gx = W / 2 + sinf(t * .18f) * 85; gy = patrolY + sinf(t * .5f) * 8; break;
    case FL_PATH:
      if (pathN == 0) { gx = W / 2; gy = H / 2; break; }
      if (hypotf(in.bodyX - pathX[pathI], in.bodyY - pathY[pathI]) < 18) pathI = (pathI + 1) % pathN;
      gx = pathX[pathI]; gy = pathY[pathI]; k = 2.2f;
      break;
    default: gx = W / 2; gy = H / 2; break;
  }
  if (in.touching && !in.grabbingBall) { gx = in.tx; gy = in.ty; k = 4.5f; }   // a finger always wins
}

// =====================================================================
// Overrides, look, speech, sequencer
// =====================================================================
static float base[CH_COUNT], ovVal[CH_COUNT], ovLeft[CH_COUNT];   // ovLeft: <0 none, >1e8 forever
static float lookLeft = 0;

struct Seq { std::vector<String> steps; int i = 0; float wait = 0; bool loop = false, running = false; } seq;

void patBegin() {
  stateTargets(ST_IDLE, base);
  for (int c = 0; c < CH_COUNT; c++) { ovLeft[c] = -1; pat.ch[c] = base[c]; }
  pat.goalX = W / 2; pat.goalY = H / 2; pat.goalK = 1.6f;
  pat.stateName = ST_NAMES[state];
  pat.say[0] = 0;
}

void patUpdate(float t, float dt, const PatInput& in) {
  // ---- presence ----
  now_t = t;
  bool fingerOnPat = in.touching && !in.grabbingBall;     // a finger holding the ball isn't "touching Pat"
  if (in.touching) { presence = 1; lastSeen = 0; lastTouch = 0; }
  if (fingerOnPat) { lastTX = in.tx; lastTY = in.ty; }
  else { lastSeen += dt; lastTouch += dt; }
  presence = max(0.0f, presence - dt / 45.0f);

  // ---- touch reactions (always on, even with autonomy off) ----
  // ---- night mode ----
  bool wakeTap = in.touchDown && nightPhase == NP_OFF;   // this tap only turns the screen on
  if (in.touchDown) interacted();
  if ((timeCheck -= dt) <= 0) {
    timeCheck = 5;
    struct tm tm;
    if (getLocalTime(&tm, 0) && tm.tm_year > 120) { curHour = tm.tm_hour; curMin = tm.tm_min; }
  }
  bool inWindow = curHour >= 0 && (nightStart > nightEnd ? (curHour >= nightStart || curHour < nightEnd)
                                                         : (curHour >= nightStart && curHour < nightEnd));
  bool night = nightMode == NM_FORCE || (nightMode == NM_AUTO && inWindow);
  if (!night) { if (nightPhase != NP_DAY) netlog("pat: good morning\n"); nightPhase = NP_DAY; }
  else {
    if (nightPhase == NP_DAY) { nightPhase = NP_DIM; netlog("pat: night mode\n"); if (autonomy && state != ST_ASLEEP) enterState(ST_SLEEPY); }
    if (t - lastInteract < 60) nightPhase = NP_AWAKE;
    else if (nightPhase == NP_AWAKE) nightPhase = NP_OFF;
  }
  pat.night = night;
  pat.screenOff = nightPhase == NP_OFF;
  pat.brightness = nightPhase == NP_DIM ? .12f : nightPhase == NP_AWAKE ? .7f : 1;
  soundNightMute(night);

  if (in.touchDown && !wakeTap) {
    bool wasAsleep = state == ST_ASLEEP || (state == ST_SLEEPY && stateT > 3);
    bool eating = pat.wantsFood;
    if (wasAsleep) enterState(ST_STARTLED);
    else if (autonomy && state != ST_STARTLED) enterState(ST_PLAYFUL);
    if (in.boopedBody) {
      memmove(boopTimes, boopTimes + 1, sizeof(float) * 3); boopTimes[3] = t;
      bool pestered = t - boopTimes[1] < 2.5f;           // 3 boops inside 2.5 s
      // touches Pat doesn't like: woken up, pestered, or booped mid-meal
      if (wasAsleep || pestered || eating) {
        if (frand(0, 1) < screamChance) { play(findAction("scream")); sayText("AAAAAA!", false); netlog("pat: SCREAM\n"); }
        else play(findAction("huff"));
      } else play(findAction("boop"));
    } else if (wasAsleep && frand(0, 1) < screamChance) {   // woken by a touch anywhere
      play(findAction("scream")); sayText("AAAAAA!", false);
    }
  }
  if (in.touching && state == ST_PLAYFUL) stateT = 0;

  // ---- appetite ----
  satiety = max(0.0f, satiety - dt / 2400.0f);
  if (in.ate) {
    bool wasFull = satiety >= 1;
    satiety = min(1.5f, satiety + .12f);
    play(findAction("chomp"));
    if (!wasFull && satiety >= 1) { play(findAction("happy")); sayText("full!", true); }
  }
  if (state == ST_IDLE && satiety < .25f && presence > .25f && (nextHungryAsk -= dt) <= 0) {
    sayText("...food?", true); play(findAction("peek"));
    nextHungryAsk = frand(60, 120);
  }

  // ---- play with the ball ----
  playLeft = max(0.0f, playLeft - dt);
  if (in.ballThrown) playLeft = 10;
  if (in.ballOn && (state == ST_IDLE || state == ST_PLAYFUL) && (nextPlay -= dt) <= 0) { playLeft = frand(8, 14); nextPlay = frand(15, 35); }
  if (in.ballHit && t - lastBallJoy > 4 && frand(0, 1) < .35f) { play(findAction("happy")); lastBallJoy = t; }

  stateT += dt;
  if (autonomy) autonomous(dt, in);

  // ---- auto blink (not while asleep) ----
  if ((nextBlink -= dt) <= 0) {
    if (state != ST_ASLEEP) play(findAction("blink"));
    nextBlink = frand(1.8f, 5.5f) * (state == ST_SLEEPY ? 2 : 1);
  }

  // ---- sequencer ----
  if (seq.running) {
    seq.wait -= dt;
    int guard = 0;
    while (seq.running && seq.wait <= 0 && guard++ < 16) {
      if (seq.i >= (int)seq.steps.size()) { if (seq.loop && !seq.steps.empty()) seq.i = 0; else { seq.running = false; break; } }
      String step = seq.steps[seq.i++];
      if (step.startsWith("wait ")) seq.wait = step.substring(5).toFloat();
      else if (!step.startsWith("seq")) { inSeq = true; patCommand(step); inSeq = false; }   // no nested seqs
    }
  }

  // ---- speech typewriter + gibber ----
  if (pat.sayShown < pat.sayLen) {
    if (sayPause > 0) sayPause -= dt;
    else {
      sayClock += dt * 15;                       // chars per second
      while (sayClock >= 1 && pat.sayShown < pat.sayLen) {
        sayClock -= 1;
        char c = pat.say[pat.sayShown++];
        if (isalnum((unsigned char)c)) gibber(c);
        else if (strchr(".,!?;:", c)) { sayPause = c == ',' ? 0.12f : 0.28f; sayClock = 0; break; }
      }
    }
  } else if (pat.sayLeft > 0) pat.sayLeft -= dt;
  talkMouth = max(0.0f, talkMouth - dt * 9);

  // ---- channels: base eases to state targets, actions add, overrides replace ----
  float target[CH_COUNT];
  stateTargets(state, target);
  float ease = 1 - expf(-dt * 1.8f);
  for (int c = 0; c < CH_COUNT; c++) base[c] += (target[c] - base[c]) * ease;
  float val[CH_COUNT];
  memcpy(val, base, sizeof(val));
  for (auto& p : playing) {
    if (!p.a) continue;
    p.prevT = p.t; p.t += dt;
    for (int e = 0; e < p.a->nev; e++) if (p.a->ev[e].t > p.prevT - 1e-6f && p.a->ev[e].t <= p.t && !p.stopping) fireEvent(p.a->ev[e]);
    if (p.t >= p.a->dur) {
      if (p.loop && !p.stopping) { p.t -= p.a->dur; p.prevT = -1e-3f; }
      else { p.a = nullptr; continue; }
    }
    if (p.stopping) { p.fade -= dt * 4; if (p.fade <= 0) { p.a = nullptr; continue; } }
    for (int k = 0; k < p.a->ntr; k++) val[p.a->tr[k].ch] += sampleTrack(p.a->tr[k], p.t) * p.fade;
  }
  for (int c = 0; c < CH_COUNT; c++) {
    if (ovLeft[c] >= 0) { val[c] = ovVal[c]; ovLeft[c] -= dt; if (ovLeft[c] < 0) ovLeft[c] = -1; }
    pat.ch[c] = val[c];
  }
  pat.ch[CH_EYE_OPEN] = constrain(pat.ch[CH_EYE_OPEN], 0.0f, 1.2f);
  pat.ch[CH_SLEEP] = constrain(pat.ch[CH_SLEEP], 0.0f, 1.0f);
  pat.ch[CH_EXCITE] = constrain(pat.ch[CH_EXCITE], 0.0f, 1.0f);
  pat.ch[CH_GAZEX] = constrain(pat.ch[CH_GAZEX], -1.0f, 1.0f);
  pat.ch[CH_GAZEY] = constrain(pat.ch[CH_GAZEY], -1.0f, 1.0f);
  pat.ch[CH_MOUTH] = constrain(pat.ch[CH_MOUTH] + talkMouth * 0.8f, 0.0f, 1.0f);

  // ---- goal ----
  float gx, gy, k;
  flowGoal(t, in, gx, gy, k);
  bool awakeEnough = state != ST_ASLEEP && state != ST_SLEEPY;
  pat.wantsFood = awakeEnough && satiety < 1 && in.foodVisible;
  bool chasingBall = in.ballOn && awakeEnough && (playLeft > 0 || in.grabbingBall);
  if (!(in.touching && !in.grabbingBall)) {
    if (pat.wantsFood) {                         // put the mouth (front of the body) on the flake
      float side = in.foodX >= in.bodyX ? 1 : -1;
      gx = in.foodX - side * 22; gy = in.foodY - 4; k = 2.6f;
    } else if (chasingBall && !in.grabbingBall) { gx = in.ballX; gy = in.ballY; k = 2.8f; }
  }
  gx += pat.ch[CH_OFFX];
  gy += pat.ch[CH_OFFY] + sinf(t * .9f) * 7 * pat.ch[CH_BOB];   // buoyant bob
  pat.goalX = constrain(gx, 30.0f, W - 30); pat.goalY = constrain(gy, 30.0f, H - 40);
  pat.goalK = k;

  // ---- look ----
  if (gazeLeft > 0) { gazeLeft -= dt; pat.lookActive = true; pat.lookX = in.bodyX + gazeDX * 140; pat.lookY = in.bodyY + gazeDY * 140; }
  else if (lookLeft > 0) { lookLeft -= dt; pat.lookActive = true; }
  else if (in.touching) { pat.lookActive = true; pat.lookX = in.tx; pat.lookY = in.ty; }
  else if (pat.wantsFood) { pat.lookActive = true; pat.lookX = in.foodX; pat.lookY = in.foodY; }
  else if (chasingBall) { pat.lookActive = true; pat.lookX = in.ballX; pat.lookY = in.ballY; }
  else pat.lookActive = false;

  pat.stateName = ST_NAMES[state];
}

// =====================================================================
// Command language
// =====================================================================
static const char* HELP =
  "pat commands (separate several with ';' or newlines):\n"
  "  status | list | help\n"
  "  state <idle|curious|playful|sleepy|asleep|startled>\n"
  "  auto <on|off>            autonomous state machine + idle emotes\n"
  "  emote <name> [loop]      | stop [name|all]\n"
  "  flow wander|follow|home|patrol [y]|orbit [r] [speed]|hold <x> <y>|path <x y>...\n"
  "  look <x> <y> [sec]       | look off\n"
  "  set <channel> <value> [sec]  | set <channel> off | set all off\n"
  "  presence here|ping|away\n"
  "  say <text>               typed out in gibber-speak\n"
  "  gaze <dx> <dy> [sec] | gaze off   look in a direction (-1..1)\n"
  "  night [auto|now|off] | night <start> <end>   quiet hours\n"
  "  boop | scream | screamchance <0-100>\n"
  "  food [n] [x]             drop flakes (or tap empty water)\n"
  "  ball on|off|kick\n"
  "  sound <name> | beep <hz> [ms] [vol0-1] | volume [0-100] | mute on|off | sound stop\n  audio (debug) | amp on|auto|off\n"
  "  seq [loop] <cmd; wait 1.5; cmd; ...>  | seq stop\n";

static std::vector<String> words(const String& s) {
  std::vector<String> w; int i = 0, n = s.length();
  while (i < n) {
    while (i < n && isspace((unsigned char)s[i])) i++;
    int j = i; while (j < n && !isspace((unsigned char)s[j])) j++;
    if (j > i) w.push_back(s.substring(i, j));
    i = j;
  }
  return w;
}
static int chIndex(const String& n) { for (int c = 0; c < CH_COUNT; c++) if (n == CH_NAMES[c]) return c; return -1; }

static String runOne(String line) {
  line.trim();
  if (line.isEmpty()) return "";
  auto w = words(line);
  String cmd = w[0]; cmd.toLowerCase();
  auto num = [&](size_t i, float d) { return i < w.size() ? w[i].toFloat() : d; };

  if (!inSeq && cmd != "status" && cmd != "list" && cmd != "help" && cmd != "audio") interacted();
  if (cmd == "help") return HELP;
  if (cmd == "gaze") {
    if (w.size() > 1 && w[1] == "off") { gazeLeft = 0; return "ok gaze off"; }
    if (w.size() < 3) return "err gaze <dx -1..1> <dy -1..1> [sec] | gaze off";
    gazeDX = constrain(num(1, 0), -1.0f, 1.0f); gazeDY = constrain(num(2, 0), -1.0f, 1.0f); gazeLeft = num(3, 3);
    lookLeft = 0;
    return "ok gaze";
  }
  if (cmd == "night") {
    if (w.size() == 2 && (w[1] == "auto" || w[1] == "on")) nightMode = NM_AUTO;
    else if (w.size() == 2 && w[1] == "off") nightMode = NM_DISABLED;
    else if (w.size() == 2 && (w[1] == "now" || w[1] == "force")) nightMode = NM_FORCE;
    else if (w.size() == 3) { nightStart = constrain(w[1].toInt(), 0, 23); nightEnd = constrain(w[2].toInt(), 0, 23); }
    else if (w.size() != 1) return "err night [auto|now|off] | night <startHour> <endHour>";
    char b[96];
    snprintf(b, sizeof(b), "night %s, %02d:00-%02d:00, clock %s, phase %s", NM_NAMES[nightMode], nightStart, nightEnd,
             curHour < 0 ? "not synced" : (String(curHour) + ":" + (curMin < 10 ? "0" : "") + String(curMin)).c_str(), NP_NAMES[nightPhase]);
    return b;
  }
  if (cmd == "status") return patStatusJson();
  if (cmd == "list") {
    String r = "states:"; for (auto n : ST_NAMES) r += String(" ") + n;
    r += "\nemotes:"; for (auto& a : ACTIONS) if (a.listed) r += String(" ") + a.name;
    r += "\nflows:"; for (auto n : FL_NAMES) r += String(" ") + n;
    r += "\nchannels:"; for (auto n : CH_NAMES) r += String(" ") + n;
    r += "\nsounds: " + soundList();
    return r;
  }
  if (cmd == "state" && w.size() > 1) {
    for (int s = 0; s < ST_COUNT; s++) if (w[1] == ST_NAMES[s]) { enterState((State)s); return String("ok state ") + ST_NAMES[s]; }
    return "err unknown state (try: list)";
  }
  if (cmd == "auto" && w.size() > 1) { autonomy = w[1] == "on"; return autonomy ? "ok auto on" : "ok auto off"; }
  if (cmd == "emote" && w.size() > 1) {
    const Action* a = findAction(w[1]);
    if (!a) return "err unknown emote (try: list)";
    play(a, w.size() > 2 && w[2] == "loop"); return "ok emote " + w[1];
  }
  if (cmd == "stop") {
    if (w.size() < 2 || w[1] == "all") { stopAction(nullptr); return "ok stop all"; }
    const Action* a = findAction(w[1]); if (!a) return "err unknown emote";
    stopAction(a); return "ok stop " + w[1];
  }
  if (cmd == "flow" && w.size() > 1) {
    String f = w[1];
    if (f == "hold") { if (w.size() < 4) return "err flow hold <x> <y>"; holdX = num(2, W / 2); holdY = num(3, H / 2); flow = FL_HOLD; }
    else if (f == "orbit") { orbR = num(2, 60); orbSp = num(3, .5f); flow = FL_ORBIT; }
    else if (f == "patrol") { patrolY = num(2, H / 2); flow = FL_PATROL; }
    else if (f == "path") {
      pathN = 0; pathI = 0;
      for (size_t i = 2; i + 1 < w.size() && pathN < 8; i += 2) { pathX[pathN] = w[i].toFloat(); pathY[pathN] = w[i + 1].toFloat(); pathN++; }
      if (pathN < 2) return "err flow path needs >= 2 points: x y x y ...";
      flow = FL_PATH;
    } else {
      int found = -1; for (int i = 0; i < FL_COUNT; i++) if (f == FL_NAMES[i]) found = i;
      if (found < 0) return "err unknown flow (try: list)";
      flow = (Flow)found;
    }
    return "ok flow " + f;
  }
  if (cmd == "look" && w.size() > 1) {
    if (w[1] == "off") { lookLeft = 0; return "ok look off"; }
    if (w.size() < 3) return "err look <x> <y> [sec]";
    pat.lookX = num(1, 0); pat.lookY = num(2, 0); lookLeft = num(3, 3); return "ok look";
  }
  if (cmd == "set" && w.size() > 2) {
    if (w[1] == "all" && w[2] == "off") { for (auto& o : ovLeft) o = -1; return "ok overrides cleared"; }
    int c = chIndex(w[1]); if (c < 0) return "err unknown channel (try: list)";
    if (w[2] == "off") { ovLeft[c] = -1; return "ok " + w[1] + " released"; }
    ovVal[c] = w[2].toFloat(); ovLeft[c] = w.size() > 3 ? w[3].toFloat() : 1e9f;
    return "ok set " + w[1];
  }
  if (cmd == "presence" && w.size() > 1) {
    if (w[1] == "here") { presence = max(presence, .8f); lastSeen = 0; }
    else if (w[1] == "ping") { presence = max(presence, .5f); lastSeen = 0; }
    else if (w[1] == "away") presence = 0;
    else return "err presence here|ping|away";
    return "ok presence " + String(presence, 2);
  }
  if (cmd == "say") {
    String text = line.substring(3); text.trim();
    sayText(text.c_str(), true);
    return "ok say";
  }
  if (cmd == "sound" && w.size() > 1) {
    if (w[1] == "stop") { soundStop(); return "ok sound stop"; }
    return soundPlay(w[1]) ? "ok sound " + w[1] : "err unknown sound. have: " + soundList();
  }
  if (cmd == "audio") return soundDebug();
  if (cmd == "amp" && w.size() > 1) return soundAmp(w[1]);
  if (cmd == "beep") { soundBeep(num(1, 440), (int)num(2, 200), num(3, 1)); return "ok beep"; }
  if (cmd == "volume") { if (w.size() > 1) soundVolume(w[1].toInt()); return "ok volume " + String(soundVolume()); }
  if (cmd == "mute" && w.size() > 1) { soundMute(w[1] == "on"); return soundMuted() ? "ok muted" : "ok unmuted"; }
  if (cmd == "scream") { play(findAction("scream")); sayText("AAAAAA!", false); return "ok AAAAAA"; }
  if (cmd == "screamchance") { if (w.size() > 1) screamChance = constrain(w[1].toFloat(), 0.0f, 100.0f) / 100; return "ok screamchance " + String((int)(screamChance * 100)); }
  if (cmd == "food") { worldFood(constrain((int)num(1, 3), 1, 12), num(2, frand(40, W - 40)), 24); return "ok food"; }
  if (cmd == "ball" && w.size() > 1) {
    if (w[1] == "on") worldBall(1); else if (w[1] == "off") worldBall(0); else if (w[1] == "kick") worldBall(2);
    else return "err ball on|off|kick";
    return "ok ball " + w[1];
  }
  if (cmd == "boop") { play(findAction("boop")); return "ok boop"; }
  if (cmd == "seq") {
    String body = line.substring(3); body.trim();
    if (body == "stop") { seq.running = false; return "ok seq stopped"; }
    seq.loop = body.startsWith("loop ");
    if (seq.loop) body = body.substring(5);
    seq.steps.clear();
    int from = 0;
    while (from <= (int)body.length()) {
      int semi = body.indexOf(';', from); if (semi < 0) semi = body.length();
      String s = body.substring(from, semi); s.trim();
      if (!s.isEmpty()) seq.steps.push_back(s);
      from = semi + 1;
    }
    if (seq.steps.empty()) return "err seq needs steps";
    seq.i = 0; seq.wait = 0; seq.running = true;
    return "ok seq " + String(seq.steps.size()) + " steps" + (seq.loop ? " (loop)" : "");
  }
  return "err unknown command '" + cmd + "' (try: help)";
}

String patCommand(const String& input) {
  String out;
  int from = 0, n = input.length();
  while (from <= n) {
    int nl = input.indexOf('\n', from); if (nl < 0) nl = n;
    String line = input.substring(from, nl); line.trim();
    from = nl + 1;
    if (line.isEmpty()) continue;
    if (line.startsWith("seq")) { out += runOne(line) + "\n"; continue; }   // seq owns its ';'
    int f2 = 0;
    while (f2 <= (int)line.length()) {
      int semi = line.indexOf(';', f2); if (semi < 0) semi = line.length();
      String part = line.substring(f2, semi);
      String r = runOne(part);
      if (!r.isEmpty()) out += r + "\n";
      f2 = semi + 1;
    }
  }
  return out;
}

String patStatusJson() {
  String j = "{\"name\":\"pat\",\"state\":\"";
  j += ST_NAMES[state]; j += "\",\"state_s\":"; j += String(stateT, 1);
  j += ",\"auto\":"; j += autonomy ? "true" : "false";
  j += ",\"presence\":"; j += String(presence, 2);
  j += ",\"last_seen_s\":"; j += String(lastSeen, 0);
  j += ",\"satiety\":"; j += String(satiety, 2);
  j += ",\"food\":"; j += worldFoodCount();
  j += ",\"scream_chance\":"; j += (int)(screamChance * 100);
  j += ",\"playing_ball\":"; j += playLeft > 0 ? "true" : "false";
  j += ",\"night\":{\"mode\":\""; j += NM_NAMES[nightMode]; j += "\",\"phase\":\""; j += NP_NAMES[nightPhase];
  j += "\",\"window\":\""; j += nightStart; j += "-"; j += nightEnd; j += "\",\"clock\":\"";
  if (curHour >= 0) { j += curHour; j += curMin < 10 ? ":0" : ":"; j += curMin; }
  j += "\"}";
  j += ",\"volume\":"; j += soundMuted() ? 0 : soundVolume();
  j += ",\"volume_set\":"; j += soundVolume();
  j += ",\"muted\":"; j += soundMuted() ? "true" : "false";
  j += ",\"flow\":\""; j += FL_NAMES[flow]; j += "\",\"emotes\":[";
  bool first = true;
  for (auto& p : playing) if (p.a && p.a->listed) { j += first ? "\"" : ",\""; j += p.a->name; j += p.loop ? ":loop\"" : "\""; first = false; }
  j += "],\"goal\":["; j += String(pat.goalX, 0); j += ","; j += String(pat.goalY, 0);
  j += "],\"seq\":{\"running\":"; j += seq.running ? "true" : "false";
  j += ",\"step\":"; j += seq.i; j += ",\"of\":"; j += (int)seq.steps.size(); j += "},\"ch\":{";
  for (int c = 0; c < CH_COUNT; c++) { if (c) j += ","; j += "\""; j += CH_NAMES[c]; j += "\":"; j += String(pat.ch[c], 2); }
  j += "}}";
  return j;
}

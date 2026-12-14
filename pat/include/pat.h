#pragma once
// Pat the Fish: the "brain" / rig layer.
//
//   channels  - animatable parameters the renderer reads every frame
//   states    - autonomous state machine; each state sets channel base values
//   actions   - keyframed emotes (one-shot or looped), layered additively on channels
//   flows     - where Pat swims (wander, follow, hold, orbit, patrol, path, home)
//   presence  - touch / API pings build presence, which decays; drives sleep & wake
//   commands  - one text language for telnet, HTTP and `seq` timelines (see `help`)
//
// The renderer (main.cpp) owns physics and drawing; it feeds touch + body position in
// and reads channels, goal, look target and one-shot events out.
#include <Arduino.h>

enum Ch : uint8_t {
  CH_EXCITE, CH_SLEEP, CH_EYE_OPEN, CH_EYE_SIZE, CH_SQUISH, CH_SIZE, CH_WAG, CH_FLAP,
  CH_GLOW, CH_SPIN, CH_BOB, CH_OFFX, CH_OFFY, CH_GAZEX, CH_GAZEY, CH_MOUTH, CH_ALARM, CH_COUNT
};

struct PatOut {
  float ch[CH_COUNT];
  float goalX, goalY, goalK;      // swim target + spring strength (low = floaty)
  bool  lookActive; float lookX, lookY;
  char  say[120]; float sayLeft;  // speech bubble (sayLeft: linger time once fully typed)
  uint32_t sayId; uint16_t sayShown, sayLen;   // typewriter: chars revealed so far
  float brightness; bool screenOff, night;     // night mode
  // one-shot events, consumed (zeroed) by the renderer
  int   bubbles; float impulse; int zeds;
  const char* stateName;
  bool  wantsFood;                // renderer only lets Pat eat when this is set
};
extern PatOut pat;

struct PatInput {
  bool touching, touchDown;       // touchDown = first frame of a touch
  float tx, ty;                   // touch position (valid while touching)
  bool boopedBody;                // touchDown landed on Pat
  float bodyX, bodyY;             // Pat's current position (feedback)
  // world (toys + food), owned by main.cpp
  bool grabbingBall;              // the finger is holding the ball, not touching Pat
  bool ballOn; float ballX, ballY;
  bool ballHit, ballThrown;       // Pat bonked the ball / the user flung it (this frame)
  bool foodVisible; float foodX, foodY;   // nearest food flake
  bool ate;                       // Pat ate a flake (this frame)
};

// world hooks implemented by main.cpp, used by commands
void worldFood(int n, float x, float y);
void worldBall(int mode);         // 0 off, 1 on, 2 kick
int  worldFoodCount();

void patBegin();
void patUpdate(float t, float dt, const PatInput& in);
String patCommand(const String& line);   // multi-command input ok (newline or ';' separated)
String patStatusJson();

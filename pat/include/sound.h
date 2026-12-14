#pragma once
// Pat's voice: a tiny synth on the ESP32's DAC2 (GPIO26) -> onboard 8002-class amp -> SPEAK.
// Amp enable is GPIO4 (active low), switched automatically around sounds.
// A core-0 task renders notes into a ring buffer; a 16 kHz timer ISR writes it to the DAC.
// Volume is hard-capped to protect the amp and the 4 ohm speaker.
#include <Arduino.h>

void soundBegin();
bool soundPlay(const String& name);                  // named sound; false if unknown
void soundBeep(float hz, int ms, float vol = 1.0f);  // vol is relative to master volume
void soundStop();
void soundVolume(int pct);  int soundVolume();       // 0..100 (100 = hard cap)
void soundMute(bool m);     bool soundMuted();
String soundList();
void soundSyllable(char c, float pitchMul, float vol);   // one gibber-speak blip
void soundNightMute(bool m);                             // separate from the user mute
String soundDebug();
String soundAmp(const String& mode);   // amp on|auto|off (GPIO4, active low)

#pragma once
// WiFi, over-the-air updates, and Pat's control surfaces:
//   http://pat.local/         phone-friendly control page
//   GET  /status              JSON state
//   GET  /cmd?c=<commands>    run commands (same language as telnet), plain-text reply
//   POST /cmd  (body = commands, one per line or ';' separated)
//   telnet/nc pat.local 23    live log + command REPL
// If API_TOKEN is defined in secrets.h, HTTP needs ?token= or an X-Token header,
// and telnet needs `auth <token>` before commands. (Do this before exposing Pat via a tunnel.)
// Never blocks: Pat keeps swimming if WiFi is down.
#include <TFT_eSPI.h>

void netBegin(TFT_eSPI* tft);
void netLoop();
void netlog(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

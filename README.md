# Pat the Fish

A gooey little fish that lives on a 2.8" ESP32 touch display. It swims, blinks, follows your finger, eats flakes, plays with a beach ball, talks in gibber-speak, sleeps at night, and sometimes SCREAMS when you poke it. You can drive it like a VTuber rig over WiFi.

## Hardware

Inland / LCDWiki **2.8" ESP32-32E** (E32R28T family): ESP32-D0WD-V3, 4 MB flash, no PSRAM, CH340 USB-serial.

| Part | Pins |
|---|---|
| LCD ILI9341, 240x320 (HSPI) | SCLK 14, MOSI 13, MISO 12, CS 15, DC 2, backlight 21 |
| Touch XPT2046 (own bus, bit-banged) | CLK 25, MOSI 32, MISO 39, CS 33, IRQ 36 |
| microSD (VSPI) | SCK 18, MISO 19, MOSI 23, CS 5 |
| Speaker: DAC into the 8002 amp, SPEAK pads | audio 26, amp enable 4 (active **low**) |
| RGB LED (active low) | R 22, G 16, B 17 |

Pins are from LCDWiki's E32R28T docs and were checked on the board. A 4Ω 2W laptop speaker is soldered to the SPEAK pads.

> **Power:** some laptop USB ports can't power this board reliably. It works fine on a phone charger, which is why updates go over WiFi.

## Layout

```
pat/          the firmware (PlatformIO, Arduino-ESP32 2.0.17 + TFT_eSPI)
  src/main.cpp    body: touch, physics, metaball renderer (DMA ping-pong strips), food, ball
  src/rig.cpp     brain: channels, emotes, state machine, presence, flows, commands, night mode
  src/sound.cpp   voice: DAC synth, named sounds, gibber-speak
  src/net.cpp     WiFi, OTA, HTTP API + phone control page, telnet REPL
touchdiag/    diagnostic that found the touch bus
probe/        first panel/touch probe (has the wrong touch-bus guess; kept for history)
```

## Setup

```sh
python3 -m venv .venv && .venv/bin/pip install platformio
cp pat/include/secrets.h.example pat/include/secrets.h   # fill in WiFi + OTA password
cd pat
../.venv/bin/pio run -e blob -t upload      # first flash over USB
../.venv/bin/pio run -e ota -t upload       # after that, over WiFi (pat.local)
```

If `pat.local` doesn't resolve, run `PAT_IP=192.168.x.y ../.venv/bin/pio run -e ota -t upload`. A WiFi upload sometimes times out; running it again usually works.

On first boot Pat asks for 3 calibration taps. Hold a finger still for 6 s at any time to recalibrate.

## Talking to Pat

- **Phone page:** `http://pat.local/` has say (gibber-speak), volume, a look pad, toys, emotes, states, flows, night mode and live status
- **HTTP:** `curl --get --data-urlencode "c=emote dance loop" http://pat.local/cmd`, plus `GET /status` (JSON)
- **Telnet:** `nc pat.local 23` gives a live log and a `pat>` prompt

Send `help` for the full command list. Highlights:

```
say <text>                    typed out in gibber-speak
emote <name> [loop]           boop wiggle happy bubbles nod spin peek yawn huff startle dance scream ...
state <name> | auto on|off    idle curious playful sleepy asleep startled
flow wander|follow|home|patrol|orbit|hold x y|path x y ...
gaze <dx> <dy> [sec]          look in a direction
set <channel> <value> [sec]   override any rig channel (see `list`)
food [n] | ball on|off|kick   feed Pat, play ball
seq [loop] emote happy; wait 2; say hi; ...
volume 0-100 | mute on|off | sound <name>
night [auto|now|off] | night <start> <end>   quiet hours (default 23-7 America/New_York)
screamchance <0-100>
```

**Security:** the API has no auth by default, so anyone on your LAN can control Pat. Before you expose it through a tunnel, add `#define API_TOKEN "..."` to `secrets.h`. HTTP then needs `?token=` or an `X-Token` header, and telnet needs `auth <token>` first.

## Recovery

If a USB flash leaves the board dropping off USB every few seconds, restore the factory image that was backed up locally (`backup/`, not committed):

```sh
.venv/bin/esptool --port /dev/ttyUSB0 -b 921600 write-flash 0 backup/factory_4MB.bin
```

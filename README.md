# Pat the Fish 🐟

A gooey little blob friend for your desk.

Flash this firmware onto a cheap 2.8″ ESP32 touchscreen and Pat moves in. It swims around, blinks, follows your finger, eats the flakes you tap into the water, plays with a beach ball, babbles in gibber-speak, and sleeps at night. Poke it too much and it might scream.

![Pat saying hi, full after a meal, screaming, and asleep](docs/moods.png)

**▶ [Meet Pat in your browser first](https://ijustdothings.com/projects/pat_the_fish.html)**, a faithful port of this firmware that runs on any phone or laptop.

> 📷 A photo of the real board is coming soon. Mine cracked its screen; these panels are fragile, so handle yours gently.

## What you need

- An **Inland / LCDWiki 2.8″ ESP32-32E** board (E32R28T family)
- A USB cable and a phone charger (some laptop USB ports can't power the board)
- Optional: a small speaker soldered to the `SPEAK` pads, so Pat can talk

## Flash it

```sh
python3 -m venv .venv && .venv/bin/pip install platformio
cp pat/include/secrets.h.example pat/include/secrets.h   # add your WiFi
cd pat && ../.venv/bin/pio run -e blob -t upload
```

Tap the three crosses to calibrate the touchscreen, then say hi.

## Play

- **Tap the water** to drop food.
- **Tap Pat** to boop it. Not too many times in a row.
- **Drag the beach ball** and let go to throw it.
- **Open `http://pat.local/`** on the same WiFi for a remote control: make Pat talk, dance, look around, or run little shows.

Pins, the full command list, WiFi updates and recovery are in **[docs/DETAILS.md](docs/DETAILS.md)**.

[![The browser edition: Pat in its tank next to the remote control](docs/browser-edition.png)](https://ijustdothings.com/projects/pat_the_fish.html)

Made by [Nathaniel Evry](https://ijustdothings.com).

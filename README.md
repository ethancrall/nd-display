# NCAA Football Display

A small desk/shelf display that shows live **college football** information for **any FBS team you pick** on an ESP32-S3 touchscreen board, with a strip of "stadium lights" in your team's colors and a speaker that plays a clip (your fight song, say) when your team scores. It ships set to **Notre Dame**; see "Making it your team's display" to change that.

It runs on its own: it joins your Wi-Fi, pulls data from ESPN's public scoreboard feeds, and shows whatever is most relevant right now: a live game, a final score, the next game, the Top 12 rankings, or a countdown to next season. Everything is configured from a web page on the display itself. There is no app and no cloud account.

- Board: **Hosyond ES3C35P** (ESP32-S3 N16R8, 3.5" 320x480 ST77922 panel on a QSPI bus, built-in speaker amp)
- Firmware: Arduino framework under PlatformIO (pioarduino platform), C++
- Optional hardware: a WS2812B LED strip on **IO45** (33 LEDs by default, up to 300), plus a speaker that ships with the board

---

## What it shows

The display decides what to show from the ESPN data. The pictures below are **design mockups** rendered by `mockup/render.py`, not photos of the real screen. They show the layout and the information on each screen.

### Live game
Polled every 15 seconds while a game is in progress. Shows both teams with logos, the score, the quarter and game clock, the down and distance, where the ball is, which team has possession, and a RED ZONE badge when a team is inside the 20.

![Live game mockup](mockup/mockup_live.png)

**Broadcast delay.** TV and streaming broadcasts run several seconds behind ESPN's data, so the lights and fight song could fire before the touchdown is on your TV. Live updates (score, lights, sound) are therefore held back by the "Broadcast delay" setting, 10 seconds by default (0 to 60). The display checks ESPN every 15 seconds, so how closely it lines up varies by a few seconds; adjust the delay until it matches your broadcast.

### Final score
After a game ends, the final score stays up until the later of the end of that day and three hours after the game finished, then the display moves on.

![Final score mockup](mockup/mockup_final.png)

### Next game
During the season, the next game is shown with the two teams, the date and the kickoff time in your time zone. It alternates with the rankings (see below). The timing of the rotation is configurable.

![Upcoming game mockup](mockup/mockup_upcoming.png)

### Top 12 rankings
The College Football Playoff top 12 when ESPN has published it for the season, otherwise the AP poll. It reloads every six hours **in the background**, so the current list stays on screen while the new one downloads.

![Rankings mockup](mockup/mockup_top10.png)

### Team news
Headlines from ESPN's news feed for your team, each with how long ago it was posted (2h, 4d, ...), and no pictures. It rotates with the next-game and rankings screens during the season (with just the rankings when no game is scheduled), and in the offseason it follows the countdown and comes before the photo slideshow. How long it stays up is set on the settings page (default 15 s).

The news is downloaded at boot and then every 45 minutes (retried after 5 minutes if a download fails), never during a live game and never while an offseason photo is showing; the loading slideshow is paused during the download. If ESPN has no recent story for your team, the screen is skipped.

**Which stories are shown?** Only stories ESPN tagged with your team, and never one that also carries another sport's tag (a baseball feature that mentions your team is not team news). ESPN marks real news items (injuries, transfers, arrests, announcements) as `HeadlineNews`; those come first, newest first. Next come features and analysis (`Story`) that name your team in the headline, or in the summary when tagged with 12 teams or fewer. Other stories only fill empty slots and are dropped after 7 days; the rest are kept for 45 days.

![News mockup](mockup/mockup_news.png)

### Offseason countdown
When the season is over, the display counts down the days to the selected team's first game of the next season. It alternates between the countdown screen and a slideshow of photos.

![Countdown mockup](mockup/mockup_countdown.png)

### All screens together
![All mockups on one sheet](mockup/mockup_sheet.png)

### How the screen is chosen
| Situation | What you see | How often it checks |
|---|---|---|
| A game is in progress | Live game | every 15 s |
| A game just ended | Final score (for a few hours) | on demand |
| Season on, next game known | Next game, alternating with Top 12 | every 10 min |
| Season on, no game scheduled | Top 12 only | every 10 min |
| Season over | Countdown plus photo slideshow | every 10 min |
| A request fails | Keeps the current screen and retries after 30 s | 30 s |

Slow requests only matter at boot (see "Loading slideshow"). After that, polls update the screen quietly without ever replacing it with a loading screen.

---

## Features

### Loading slideshow
While the board connects to Wi-Fi, sets its clock and downloads the first data, it shows a rotating slideshow of your own team photos (a new shuffled order on every boot, 5 seconds each) with a small status line at the bottom. If something fails for good (for example, no internet so the clock cannot be set), the photos go away and a clear message appears in the middle of the screen.

### Sound when your team scores
The board plays a clip from its speaker (your team's fight song, for example), once, whenever your team's score goes up during a game. The clip, the volume and a Play/Stop button are in the settings page. Without a generated clip it plays a short built-in test tune; see "Optional: audio and photos" to use your own.

### Stadium lights
A WS2812B strip on IO45 shows a two-color pattern: a block of LEDs in the **primary** color, then a block in the **secondary**, repeating (3 LEDs per block by default; set "LEDs per color block" to 1 for every-other-LED, 2, and so on). The defaults are Notre Dame navy (`#0C2340`) and gold (`#C99700`); pick your own team's colors on the web page. Both colors, brightness, on/off and the number of LEDs are set from the web page and apply live while you drag the controls.

**Score effect:** when your team scores, the whole strip flashes the primary color, then the secondary, switching every second for 10 seconds (five turns each), then returns to the pattern. A "Test score effect" button on the settings page plays it without waiting for a game. If the strip is switched off in the settings, it stays dark.

### Web settings page
Open `http://nd-display.local` (or the IP address shown on the display) from any phone or laptop on the same network. Log in as `admin` with the admin password (the default is `notredame`; change it).

- **Status**: what is showing, the current game, last update, network and signal strength, uptime, free memory, firmware version and update status
- **Display**: screen brightness
- **Sound**: volume, Play/Stop sound
- **Stadium lights**: on/off, brightness, color, number of LEDs
- **Firmware updates**: automatic updates on/off and a "Check for updates now" button
- **Team and rotation**: pick any FBS team by name (Notre Dame is the default; Tennessee, Wake Forest, Georgia, ...), time zone, how long the next-game, ranking, and news screens stay up
- **Wi-Fi and password**: network name and password, scan for networks, admin password
- **Tools**: upload a firmware `.bin` from the browser (with a progress bar), download the running firmware, restart, factory reset, and a log page at `/log` for troubleshooting

Brightness and volume sliders apply immediately. Other changes apply when you press Save. Changing the Wi-Fi restarts the board.

### Setup mode
If the board has no Wi-Fi saved, or cannot join the saved network, it starts its own network called **ND-Display-Setup**. Join it from a phone and the setup page opens, where you pick a network and enter the password.

### Automatic updates, alerts and recovery
- **Self-update from GitHub Releases.** About 1 minute after boot and then every hour, the board checks the latest release of your repo. If its version is higher, it downloads `firmware.bin`, verifies the SHA-256 checksum **before** activating it, and restarts. It never starts an automatic update during a live game or while the sound is playing.
- **Rollback.** A newly installed version has to stay running for 3 minutes. If it restarts 5 times before that, the board boots the previous firmware again and skips that version from then on.
- **Phone alerts (optional).** If you set an ntfy topic, the board sends a short message through [ntfy.sh](https://ntfy.sh) on every boot (with the reset reason: power on, crash, watchdog, brownout), after an update and after a rollback.
- **Self-heal.** If no ESPN data has loaded for 6 hours, the board restarts itself.

---

## Hardware

| Part | Notes |
|---|---|
| Hosyond ES3C35P | ESP32-S3 N16R8 (16 MB flash, 8 MB PSRAM), 3.5" 320x480 panel, speaker amp (ES8311 codec) |
| WS2812B LED strip (optional) | Data wire to **IO45**; 5 V and ground to a 5 V supply that shares ground with the board |
| Speaker (optional) | Plugs into the board's speaker connector |
| 5 V power supply | **3 A or more** is recommended if you run the LED strip, screen and speaker together |

### Parts list (the exact build this project was made on)

Amazon links for the major components are provided for convenience. Prices and listings change, so check the specs before ordering.

| Part | What to buy | Link |
|---|---|---|
| Board & screen | **Hosyond ESP32-S3 3.5" touch display (ES3C35P)**, 320x480, ESP32-S3 N16R8, speaker connector | [Amazon](https://www.amazon.com/dp/B0H28X8SQ4) |
| Speaker | 8 ohm, 1 W or less, with a **1.25 mm pitch 2-pin plug** (MX1.25 / Molex PicoBlade size). Not JST-PH 2.0 mm, XH 2.54 mm or JST-SH 1.0 mm: they look alike and will not fit. Polarity does not matter. | [Amazon](https://www.amazon.com/dp/B0HGV141C4?ref=ppx_yo2ov_dt_b_fed_asin_title&th=1) |
| LED strip | WS2812B, 5 V, 30 or 60 LEDs per meter | [Amazon](https://www.amazon.com/dp/B01CDTED80?ref=ppx_yo2ov_dt_b_fed_asin_title&th=1) |
| 5 V power supply | 5 V, 3 A or more, with a connector that suits your wiring | [Amazon](https://www.amazon.com/dp/B089GWVT61?ref=ppx_yo2ov_dt_b_fed_asin_title&th=1) |

Wiring tips for the LED strip:
- Share ground between the strip and the board.
- A 330 to 470 ohm resistor in series with the data wire, close to the board, protects the first LED.
- A 470 to 1000 microfarad capacitor across the strip's 5 V and ground, where power enters, absorbs the turn-on surge.
- Keep the LED brightness modest. A full-white strip is the biggest power draw.

---

## Setting up this repo

### 1. Prerequisites
- [PlatformIO](https://platformio.org) (the VS Code extension or the `pio` command-line tool)
- A USB-C cable (data capable) and the board
- For releases: the [GitHub CLI](https://cli.github.com) (`gh`), logged in with `gh auth login`
- For the optional audio and photo tools: Python 3, `ffmpeg` and `pip install pillow`

### 2. Clone and create your private settings
```
git clone https://github.com/ethancrall/nd-display.git
cd nd-display
cp src/secrets.example.h src/secrets.h
cp platformio_local.example.ini platformio_local.ini
```

Edit `src/secrets.h`:
```c
#define WIFI_SSID  "your-wifi"
#define WIFI_PASS  "your-password"
#define TEAM_ID    "87"                         // 87 = Notre Dame (any ESPN team id; the web page lets you pick by name)
#define TZ_POSIX   "EST5EDT,M3.2.0,M11.1.0"     // US Eastern
#define ADMIN_PASS "choose-a-password"          // web page and wireless-update password (8+ characters)
#define UPDATE_REPO "ethancrall/nd-display"     // GitHub repo that publishes releases ("" turns self-update off)
#define NTFY_TOPIC  "a-long-random-name"        // phone alerts ("" turns them off)
```

Edit `platformio_local.ini` and put the same admin password after `--auth=`:
```
[env:ota]
upload_flags = --auth=choose-a-password
```

Both `src/secrets.h` and `platformio_local.ini` are git-ignored. Never commit them.

### 3. Generated media files (not in the repo)
Two source files hold media and are generated on your machine. They are git-ignored on purpose:
- `src/splash_images.h`: the slideshow photos
- `src/audio_clip.h`: the sound clip

A fresh clone does not have them, so the build will fail until they exist. For a first build, copy the placeholders:
```
cp tools/placeholders/audio_clip.h tools/placeholders/splash_images.h src/
```
With the placeholders the slideshow shows a plain gold title with the selected team's name (Notre Dame by default), and a score plays a short built-in test tune instead of your clip. See "Optional: audio and photos" to generate the real files.

### 4. Flash over USB (first time)
Unplug the 5 V supply, connect USB, then:
```
pio run -e es3c35p -t upload
pio device monitor
```
The serial monitor shows what the board is doing, including `[wifi]`, `[refresh]` and `[score]` lines.

### 5. Later flashes
Over USB again, or wirelessly once the board is on your network:
```
pio run -e ota -t upload
```
If `nd-display.local` does not resolve, add the board's IP address: `pio run -e ota -t upload --upload-port <IP>`. The wireless password is the admin password, so it must match `platformio_local.ini`.

You can also upload a `.bin` from the settings page (Upload firmware).

---

## Making it your team's display

Everything team-specific is a setting or a media file, not code:

1. **Team**: on the settings page, type your team's name under *Team and rotation* and pick it from the list (all FBS teams are listed). A team that is not in the list can be entered as its ESPN team id. Logos, schedule, rankings and the score trigger all follow that choice. To start a freshly flashed board on your team, set `TEAM_ID` in `src/secrets.h`.
2. **Colors**: set the primary and secondary stadium-light colors on the settings page.
3. **Sound**: generate a clip for your team with `tools/make_audio.py` (see "Optional: audio and photos").
4. **Photos**: put pictures of your team in `splash/` and run `tools/make_splash.py`.

The defaults (Notre Dame, navy and gold) only apply until you change them.

A few names are left over from the first, Notre Dame only version and are deliberately unchanged, so boards and notes that already exist keep working: the address `nd-display.local`, the setup network `ND-Display-Setup`, the GitHub repository name, and the internal settings namespace. They do not affect which team is shown.

---

## How settings work

- `src/secrets.h` provides the starting values. The board applies them on a fresh board and **whenever you change them and flash again**. This covers Wi-Fi, team, time zone, admin password, update repo and alert topic.
- Anything you change in the web page is saved on the board (flash memory) and kept across restarts and updates.
- Release builds (below) contain **no secrets**, so installing an update never overwrites a board's saved settings.
- The other options (brightness, volume, LEDs, timing) are only ever saved on the board. Their built-in defaults live in `src/config.h`.

Because saved settings win after the first apply, changing a default in `config.h` does not change a board that has already saved a value. Use the settings page or factory reset for that.

---

## Releasing a new version

The version number lives in `src/version.h` as `FW_VERSION "X.Y.Z"`. The board only installs a release whose version is higher than its own.

1. Make your change and test it.
2. Bump `FW_VERSION` in `src/version.h` (for example `"1.0.1"`).
3. Run `tools/release.sh`. It builds the `release` environment (no secrets compiled in), computes the SHA-256, and publishes a GitHub Release `vX.Y.Z` with `firmware.bin` and `version.txt`. It refuses to publish if the tag already exists or if your Wi-Fi password turns up inside the binary.
4. Boards pick it up within about an hour, or immediately with "Check for updates now" on the settings page.

Notes:
- The release is built on your machine, not in CI, because the build needs the generated media files that are not in the repo.
- A release's `firmware.bin` contains the audio and the photos, so it is publicly downloadable if the repo is public.
- Boards that were flashed before the update feature existed need one more USB or wireless flash with a build that includes it.

---

## Optional: audio and photos

### Sound clip
```
python tools/make_audio.py path/to/clip.mp3 --start 0 --seconds 12
```
Converts the clip to 16 kHz mono and writes `src/audio_clip.h`. It needs `ffmpeg`. Each second of audio uses about 32 KB of flash (12 seconds is about 375 KB, a full minute is about 1.9 MB). The maximum is 90 seconds. The firmware runs the speaker codec at +3 dB, and the script leaves room for it. It also removes bass below 300 Hz (`--hp 0` keeps it): a small speaker cannot play it, and it only wastes volume headroom. For quiet or spiky material (speech, a solo instrument) `--drive 1.5` raises the average level further by soft-clipping the peaks; do not use it on dense music such as a marching band, it sounds crunchy. A small 1 W speaker is still quiet; point it at an opening in the case rather than at a closed wall. Use audio you have the right to use.

### Slideshow photos
Put `.jpg`, `.png` or `.webp` pictures of your team in the `splash/` folder, then:
```
pip install pillow
python tools/make_splash.py
```
Each picture is cropped to the 480x320 screen shape and compressed to about 60 KB (up to 16 pictures). The bottom 24 pixels are covered by the loading message, so keep the subject away from the bottom edge. Use pictures you have the right to use.

Both generated files and the `splash/` folder are git-ignored on purpose.

---

## Project layout

```
src/
  main.cpp          main loop: modes, polling, rotation, score trigger, boot sequence
  espn.h            ESPN JSON -> game state (schedule and scoreboard feeds)
  espn_core.h       ESPN "core" per-game feeds: live clock, down and distance, score
  espn_extra.h      rankings (CFP / AP), team-news picking and extra parsing
  ui.h, logos.h     drawing the screens; team logo download and cache
  display.h         the only hardware-specific display file (ST77922 QSPI, orientation)
  splash.h          loading slideshow and status line
  audio.cpp/.h      speaker playback (ES8311 codec), volume, play/stop
  webui.h           settings page, upload page, setup mode, OTA, log page
  config.h          saved settings (flash), secrets.h defaults
  updater.h         GitHub self-update, rollback, ntfy alerts
  netfix.h          DNS workarounds (some routers fail the first lookup)
  logbuf.h          in-memory log shown on /log
  teams.h           team names <-> ESPN ids
  version.h         FW_VERSION
  secrets.example.h template for your private settings
mockup/             PNG design mockups and the script that draws them
test/               host-side tests for the ESPN parsing (run on a normal computer)
tools/              make_audio.py, make_splash.py, release.sh, placeholders/ (empty media headers for a fresh clone)
platformio.ini      build environments: es3c35p (USB), ota (wireless), release (for GitHub)
```

### Running the host tests
The parsing code is tested on a normal computer, with ArduinoJson available on the include path:
```
cd test
g++ -std=c++17 -I<path-to-ArduinoJson>/src -I../src test_espn.cpp -o t && ./t
g++ -std=c++17 -I<path-to-ArduinoJson>/src -I../src test_extra.cpp -o t2 && ./t2
```
They use sample ESPN JSON. The live-game fields were additionally checked against a real live game.

---

## Troubleshooting

| Symptom | What to check |
|---|---|
| Stuck on "Setting the clock..." | The board cannot reach a time server. Open `nd-display.local/log`. Some home routers fail the first DNS lookup; the firmware works around this, but a router restart can help. |
| Wireless upload says "Authentication Failed" | The `--auth=` password in `platformio_local.ini` must equal the board's admin password. |
| `secrets.h` change has no effect | The board applies `secrets.h` only when its values change. Edit a value, then flash again. |
| Settings page not reachable at `nd-display.local` | Use the IP address shown on the display or in the serial monitor. |
| Screen goes solid color or shows stripes | Usually power: try a good 3 A supply and a short, thick cable, and unplug the LED strip to test. |
| Whine or hiss from the board | Try a different screen-brightness value, or check the supply. |
| The rankings are blank | The rankings feed may not be published yet this season; the board falls back to the AP poll. |

The log page (`/log`) and the serial monitor (`pio device monitor`) are the best places to start.

---

## Data sources and credits

- Game and ranking data comes from ESPN's public site APIs. These are unofficial and can change without notice.
- Display driver: [JasonBolbach/ES3C35P](https://github.com/JasonBolbach/ES3C35P) (LovyanGFX configuration for the panel)
- Libraries: LovyanGFX, ArduinoJson, PNGdec, FastLED
- Team names, logos and marks belong to their owners. This is a personal, non-commercial hobby project and is not affiliated with or endorsed by any university, ESPN or the NCAA.

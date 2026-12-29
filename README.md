<p align="center">
  <img src="screenshots/logo.jpg" width="560" alt="LilyStrike logo">
</p>

# LilyStrike Plus

**Advanced pentest, BadUSB, BLE, IR remote & smart-dongle toolkit for the LILYGO T-Dongle-S3 Plus**

Fork of [SaturnsVoid/LilyStrike](https://github.com/SaturnsVoid/LilyStrike) extensively expanded for the **LILYGO T-Dongle-S3 Plus** (**v2.1.1**) with a multi-page physical UI, on-demand BLE companion/HID/scanner stack, Flipper Zero `.ir` parser & IR macro scheduler, TOTP hardware token, Serial-to-WebSocket bridge, PNG/JPG/GIF display, notification sync overlay, unified theming, and automated Cloud OTA via GitHub Actions.

> ⚠️ **AUTHORIZED USE ONLY.** LilyStrike is a penetration-testing tool. Using it against computers, networks, or WiFi systems you do not own or have *written* permission to test is illegal in most jurisdictions. The firmware displays an End-User License Agreement on first use and logs every action to an encrypted log on the card. You are responsible for how you use it.

---

![LilyGo T-Dongle-S3 running LilyStrike](screenshots/t-dongle.png)

## Hardware

| Component | Detail |
|---|---|
| Board | LILYGO T-Dongle-S3 Plus (ESP32-S3, 16 MB QIO flash, 8 MB OPI PSRAM with automatic heap overflow) — standard T-Dongle-S3 also supported via `-e t-dongle-s3` |
| Display | ST7735 160×80 color LCD (SPI), 4-way rotatable (0° / 90° / 180° / 270°) + 180° flip, UTF-8 / Hungarian & emoji font support |
| IR Emitter | Infrared LED on GPIO7 (`PIN_IR_SEND`) for TV remote emulation, Flipper `.ir` playback & TV-B-Gone |
| LED | APA102-2020 addressable RGB (boot status, WiFi/AP connect, BLE pairing/connect, notification & timer alerts) |
| Storage | microSD card (FAT32, USB MSC capable, NVS config backup/restore) + LittleFS web UI |
| Button | BOOT (GPIO0) — multi-page Physical UI navigation (short/double/long press), configurable script trigger, notification dismiss, safe-mode reset |
| USB | TinyUSB: HID keyboard (Hungarian layout default) + mouse + gamepad + mass storage |

## Feature overview

### Core & Physical UI
- **7-Page Physical UI (BOOT button)** — event-driven on-screen interface with zero polling flicker:
  1. **Status** — WiFi/LAN IP, hotspot toggle (double-press BOOT), uptime, memory
  2. **Clock** — NTP-synced time with CET/CEST (`Europe/Budapest`) timezone
  3. **BLE** — on-demand BLE Pairing Mode toggle (BLE sleeps at boot to save RAM/power until activated)
  4. **TOTP** — live 6-digit RFC 6238 authenticator codes with countdown bar
  5. **Timer / Stopwatch** — desk stopwatch & countdown timer with APA102 LED alarm
  6. **Quick Actions** — launch configured payloads / actions directly from the dongle
  7. **Cloud OTA** — check GitHub for updates and flash directly from the device screen with no external device
- **Notification Sync API Overlay** — external apps or scripts push notifications via `POST /api/notify`; themed popups overlay any active screen for **3–10 seconds** (auto-scaled to text length), optionally blink the LED, can be dismissed via BOOT press or API, and cleanly restore the previous screen
- **Unified Theme System & Custom Theme Builder** — Gruvbox Dark default plus multiple built-in presets and a full custom color palette builder that syncs across both the Web UI and the 160×80 ST7735 screen
- **PNG, JPG & Animated GIF Display** — upload and display pictures and animated GIFs with automatic aspect-ratio scaling, PSRAM buffering, and 4-way screen rotation
- **SD Config Persistence** — settings, WiFi credentials, and themes mirror to SD so configuration survives reflashes

### Bluetooth (NimBLE)
- **BLE HID Dongle Passthrough** — connect Bluetooth keyboards, mice, and gamepads to the dongle and forward them straight to the host PC over USB HID
- **BLE HID Remote** — act as a Bluetooth media/presentation/keyboard remote for phones, tablets, or laptops
- **BLE Scanner & Proximity Logger** — scan nearby BLE devices with RSSI tracking and proximity logging
- **BLE Companion GATT Server** — full RPC bridge exposing every Web UI API over BLE for native phone/watch companion apps, kept asleep until Pairing Mode is explicitly enabled (Web UI or Physical UI Page 3)

### Infrared
- **IR TV Remote Emulator & TV-B-Gone** — 10 major TV brands (Samsung, LG, Sony, Panasonic, Philips, TCL/Roku, Hisense, Toshiba, Vizio, Sharp), custom protocol/hex or raw µs codes, and 24-code TV-B-Gone sweep
- **Flipper Zero `.ir` File Parser** — upload standard Flipper Zero `.ir` files (both `parsed` and `raw` signals) and trigger buttons from the Web UI, API, or DuckyScript
- **IR Macro Scheduler** — chain timed IR sequences and run them on demand or on a schedule

### Security, BadUSB, WiFi & Dev Tools
- **DuckyScript Interpreter** — Hungarian keyboard layout by default, quote-aware string arguments (`"..."` and `'...'`), variables, `IF_OS` / `IF_SSID` / `IF_WIFI`, host-OS fingerprinting, IR/BLE/display commands (`IR_TV`, `IR_SEND`, `IR_RAW`, `IR_TVBGONE`, `SCREEN_IMG`, `SCREEN_ROTATE`, `BLE_*`), and 55+ commands (see [`docs/DUCKYSCRIPT.md`](docs/DUCKYSCRIPT.md))
- **Live Control** — remote keyboard/mouse injection with physical PC keyboard passthrough when opened from a computer
- **TOTP Hardware Token** — RFC 6238 TOTP generator supporting Base32 secrets, on-screen display, and USB HID auto-type
- **Serial-to-WebSocket Bridge** — stream UART/serial traffic live to the browser over WebSockets
- **Smart WiFi + Hotspot Fallback Watchdog** — auto-joins your saved LAN WiFi and disables the SoftAP hotspot on connect; if LAN drops for 30 seconds (or on BOOT double-press on Page 1), the hotspot re-enables automatically so you are never locked out
- **WiFi Pentest Suite** — channel-hopping 802.11 packet analyzer + `.pcap` capture, targeted deauth (5 methods), EvilAP + Karma captive portals, host ARP/TCP recon, and MAC spoofing
- **Cloud OTA + Automated CI** — check & install firmware + LittleFS Web UI updates straight from GitHub Releases/Pages with on-screen progress bar and PSRAM staging; every push to `main` automatically builds and publishes updated binaries via `.github/workflows/build-ota.yml`
- **MCP Server** — 12 tools so AI assistants can enumerate scripts, run payloads, and read device state (see [`docs/MCP.md`](docs/MCP.md))
- **Encrypted Everything** — AES-256-GCM encryption at rest for scripts, logs, settings, and captures

## Notification Sync API

External companion apps, scripts, or webhooks can push popups to the dongle's screen (over HTTP LAN/AP or BLE Companion RPC):

```bash
# Push a notification (durationMs optional; auto-scaled 3000–10000 ms from text length)
curl -X POST http://<device-ip>/api/notify \
  -H "Content-Type: application/json" \
  -H "Cookie: <session>" \
  -d '{"app":"Discord","title":"New message","body":"Build v2.1.1 is live!","led":true}'

# Inspect active notification, queue depth, and recent history
curl http://<device-ip>/api/notify

# Dismiss current popup (returns immediately to previous screen)
curl -X POST http://<device-ip>/api/notify/dismiss

# Clear active popup and queued notifications
curl -X DELETE http://<device-ip>/api/notify
```

## Quick start

### 1. Flash (easiest: browser)

Open the [Web Flasher](https://hellozsoza.github.io/LilyStrike-Plus/) in Chrome or Edge, plug the T-Dongle-S3 Plus in (hold **BOOT** while plugging in if the serial port does not appear), and click **Connect & Install** — firmware + web UI install in one pass. Later updates can be pulled directly over WiFi via **Cloud OTA** (from the Web UI or Physical UI Page 7).

### 2. Build & flash (from source)

```bash
# requirements: PlatformIO CLI (pip install platformio)
cd LilyStrike
pio run -e t-dongle-s3-plus -t upload      # firmware
pio run -e t-dongle-s3-plus -t uploadfs    # web UI (LittleFS image)
```

Insert a **microSD card** (FAT32) to store encrypted scripts, logs, captures, Flipper `.ir` files, and SD config backups.

### 3. First connection

1. Power the dongle from any USB port. On boot the LED blinks 2× orange / 2× teal and the screen opens on the **Status** page showing the IP.
2. Join the WiFi access point:
   - SSID: `Dongle-Setup`
   - Password: `dongle1234`
3. Browse to **http://192.168.4.1** (or `http://lilystrike.local`).
4. Log in — default `admin` / `admin`, accept the EULA, and change the login & WiFi credentials under **Settings**.
5. Optionally connect the dongle to your LAN WiFi under **Settings → WiFi**; it remembers the network across boots, disables its hotspot once connected, and automatically brings the hotspot back if LAN drops for 30 s.

## Defaults cheat-sheet

| Setting | Default | Where to change |
|---|---|---|
| AP SSID | `Dongle-Setup` | Settings → WiFi |
| AP password | `dongle1234` | Settings → WiFi |
| Web login | `admin` / `admin` | Settings → Login |
| mDNS name | `lilystrike.local` | Settings → Hostname |
| BadUSB layout | `hu_HU` (Hungarian) | Settings / per-script |
| BLE radio | Asleep at boot (on-demand Pairing Mode) | Web UI → Bluetooth / Page 3 |
| MCP server | disabled | Settings → MCP |
| Encryption password | *(empty — encryption disabled)* | Settings → Encryption |

## Web flasher & automatic CI Cloud OTA pipeline

- **Live Web Flasher**: [LilyStrike Plus Web Flasher](https://hellozsoza.github.io/LilyStrike-Plus/) (ESP Web Tools on GitHub Pages, plus direct `.bin` download).
- **Localhost**: `python3 flasher/serve.py` → `http://localhost:8722`.

### How automatic CI Cloud OTA works

1. **Push trigger**: Every push to `main` touching firmware (`src/`, `include/`, `platformio.ini`, `boards/`) or Web UI (`data/www/`) triggers `.github/workflows/build-ota.yml`.
2. **Build & hash**: GitHub Actions compiles `firmware.bin` and `littlefs.bin` with PlatformIO (`t-dongle-s3-plus`), hashes `data/www/` into `data/www/build_id.txt`, and runs `python3 tools/update_manifest.py --manifest`.
3. **Exact version fingerprinting**: `tools/update_manifest.py` extracts the ESP-IDF `esp_app_desc_t.app_elf_sha256` directly from `firmware.bin` (matching what `esp_app_get_description()` reports on the dongle), reads `FW_VERSION` from `include/version.h`, and updates `flasher/manifest.json` with SHA-256 checksums for every partition.
4. **Publish**: CI commits the refreshed `flasher/` artifacts back to `main` and deploys GitHub Pages, making the new release immediately live for both the browser flasher and Cloud OTA.
5. **On-device / Web UI update**: Checking for updates (Web UI **Settings → Cloud OTA** or **Physical UI Page 7**) fetches `manifest.json`, compares `appSha256` and `webuiHash` against the running firmware, and only offers an update when a newer build exists. Installing stages the download in PSRAM (or SD) and flashes firmware + LittleFS with a live progress bar on both the Web UI and ST7735 screen.

## Repository layout

```
LilyStrike/
├── .github/workflows/ automated PlatformIO + Cloud OTA GitHub Actions CI
├── boards/            board definitions (dongles3-plus.json + dongles3.json)
├── src/               firmware modules (phys_ui, notify, ble_*, ir, media, totp,
│                      desk_timer, serial_bridge, cloud_ota, theme, webserver, ...)
├── include/           headers, version.h & pin map
├── data/www/          Gruvbox / themed web UI (flashed to LittleFS)
├── flasher/           ESP Web Tools browser flasher + latest binaries & manifest
├── examples/          ready-made DuckyScript payloads
├── tools/             update_manifest.py, flasher packager & relay server
├── docs/              DUCKYSCRIPT.md, WEB-UI.md, MCP.md, SECURITY.md, TROUBLESHOOTING.md
└── platformio.ini     build config (default_envs = t-dongle-s3-plus)
```

## Documentation

| Doc | Contents |
|---|---|
| [`docs/DUCKYSCRIPT.md`](docs/DUCKYSCRIPT.md) | Full DuckyScript language reference + example payloads |
| [`docs/WEB-UI.md`](docs/WEB-UI.md) | Every page and feature of the web interface |
| [`docs/MCP.md`](docs/MCP.md) | MCP/AI integration: tools, auth, example client |
| [`docs/SECURITY.md`](docs/SECURITY.md) | Security model, hardening, threat notes |
| [`docs/TROUBLESHOOTING.md`](docs/TROUBLESHOOTING.md) | Common problems and fixes |

## Building from source

- **Platform:** pioarduino fork of `platform-espressif32` pinned to `55.03.313` (Arduino-ESP32 3.3.13 / ESP-IDF 5.5).
- **Memory:** Global PSRAM heap overflow enabled at boot (`heap_caps_malloc_extmem_enable(1024)`); tasks performing NVS/LittleFS/OTA flash operations keep stacks in internal DRAM.
- **USB mode:** `ARDUINO_USB_MODE=0` (TinyUSB) is required for HID; `CDC_ON_BOOT=0` because TinyUSB owns the composite device.
- **Raw WiFi TX:** the deauth/PCAP stack overrides a symbol in the WiFi library with `-Wl,-zmuldefs`.
- **Key libraries:** `ESP32Async/AsyncTCP`, `ESP32Async/ESPAsyncWebServer`, `ArduinoJson`, `NimBLE-Arduino`, `Adafruit ST7735`, `pololu APA102`, `IRremoteESP8266`, `PNGdec`, `JPEGDEC`, `AnimatedGIF`.

## License / disclaimer

MIT licensed — see [`LICENSE`](LICENSE) (includes a responsible-use addendum). Provided for **lawful security research and education** on systems you own or have written permission to test. No warranty. The authors accept no liability for misuse. Check your local laws — possession of dual-use tooling is regulated in some jurisdictions.

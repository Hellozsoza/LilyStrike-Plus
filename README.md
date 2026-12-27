<p align="center">
  <img src="screenshots/logo.jpg" width="560" alt="LilyStrike logo">
</p>

# LilyStrike Plus

**Advanced pentest, BadUSB, IR remote & display toolkit for the LILYGO T-Dongle-S3 Plus**

Fork of [SaturnsVoid/LilyStrike](https://github.com/SaturnsVoid/LilyStrike) extended for the **LILYGO T-Dongle-S3 Plus** (v1.1.0-plus) with GPIO7 IR TV remote emulation + TV-B-Gone, PNG/JPG/GIF image display on the built-in screen, 180°/4-way rotatable screen orientation, and quote-aware DuckyScript argument parsing (`"..."` / `'...'`).

LilyStrike turns a $10-looking USB dongle into a complete offensive-security toolkit: HID payload execution, IR TV remote control, WiFi recon & attacks, an encrypted storage volume, a full web UI with live WebSocket updates, and an MCP server so an AI assistant can drive the device directly.

> ⚠️ **AUTHORIZED USE ONLY.** LilyStrike is a penetration-testing tool. Using it against computers, networks, or WiFi systems you do not own or have *written* permission to test is illegal in most jurisdictions. The firmware displays an End-User License Agreement on first use and logs every action to an encrypted log on the card. You are responsible for how you use it.

---

![LilyGo T-Dongle-S3 running LilyStrike](screenshots/t-dongle.png)

## Hardware

| Component | Detail |
|---|---|
| Board | LILYGO T-Dongle-S3 Plus (ESP32-S3, 16 MB QIO flash, 8 MB OPI PSRAM) — standard T-Dongle-S3 also supported via `-e t-dongle-s3` |
| Display | ST7735 160×80 color LCD (SPI), rotatable 0° / 90° / 180° / 270° with 180° flip |
| IR Emitter | Infrared LED on GPIO7 (`PIN_IR_SEND`) for TV remote emulation & TV-B-Gone |
| LED | APA102-2020 addressable RGB |
| Storage | microSD card (shares the USB connector through the MSC stack) + LittleFS fallback |
| Button | BOOT (GPIO0) — safe-mode reset / WAIT_BUTTON trigger |
| USB | TinyUSB: HID keyboard + mouse + mass storage, simultaneously |

## Feature overview

- **IR TV Remote Emulator & TV-B-Gone** — control 10 major TV brands (Samsung, LG, Sony, Panasonic, Philips, TCL/Roku, Hisense, Toshiba, Vizio, Sharp) via the built-in GPIO7 IR LED, transmit custom protocol/hex codes or raw µs timings, or sweep 24 universal TV-B-Gone power-off codes
- **PNG, JPG & Animated GIF Display** — upload and display pictures and animated GIFs on the built-in 160×80 ST7735 screen with automatic aspect-ratio scaling and PSRAM buffering
- **Rotatable Screen** — one-click **Flip 180°** (plus 0° / 90° / 180° / 270° modes) saved in NVS so pictures and text are never upside down when plugged into the opposite USB side
- **DuckyScript interpreter** — HID payloads with quoted-string argument support (`"..."` and `'...'` count strings with spaces as a single argument and pass them as-is), variables, conditionals (`IF_OS` / `IF_SSID` / `IF_WIFI`), flow control, host-OS fingerprinting, IR & display commands (`IR_TV`, `IR_SEND`, `IR_RAW`, `IR_TVBGONE`, `SCREEN_IMG`, `SCREEN_ROTATE`), and 55+ device commands (see [`docs/DUCKYSCRIPT.md`](docs/DUCKYSCRIPT.md))
- **Script Studio** — browser IDE with syntax highlighting, encrypted script storage on the SD card, per-script keyboard layout and description
- **Live packet analyzer** — channel-hopping 802.11 monitor: frame counts, AP list with BSSID/channel/security, last-frame decode, optional `.pcap` capture to SD
- **Deauth attack** — targeted deauthentication with 5 method variants and live TX counters
- **EvilAP + Karma** — rogue access point with a customizable captive portal (credential harvesting), plus Karma mode that spawns portals mirroring the networks devices are probing for
- **Host recon** — ARP sweep + TCP port scanner once the device has joined a network
- **False thumbdrive mode** — boots as an innocent read-only USB drive; screen and LED stay dark; hold nothing, look like storage
- **USB storage (MSC)** — expose the SD card over USB on demand (can be combined with encrypted storage)
- **Self-destruct** — one-tap (or scripted) wipe of all secrets and settings
- **Safe mode** — 3 consecutive failed boots ⇒ factory defaults in RAM, so the device is always recoverable
- **Scheduler & autostart** — run scripts on plug-in, on an interval, or at an absolute time
- **Power modes** — Low (80 MHz / 10 dBm), Normal (160 MHz / 17 dBm), High (240 MHz / 19.5 dBm)
- **MAC spoofing** — hardware default, per-boot random, or a fixed custom MAC
- **External tunnel** — reach the device's web UI from anywhere through a tiny relay (see `tools/relay_server.py`)
- **MCP server** — 12 tools so Claude/any MCP client can enumerate scripts, run payloads, and read device state (see [`docs/MCP.md`](docs/MCP.md))
- **Live web UI** — dark-themed, WebSocket-driven console: status strip updates every 2 s, log lines stream as they happen
- **Encrypted everything** — scripts, logs, settings and captures are AES-256-GCM encrypted at rest with your own encryption password

## Quick start

### 1. Flash (easiest: browser)

Open the [Web Flasher](https://hellozsoza.github.io/LilyStrike-Plus/) in Chrome or Edge,
plug the T-Dongle-S3 Plus in (hold **BOOT** while plugging in if the serial port does not appear),
click **Connect & Install** — patched v1.1.0-plus firmware + web UI install in one pass. No toolchain needed.
(Re-flash/update also possible later over WiFi from the web UI.)

### 2. Build & flash (from source)

```bash
# requirements: PlatformIO CLI (pip install platformio)
cd LilyStrike
pio run -t upload          # firmware
pio run -t uploadfs        # web UI (LittleFS image)
```

Insert a **microSD card** (FAT32, any size up to 256 GB tested). The card stores scripts, logs, and captures — all encrypted.

### 3. First connection

1. Power the dongle from any USB port. After boot the LCD shows the AP name and IP.
2. Join the WiFi access point:
   - SSID: `Dongle-Setup`
   - Password: `dongle1234`
3. Browse to **http://192.168.4.1** (or `http://lilystrike.local`).
4. Log in — default `admin` / `admin`.
5. Accept the EULA, then **immediately change** the web password (Settings → Login) and the AP credentials (Settings → WiFi).

### 4. Run your first payload

Plug the dongle into the **target** computer's USB port (it presents itself as an HID keyboard). In the web UI, open **BadUSB**, write a script:

```
REM open a terminal on Windows and print hello
DELAY 1000
GUI r
DELAY 500
STRING cmd
ENTER
DELAY 800
STRING echo hello from LilyStrike
ENTER
```

Press **▶ Run**. The target types it out with human-speed timing.

### 5. Join the device to your network (optional)

Either run a script containing:

```
CONNECT_AP YourNetwork yourPassword
```

or use the WiFi Tools page. Once joined, the device is reachable at its DHCP address *and* still exposes its own AP — both interfaces work simultaneously.

### 6. Enable the AI interface (optional)

Settings → **MCP enabled**, set a token (Settings → MCP), and point any MCP client at `POST http://<device-ip>/mcp` with the header `X-MCP-Token: <your-token>`. See [`docs/MCP.md`](docs/MCP.md).

## Defaults cheat-sheet

| Setting | Default | Where to change |
|---|---|---|
| AP SSID | `Dongle-Setup` | Settings → WiFi |
| AP password | `dongle1234` | Settings → WiFi |
| Web login | `admin` / `admin` | Settings → Login |
| mDNS name | `lilystrike.local` | Settings → Hostname |
| MCP server | disabled | Settings → MCP |
| Encryption password | *(empty — encryption disabled)* | Settings → Encryption |

## Web flasher (no-toolchain install)

The [`flasher/`](flasher/) folder is a self-contained browser flasher
(ESP Web Tools): open the page in Chrome/Edge, click Connect, and the
firmware + web UI install over USB in one pass — no PlatformIO needed.

- **Live now**: [LilyStrike Plus Web Flasher](https://hellozsoza.github.io/LilyStrike-Plus/)
  (GitHub Pages, rebuilt per release with `python3 tools/package_flasher.py`).
- **Localhost**: `python3 flasher/serve.py` → http://localhost:8722
  (localhost counts as a secure context, so Web Serial works).

Firefox/Safari are not supported (no Web Serial) — the page says so and
falls back to the PlatformIO route below.

## Example payloads

The [`examples/`](examples/) folder ships ready-made payloads: download-and-run
for Windows/Linux/macOS, a multi-OS `DETECT_OS` fingerprinting demo, and
document/picture exfiltration scripts that stage files onto the dongle's
encrypted SD card via USB storage. See [`examples/README.md`](examples/README.md).

## Repository layout

```
LilyStrike/
├── boards/            board definitions (dongles3-plus.json + dongles3.json)
├── src/               firmware sources (one file per subsystem, incl. ir.cpp & media.cpp)
├── include/           headers + pin map
├── data/www/          web UI (flashed to LittleFS with uploadfs)
├── flasher/           ESP Web Tools browser flasher + v1.1.0-plus binaries
├── examples/          ready-made payload scripts (install / exfil / multi-OS)
├── tools/             flasher packager & external-access relay
├── docs/              documentation
└── platformio.ini     build config (default_envs = t-dongle-s3-plus)
```

## Screens

| | |
|---|---|
| ![BadUSB Script Studio](screenshots/badusb.png) | ![WiFi Tools](screenshots/wifi_tools.png) |
| ![Live Control](screenshots/live_control.png) | ![Settings](screenshots/settings.png) |

More on every page in the [Web UI Guide](docs/WEB-UI.md).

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
- **USB mode:** `ARDUINO_USB_MODE=0` (TinyUSB) is required for HID; `CDC_ON_BOOT=0` because the TinyUSB stack is owned by the keyboard.
- **Raw WiFi TX:** the deauth/PCAP stack overrides a symbol in the WiFi library with `-Wl,-zmuldefs`. Don't remove that flag.
- **Key libraries:** `ESP32Async/AsyncTCP`, `ESP32Async/ESPAsyncWebServer`, `ArduinoJson`, `Adafruit ST7735`, `pololu APA102`, `IRremoteESP8266`, `PNGdec`, `JPEGDEC`, `AnimatedGIF`.

## License / disclaimer

MIT licensed — see [`LICENSE`](LICENSE) (includes a responsible-use addendum). Provided for **lawful security research and education** on systems you own or have written permission to test. No warranty. The authors accept no liability for misuse. Check your local laws — possession of dual-use tooling is regulated in some jurisdictions.

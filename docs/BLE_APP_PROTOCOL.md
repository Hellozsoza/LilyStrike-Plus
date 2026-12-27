# LilyStrike-Plus BLE Companion App Protocol (v1)

The T-Dongle S3 Plus firmware runs a **NimBLE dual-role stack** (Central for BLE HID keyboards/mice/controllers + Peripheral GATT Server for a phone companion app). The phone app can access **every WebUI API endpoint** over BLE—even when WiFi is off or the phone is not on the dongle's hotspot/LAN—plus real-time status/log push events and low-latency binary HID Live Control.

---

## 1. Discovery & GATT Service

- **Advertised Device Name**: `LilyStrike-Plus`
- **Preferred MTU**: Request `517` immediately after connecting (supported by NimBLE).
- **Primary Service UUID**: `7c4a0001-5b3e-4e8a-9c2d-8f1a2b3c4d00`

| Characteristic | UUID | Properties | Direction | Purpose |
|---|---|---|---|---|
| **RPC Request (RX)** | `7c4a0002-5b3e-4e8a-9c2d-8f1a2b3c4d00` | `WRITE`, `WRITE_NR` | Phone -> Dongle | Framed JSON REST RPC requests (up to 64 KB) |
| **RPC Response (TX)** | `7c4a0003-5b3e-4e8a-9c2d-8f1a2b3c4d00` | `NOTIFY` | Dongle -> Phone | Framed JSON REST RPC responses |
| **Live Events (EVT)** | `7c4a0004-5b3e-4e8a-9c2d-8f1a2b3c4d00` | `NOTIFY` | Dongle -> Phone | Real-time `/ws` mirror (`status` every 2 s, live `log` lines) |
| **Fast HID (HID)** | `7c4a0005-5b3e-4e8a-9c2d-8f1a2b3c4d00` | `WRITE_NR` | Phone -> Dongle | Low-latency binary mouse / keyboard / gamepad input |
| **Device Info (INFO)** | `7c4a0006-5b3e-4e8a-9c2d-8f1a2b3c4d00` | `READ` | Dongle -> Phone | JSON metadata (`name`, `fw`, `proto`, `mtu`, `authRequired`, `maxPayload`) |

---

## 2. Chunk Framing (RX, TX, and EVT)

Every write to **RX** and every notification from **TX** or **EVT** uses a 4-byte binary header so payloads larger than `MTU - 3` stream cleanly across packets:

| Byte(s) | Field | Description |
|---|---|---|
| `0` | `flags` | Bit 0 (`0x01`) = `START`, Bit 1 (`0x02`) = `END`. Single-packet message = `0x03`, middle chunk = `0x00`. |
| `1` | `seq` | Rolling chunk index (`0, 1, 2, ...`, wraps at 256). Resets to `0` on `START`. |
| `2..3` | `msgId` | `uint16_t` little-endian message correlation ID. |
| `4..N` | `payload` | UTF-8 JSON slice (max `min(MTU - 3, 512) - 4` bytes per packet). |

---

## 3. RPC Request & Response Schema

### Request JSON (written framed to `RX`)
```json
{
  "id": 1,
  "m": "POST",
  "p": "/api/ir/tv",
  "q": "",
  "b": {"brand": "samsung", "cmd": "power"}
}
```
- `id` (uint16, optional): Request correlation ID (defaults to frame `msgId`).
- `m` (string): HTTP method (`GET`, `POST`, `DELETE`, `PUT`).
- `p` (string): Endpoint path (e.g. `/api/status`, `/api/script?name=demo.ds`).
- `q` (string, optional): Extra URL-encoded query string (`name=demo.ds`).
- `b` (object or string, optional): Request body.
- `c` (string, optional): Explicit `Cookie` header (`sid=...`). Not needed after logging in over the same BLE connection.

### Response JSON (notified framed on `TX`)
```json
{
  "id": 1,
  "s": 200,
  "ct": "application/json",
  "h": "Set-Cookie:sid=...\n",
  "b": "{\"ok\":true}"
}
```
- `id`: Matching request ID.
- `s`: HTTP status code (`200`, `400`, `401`, `404`, `500`, ...).
- `ct`: Response `Content-Type`.
- `h` (optional): Newline-delimited response headers.
- `b`: Response body string (usually JSON).

---

## 4. Authentication Flow

1. Connect to `LilyStrike-Plus`, request `MTU = 517`, and subscribe to notifications on **TX** (`7c4a0003-...`) and **EVT** (`7c4a0004-...`).
2. Send `POST /api/login` over **RX**:
   ```json
   {"id":1,"m":"POST","p":"/api/login","b":{"user":"admin","pass":"yourpass"}}
   ```
3. On `s: 200`, the firmware automatically binds the issued `sid=...` session token to the active BLE connection handle (and also returns `Set-Cookie` in `h`).
4. Subsequent RPC requests on the same BLE connection automatically inherit the authenticated session, and **Fast HID** (`7c4a0005-...`) unlocks.
5. Disconnecting BLE or calling `POST /api/logout` immediately clears the BLE session binding and releases any held USB HID keys/buttons.

---

## 5. Available API Endpoints (Full WebUI Parity)

Every route registered on the WebUI works identically over BLE RPC:
- **Auth & System**: `POST /api/login`, `POST /api/logout`, `GET /api/status`, `GET /api/log`, `GET/POST /api/settings`, `GET/POST /api/sys`, `GET/POST /api/spoof`, `GET/POST /api/msc`, `POST /api/config/export`, `POST /api/config/import`, `POST /api/reboot`, `POST /api/reset`, `POST /api/format-sd`
- **WiFi**: `GET /api/wifiscan`, `GET /api/wifi/status`, `POST /api/wifi/connect`, `POST /api/wifi/disconnect`
- **DuckyScript & Files**: `GET /api/scripts`, `GET/POST/DELETE /api/script?name=...`, `POST /api/run`, `POST /api/stop`, `GET/POST /api/autostart`, `GET/POST /api/scriptmeta`, `GET /api/layouts`, `GET /api/files?path=...`, `GET/POST/DELETE /api/file?path=...`, `POST /api/filebin?path=...`, `POST /api/mkdir`
- **Display & Media**: `POST /api/dev/screen`, `GET /api/dev/led`, `GET/DELETE /api/media`, `POST /api/media/show`, `POST /api/media/stop`, `POST /api/media/upload_chunk` (`{"name":"anim.gif","offset":0,"b64":"..."}`)
- **IR Remote & TV-B-Gone**: `GET /api/ir/brands`, `POST /api/ir/tv`, `POST /api/ir/send`, `POST /api/ir/raw`, `POST /api/ir/tvbgone/start`, `POST /api/ir/tvbgone/stop`, `GET /api/ir/tvbgone/status`, `GET/POST/DELETE /api/ir/saved`, `POST /api/ir/saved/send`
- **Bluetooth HID Dongle**: `GET /api/ble/status`, `POST /api/ble/scan`, `POST /api/ble/connect`, `POST /api/ble/disconnect`, `POST /api/ble/forget`, `POST /api/ble/type`, `POST /api/ble/auto`
- **Live Control (REST)**: `POST /api/hid/key`, `POST /api/hid/mods`, `POST /api/hid/mouse`
- **Cloud OTA**: `GET /api/ota/cloud/check`, `POST /api/ota/cloud/update`, `GET /api/ota/cloud/status`
- **Scheduler & WiFi Tools**: `GET/POST/DELETE /api/sched`, `POST /api/sched/clear`, `POST/GET /api/evilap/*`, `POST/GET /api/deauth/*`, `POST/GET /api/karma/*`, `POST/GET /api/analyzer/*`, `POST /api/recon/arp`, `POST /api/recon/ports`

---

## 6. Fast Binary HID (`7c4a0005-...`, `WRITE_NR`)

Unframed binary packets for low-latency phone touchpad, virtual keyboard, and controller streaming (ignored unless authenticated):

| Opcode | Format | Action |
|---|---|---|
| `0x01` | `[0x01, buttons(u8), dx(i8), dy(i8), wheel(i8), pan?(i8)]` | Raw USB mouse move/scroll/buttons (`bit0=L, bit1=R, bit2=M`) |
| `0x02` | `[0x02, modifiers(u8), k0, k1, k2, k3, k4, k5]` | Raw 6-KRO USB HID keyboard report (USB HID usage IDs) |
| `0x03` | `[0x03, x(i8), y(i8), z(i8), rz(i8), rx(i8), ry(i8), hat(u8), btn(u32 LE)]` | Raw USB HID gamepad report |
| `0x04` | `[0x04, mode(0=up,1=down,2=tap), utf8KeyName...]` | Named key action (e.g. `"ENTER"`, `"a"`, `"VOLUMEUP"`) |
| `0x05` | `[0x05]` | Release all keys, mouse buttons, and gamepad inputs |

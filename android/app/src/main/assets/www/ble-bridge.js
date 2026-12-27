/* LilyStrike-Plus Android BLE Transport Bridge
 * Transparently routes WebUI fetch(), XMLHttpRequest (/api/media/upload),
 * WebSocket (/ws), and Fast Binary HID (/api/hid/mouse, /api/hid/key)
 * over the native Android BluetoothGatt bridge (window.LilyBle).
 */
(function () {
  if (!window.LilyBle || window.__lilyBleInstalled) return;
  window.__lilyBleInstalled = true;

  const origFetch = window.fetch.bind(window);
  const origXHR = window.XMLHttpRequest;
  const origWS = window.WebSocket;

  let nextId = 1;
  const pending = new Map();
  const wsSockets = new Set();
  let mouseButtons = 0;

  function toB64(bytes) {
    let bin = "";
    const chunk = 0x8000;
    for (let i = 0; i < bytes.length; i += chunk) {
      bin += String.fromCharCode.apply(null, bytes.subarray(i, i + chunk));
    }
    return btoa(bin);
  }

  function sendBleRpc(method, path, bodyObjOrStr, timeoutMs) {
    return new Promise((resolve, reject) => {
      if (!window.LilyBle.isBleReady()) {
        reject(new Error("BLE not connected"));
        return;
      }
      const id = nextId++;
      if (nextId > 60000) nextId = 1;

      const req = { id, m: (method || "GET").toUpperCase(), p: path };
      if (bodyObjOrStr !== undefined && bodyObjOrStr !== null && bodyObjOrStr !== "") {
        req.b = bodyObjOrStr;
      }

      const timer = setTimeout(() => {
        pending.delete(id);
        reject(new Error("BLE RPC timeout for " + path));
      }, timeoutMs || 25000);

      pending.set(id, { resolve, reject, timer });
      const ok = window.LilyBle.rpc(id, JSON.stringify(req));
      if (!ok) {
        clearTimeout(timer);
        pending.delete(id);
        reject(new Error("BLE write failed"));
      }
    });
  }

  window.__lilyBleOnResp = function (raw) {
    let msg;
    try { msg = JSON.parse(raw); } catch (_) { return; }
    const id = msg && msg.id;
    const entry = pending.get(id);
    if (!entry) return;
    clearTimeout(entry.timer);
    pending.delete(id);
    entry.resolve(msg);
  };

  window.__lilyBleOnEvt = function (raw) {
    wsSockets.forEach((sock) => {
      if (sock.readyState === 1 && typeof sock.onmessage === "function") {
        try { sock.onmessage({ data: raw }); } catch (_) {}
      }
    });
  };

  function tryFastHid(path, bodyStr) {
    if (!window.LilyBle.isBleReady() || !bodyStr) return false;
    let obj;
    try { obj = JSON.parse(bodyStr); } catch (_) { return false; }

    if (path === "/api/hid/mouse") {
      let dx = 0, dy = 0, wheel = 0;
      if (obj.button !== undefined) {
        const bit = obj.button === "left" ? 1 : obj.button === "right" ? 2 : obj.button === "middle" ? 4 : 0;
        if (obj.down) mouseButtons |= bit; else mouseButtons &= ~bit;
      }
      if (obj.dx) dx = Math.max(-127, Math.min(127, obj.dx | 0));
      if (obj.dy) dy = Math.max(-127, Math.min(127, obj.dy | 0));
      if (obj.scroll) wheel = Math.max(-127, Math.min(127, obj.scroll | 0));
      const pkt = new Uint8Array([0x01, mouseButtons & 0xFF, dx & 0xFF, dy & 0xFF, wheel & 0xFF, 0]);
      return window.LilyBle.sendFastHid(toB64(pkt));
    }

    if (path === "/api/hid/key" && obj.key) {
      const mode = obj.type === "up" ? 0 : obj.type === "down" ? 1 : 2;
      const enc = new TextEncoder().encode(String(obj.key));
      const pkt = new Uint8Array(2 + enc.length);
      pkt[0] = 0x04;
      pkt[1] = mode;
      pkt.set(enc, 2);
      return window.LilyBle.sendFastHid(toB64(pkt));
    }
    return false;
  }

  function normalizePath(input) {
    const s = typeof input === "string" ? input : (input && input.url ? input.url : "");
    if (s.startsWith("/")) return s;
    try {
      const u = new URL(s, location.href);
      if (u.origin === location.origin) return u.pathname + u.search;
    } catch (_) {}
    return s;
  }

  window.fetch = async function (input, init) {
    const path = normalizePath(input);
    if (!path.startsWith("/api/")) {
      return origFetch(input, init);
    }

    const method = (init && init.method) ? init.method.toUpperCase() : "GET";
    let bodyPayload = undefined;
    if (init && init.body !== undefined && init.body !== null) {
      if (typeof init.body === "string") {
        bodyPayload = init.body;
      } else if (init.body instanceof Uint8Array) {
        bodyPayload = new TextDecoder().decode(init.body);
      } else if (init.body instanceof Blob) {
        bodyPayload = await init.body.text();
      } else {
        bodyPayload = String(init.body);
      }
    }

    // Ultra-low-latency binary HID path for Live Control mouse & keyboard
    if (method === "POST" && (path === "/api/hid/mouse" || path === "/api/hid/key")) {
      if (tryFastHid(path, bodyPayload)) {
        return new Response('{"ok":true}', {
          status: 200,
          headers: { "Content-Type": "application/json" }
        });
      }
    }

    const res = await sendBleRpc(method, path, bodyPayload);
    const status = res.s || 200;
    const ct = res.ct || "application/json";
    const body = typeof res.b === "string" ? res.b : JSON.stringify(res.b ?? {});
    return new Response(body, {
      status,
      headers: { "Content-Type": ct }
    });
  };

  // Intercept XMLHttpRequest for chunked media upload over BLE
  function BleXHR() {
    this._native = null;
    this._method = "GET";
    this._url = "";
    this.status = 0;
    this.readyState = 0;
    this.responseText = "";
    this.upload = { onprogress: null };
    this.onload = null;
    this.onerror = null;
  }

  BleXHR.prototype.open = function (method, url) {
    this._method = (method || "GET").toUpperCase();
    this._url = normalizePath(url);
    if (!this._url.startsWith("/api/")) {
      this._native = new origXHR();
      this._native.open.apply(this._native, arguments);
    }
  };

  BleXHR.prototype.setRequestHeader = function (k, v) {
    if (this._native) this._native.setRequestHeader(k, v);
  };

  BleXHR.prototype.send = function (data) {
    if (this._native) {
      this._native.onload = this.onload;
      this._native.onerror = this.onerror;
      return this._native.send(data);
    }

    if (this._url.startsWith("/api/media/upload")) {
      this._sendMediaChunked(data);
      return;
    }

    if (this._url.startsWith("/api/ota") || this._url.startsWith("/api/fsota")) {
      this.status = 400;
      this.readyState = 4;
      this.responseText = JSON.stringify({
        ok: false,
        error: "Manual .bin OTA requires LAN/Hotspot mode. Over BLE, use Cloud Update (GitHub) instead."
      });
      if (this.onload) this.onload();
      return;
    }

    sendBleRpc(this._method, this._url, typeof data === "string" ? data : undefined)
      .then((res) => {
        this.status = res.s || 200;
        this.readyState = 4;
        this.responseText = typeof res.b === "string" ? res.b : JSON.stringify(res.b ?? {});
        if (this.onload) this.onload();
      })
      .catch(() => {
        this.status = 0;
        this.readyState = 4;
        if (this.onerror) this.onerror();
      });
  };

  BleXHR.prototype._sendMediaChunked = async function (blob) {
    try {
      const qIdx = this._url.indexOf("?");
      const params = new URLSearchParams(qIdx >= 0 ? this._url.slice(qIdx + 1) : "");
      const name = params.get("name") || "upload.png";
      const buf = new Uint8Array(await blob.arrayBuffer());
      const total = buf.length;
      const CHUNK_RAW = 6144; // ~8 KB base64 -> safe inside BLE RPC framing
      let lastResp = { s: 200, b: '{"ok":true}' };

      for (let off = 0; off < total; off += CHUNK_RAW) {
        const slice = buf.subarray(off, Math.min(off + CHUNK_RAW, total));
        const b64 = toB64(slice);
        lastResp = await sendBleRpc(
          "POST",
          "/api/media/upload_chunk",
          JSON.stringify({ name, offset: off, total, b64 }),
          30000
        );
        if ((lastResp.s || 200) !== 200) {
          this.status = lastResp.s || 500;
          this.readyState = 4;
          this.responseText = typeof lastResp.b === "string" ? lastResp.b : JSON.stringify(lastResp.b ?? {});
          if (this.onload) this.onload();
          return;
        }
        if (this.upload && typeof this.upload.onprogress === "function") {
          this.upload.onprogress({
            lengthComputable: true,
            loaded: Math.min(off + slice.length, total),
            total
          });
        }
      }
      this.status = 200;
      this.readyState = 4;
      this.responseText = typeof lastResp.b === "string" ? lastResp.b : JSON.stringify(lastResp.b ?? { ok: true });
      if (this.onload) this.onload();
    } catch (e) {
      this.status = 500;
      this.readyState = 4;
      this.responseText = JSON.stringify({ ok: false, error: String(e && e.message || e) });
      if (this.onload) this.onload();
    }
  };

  window.XMLHttpRequest = BleXHR;

  // Virtual WebSocket fed by BLE EVT (7c4a0004) notifications
  function BleWebSocket(url) {
    if (!String(url).endsWith("/ws")) {
      return new origWS(url);
    }
    this.url = url;
    this.readyState = 0;
    this.onopen = null;
    this.onmessage = null;
    this.onclose = null;
    this.onerror = null;
    wsSockets.add(this);
    setTimeout(() => {
      this.readyState = 1;
      if (typeof this.onopen === "function") this.onopen({});
    }, 50);
  }
  BleWebSocket.CONNECTING = 0;
  BleWebSocket.OPEN = 1;
  BleWebSocket.CLOSING = 2;
  BleWebSocket.CLOSED = 3;
  BleWebSocket.prototype.send = function () {};
  BleWebSocket.prototype.close = function () {
    this.readyState = 3;
    wsSockets.delete(this);
    if (typeof this.onclose === "function") this.onclose({});
  };
  window.WebSocket = BleWebSocket;
})();

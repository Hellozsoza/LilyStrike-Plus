// ============================================================================
// LilyStrike UI - SPA (Tools / Files / Live Control / EvilAP / Reference /
// Status / Settings). Dark+light themes, IDE-style editor, expandable docs.
// All popups are in-page; text normalised to LF everywhere.
// ============================================================================
"use strict";
/* boot error trap: surface fatal JS errors visually (field debugging) */
window.onerror = function(msg, src, line, col) {
  const b = document.createElement("div");
  b.style.cssText = "position:fixed;bottom:0;left:0;right:0;z-index:99999;background:#7f1d1d;color:#fff;padding:8px 14px;font:12px monospace";
  b.textContent = "JS ERROR: " + msg + " @" + line + ":" + col;
  document.body.appendChild(b);
};

const $ = s => document.querySelector(s);
const view = $("#view");

/* ------------------------------ API helpers ------------------------------ */
async function api(path, opts = {}) {
  const r = await fetch(path, opts);
  if (r.status === 401) { location.href = "/login.html"; throw new Error("auth"); }
  const t = await r.text();
  try { return JSON.parse(t); } catch { return t; }
}
const jpost = (p, body) => api(p, {method:"POST", headers:{"Content-Type":"application/json"}, body: JSON.stringify(body)});
const esc = s => String(s).replace(/[&<>"]/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));

/* --------------------------------- icons --------------------------------- */
const ICONS = {
  tools:'<path d="M13 2 4.5 13.5H11L9.5 22 19.5 9.5H12.5L13 2Z" fill="currentColor"/>',
  folder:'<path d="M3 6a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v10a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V6Z" fill="currentColor"/>',
  file:'<path d="M6 2h8l4 4v14a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2Z" fill="currentColor"/>',
  keyboard:'<rect x="2" y="6" width="20" height="12" rx="2" fill="currentColor"/><rect x="5" y="9" width="2" height="2" fill="#fff"/><rect x="9" y="9" width="2" height="2" fill="#fff"/><rect x="13" y="9" width="2" height="2" fill="#fff"/><rect x="17" y="9" width="2" height="2" fill="#fff"/><rect x="7" y="13" width="10" height="2" fill="#fff"/>',
  wifi:'<path d="M12 20a2 2 0 1 0 0-4 2 2 0 0 0 0 4Zm-4.9-6.1a7 7 0 0 1 9.8 0l-1.8 1.8a4.5 4.5 0 0 0-6.2 0l-1.8-1.8ZM3.7 10.4a12 12 0 0 1 16.6 0l-1.8 1.8a9.5 9.5 0 0 0-13 0l-1.8-1.8Z" fill="currentColor"/>',
  book:'<path d="M4 4a2 2 0 0 1 2-2h13v18H6a2 2 0 0 0-2 2V4Z" fill="currentColor"/><path d="M6 17h13v2H6z" fill="#fff" opacity=".4"/>',
  gauge:'<path d="M12 4a8 8 0 0 1 8 8h-3a5 5 0 0 0-10 0H4a8 8 0 0 1 8-8Zm1.4 6.6 3-3 1.4 1.4-3 3a2 2 0 1 1-1.4-1.4Z" fill="currentColor"/>',
  gear:'<path d="M12 8a4 4 0 1 0 0 8 4 4 0 0 0 0-8Zm9 4-2 1 .3 2.1-1.8 1.8-2.1-.3-1 1.8-2.1.4-1.3 1.7-2.6.1L9.4 20l-2.1-.4-1-1.8-2.1.3-1.8-1.8.3-2.1-2-1v-2.4l2-1-.3-2.1L4.2 5.9l2.1.3 1-1.8 2.1-.4L10.7 2.3l2.6-.1 1.3 1.7 2.1-.4 1 1.8 2.1-.3 1.8 1.8-.3 2.1 2 1V12Z" fill="currentColor"/>',
  bolt:'<path d="M13 2 4.5 13.5H11L9.5 22 19.5 9.5H12.5L13 2Z" fill="currentColor"/>',
  os:'<rect x="3" y="4" width="18" height="12" rx="2" fill="currentColor"/><path d="M8 20h8l-1-3H9l-1 3Z" fill="currentColor"/>',
  script:'<path d="M6 2h8l4 4v14a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2Z" fill="currentColor"/><text x="8" y="17" font-size="9" fill="#fff" font-family="monospace">ds</text>',
  // deauth: wifi arcs + cut slash (stroke) - distinct from tools' bolt
  deauth:'<path d="M8.5 16.4a5 5 0 0 1 7 0M5 12.9a10 10 0 0 1 5.3-2.8M19 12.9a10 10 0 0 0-2-1.6M2 8.8a16 16 0 0 1 6-3.2M22 8.8a16 16 0 0 0-6-3.2" stroke="currentColor" stroke-width="2" stroke-linecap="round" fill="none"/><circle cx="12" cy="19.5" r="1.3" fill="currentColor"/><path d="M3 2l19 19" stroke="currentColor" stroke-width="2.4" stroke-linecap="round"/>',
  // evilap: rogue antenna - mast + radiating arcs (stroke) - distinct from wifi
  antenna:'<circle cx="12" cy="7" r="2.2" fill="currentColor"/><path d="M12 9.5V21" stroke="currentColor" stroke-width="2" stroke-linecap="round"/><path d="M7.8 11.2a6 6 0 0 1 0-8.4M16.2 2.8a6 6 0 0 1 0 8.4" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" fill="none"/>',
  // logout: door + arrow (stroke)
  logout:'<path d="M9 21H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h4M16 17l5-5-5-5M21 12H9" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" fill="none"/>',
  // ir: remote emitter waves
  ir:'<rect x="7" y="9" width="10" height="13" rx="2" stroke="currentColor" stroke-width="1.8" fill="none"/><circle cx="12" cy="13.5" r="1.3" fill="currentColor"/><path d="M9.5 17.5h5M8.5 6.5a5 5 0 0 1 7 0M6 4a8.5 8.5 0 0 1 12 0" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" fill="none"/>',
  // display: screen with image frame
  display:'<rect x="2" y="4" width="20" height="13" rx="2" stroke="currentColor" stroke-width="1.8" fill="none"/><circle cx="8" cy="9" r="1.4" fill="currentColor"/><path d="M4 15l5-4 4 3 3-2.5 4 3.5M8 20h8" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" fill="none"/>',
  // ble: classic Bluetooth rune
  ble:'<path d="M7 7l10 10-5 5V2l5 5L7 17" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" fill="none"/>',
};
const icon = (n,s=16) => `<svg width="${s}" height="${s}" viewBox="0 0 24 24" fill="none">${ICONS[n]||ICONS.file}</svg>`;

/* ----------------------------- toast + modals ----------------------------- */
function toast(msg, kind="ok") {
  const el = document.createElement("div");
  el.className = "toast " + kind; el.textContent = msg;
  $("#toastHost").appendChild(el);
  setTimeout(() => el.classList.add("show"), 10);
  setTimeout(() => { el.classList.remove("show"); setTimeout(()=>el.remove(), 400); }, 3000);
}
function modal(html) {
  return new Promise(resolve => {
    $("#modalHost").innerHTML = `<div class="overlay"><div class="modal">${html}</div></div>`;
    window._closeModal = v => { $("#modalHost").innerHTML = ""; resolve(v); };
  });
}
const confirmModal = msg => modal(`<h3>Confirm</h3><p>${esc(msg)}</p>
  <div class="row-end"><button class="danger" onclick="_closeModal(true)">Confirm</button>
  <button onclick="_closeModal(false)">Cancel</button></div>`);
const promptModal = (title, value="") => modal(`<label>${esc(title)}
  <input id="mInput" value="${esc(value)}"></label>
  <div class="row-end"><button class="primary" onclick="_closeModal($('#mInput').value)">Save</button>
  <button onclick="_closeModal(null)">Cancel</button></div>`);

/* --------------------------------- theme --------------------------------- */
const THEME_PRESETS = {
  "gruvbox-dark":   { name:"Gruvbox Dark",   bg:"#282828", panel:"#3c3836", text:"#ebdbb2", muted:"#a89984", accent:"#fe8019", accent2:"#8ec07c", ok:"#b8bb26", warn:"#fabd2f", err:"#fb4934" },
  "gruvbox-light":  { name:"Gruvbox Light",  bg:"#fbf1c7", panel:"#ebdbb2", text:"#3c3836", muted:"#7c6f64", accent:"#d65d0e", accent2:"#427b58", ok:"#79740e", warn:"#b57614", err:"#cc241d" },
  "catppuccin":     { name:"Catppuccin",     bg:"#1e1e2e", panel:"#313244", text:"#cdd6f4", muted:"#a6adc8", accent:"#cba6f7", accent2:"#89dceb", ok:"#a6e3a1", warn:"#f9e2af", err:"#f38ba8" },
  "nord":           { name:"Nord",           bg:"#2e3440", panel:"#3b4252", text:"#eceff4", muted:"#81a1c1", accent:"#88c0d0", accent2:"#8fbcbb", ok:"#a3be8c", warn:"#ebcb8b", err:"#bf616a" },
  "dracula":        { name:"Dracula",        bg:"#282a36", panel:"#44475a", text:"#f8f8f2", muted:"#6272a4", accent:"#bd93f9", accent2:"#8be9fd", ok:"#50fa7b", warn:"#f1fa8c", err:"#ff5555" },
  "tokyo-night":    { name:"Tokyo Night",    bg:"#1a1b26", panel:"#24283b", text:"#c0caf5", muted:"#565f89", accent:"#7aa2f7", accent2:"#7dcfff", ok:"#9ece6a", warn:"#e0af68", err:"#f7768e" },
  "cyberpunk":      { name:"Cyberpunk",      bg:"#0d0221", panel:"#1a0b38", text:"#f4f0ff", muted:"#8b7aa8", accent:"#ff2a85", accent2:"#00f0ff", ok:"#39ff14", warn:"#ffe600", err:"#ff3131" },
  "matrix":         { name:"Matrix",         bg:"#050a05", panel:"#0d1b0d", text:"#c8ffc8", muted:"#4f8a4f", accent:"#00ff41", accent2:"#39ff14", ok:"#00e676", warn:"#b2ff59", err:"#ff5252" },
  "solarized-dark": { name:"Solarized Dark", bg:"#002b36", panel:"#073642", text:"#eee8d5", muted:"#839496", accent:"#cb4b16", accent2:"#2aa198", ok:"#859900", warn:"#b58900", err:"#dc322f" },
};
const THEME_ORDER = [...Object.keys(THEME_PRESETS), "custom"];
let gThemeState = {
  preset: "gruvbox-dark",
  screenPreset: "gruvbox-dark",
  sync: true,
  custom: { ...THEME_PRESETS["gruvbox-dark"] }
};
delete gThemeState.custom.name;

function hexToRgb(h) {
  const s = (h || "#282828").replace("#", "");
  const n = parseInt(s.length === 6 ? s : "282828", 16);
  return [(n >> 16) & 255, (n >> 8) & 255, n & 255];
}
function rgbToHex(r, g, b) {
  const c = v => Math.max(0, Math.min(255, Math.round(v))).toString(16).padStart(2, "0");
  return "#" + c(r) + c(g) + c(b);
}
function mixHex(a, b, t) {
  const [r1,g1,b1] = hexToRgb(a), [r2,g2,b2] = hexToRgb(b);
  return rgbToHex(r1 + (r2 - r1) * t, g1 + (g2 - g1) * t, b1 + (b2 - b1) * t);
}
function hexLum(h) {
  const [r,g,b] = hexToRgb(h).map(v => v / 255);
  return 0.299 * r + 0.587 * g + 0.114 * b;
}
function resolveThemePalette(id) {
  if (id === "custom") return gThemeState.custom;
  if (id === "dark")   return THEME_PRESETS["gruvbox-dark"];
  if (id === "light")  return THEME_PRESETS["gruvbox-light"];
  return THEME_PRESETS[id] || THEME_PRESETS["gruvbox-dark"];
}
function applyThemePalette(pal) {
  const st = document.documentElement.style;
  const isLight = hexLum(pal.bg) > 0.55;
  document.documentElement.dataset.theme = isLight ? "light" : "dark";
  const [ar, ag, ab] = hexToRgb(pal.accent);
  const bg2    = isLight ? mixHex(pal.bg, "#ffffff", 0.28) : mixHex(pal.bg, "#000000", 0.25);
  const panel2 = isLight ? mixHex(pal.panel, pal.bg, 0.4)  : mixHex(pal.panel, pal.text, 0.08);
  const border = mixHex(pal.panel, pal.muted, 0.42);
  const btnFg  = hexLum(pal.accent) > 0.52 ? "#141414" : "#f8f8f2";
  st.setProperty("--bg", pal.bg);
  st.setProperty("--bg2", bg2);
  st.setProperty("--panel", pal.panel);
  st.setProperty("--panel2", panel2);
  st.setProperty("--text", pal.text);
  st.setProperty("--muted", pal.muted);
  st.setProperty("--accent", pal.accent);
  st.setProperty("--accent2", pal.accent2);
  st.setProperty("--accent-dim", `rgba(${ar},${ag},${ab},0.16)`);
  st.setProperty("--border", border);
  st.setProperty("--ok", pal.ok);
  st.setProperty("--warn", pal.warn);
  st.setProperty("--err", pal.err);
  st.setProperty("--btn-fg", btnFg);
  st.setProperty("--glow", isLight ? "none" : `0 0 10px rgba(${ar},${ag},${ab},0.32)`);
  $("#themeBtn").innerHTML = isLight
    ? '<svg width="18" height="18" viewBox="0 0 24 24" fill="currentColor"><path d="M21 12.8A9 9 0 1 1 11.2 3a7 7 0 0 0 9.8 9.8Z"/></svg>'
    : '<svg width="18" height="18" viewBox="0 0 24 24" fill="currentColor"><circle cx="12" cy="12" r="5"/><path d="M12 2v2m0 16v2M2 12h2m16 0h2M4.9 4.9l1.4 1.4m11.4 11.4 1.4 1.4M19.1 4.9l-1.4 1.4M6.3 17.7l-1.4 1.4" stroke="currentColor" stroke-width="2"/></svg>';
}
function saveThemeLocal() {
  try { localStorage.setItem("ls-theme-v2", JSON.stringify(gThemeState)); } catch(e) {}
}
function initTheme() {
  try {
    const raw = localStorage.getItem("ls-theme-v2");
    if (raw) {
      const parsed = JSON.parse(raw);
      if (parsed && parsed.preset) gThemeState = { ...gThemeState, ...parsed };
    } else {
      const legacy = localStorage.getItem("ls-theme");
      if (legacy === "light") gThemeState.preset = "gruvbox-light";
    }
  } catch(e) {}
  applyThemePalette(resolveThemePalette(gThemeState.preset));
}
async function syncThemeFromDevice() {
  try {
    const r = await api("/api/theme");
    if (r && r.preset) {
      gThemeState.preset       = r.preset;
      gThemeState.screenPreset = r.screenPreset || r.preset;
      gThemeState.sync         = (r.sync !== undefined) ? !!r.sync : true;
      if (r.custom) gThemeState.custom = { ...gThemeState.custom, ...r.custom };
      saveThemeLocal();
      applyThemePalette(resolveThemePalette(gThemeState.preset));
      renderThemeUI();
    }
  } catch(e) {}
}
async function saveThemeToDevice(showToast = true) {
  saveThemeLocal();
  applyThemePalette(resolveThemePalette(gThemeState.preset));
  renderThemeUI();
  try {
    await jpost("/api/theme", {
      preset: gThemeState.preset,
      screenPreset: gThemeState.sync ? gThemeState.preset : gThemeState.screenPreset,
      sync: gThemeState.sync,
      custom: gThemeState.custom
    });
    if (showToast) {
      const label = gThemeState.preset === "custom" ? "Custom Theme" : (THEME_PRESETS[gThemeState.preset]?.name || gThemeState.preset);
      toast(`Theme saved: ${label}`);
    }
  } catch(e) {}
}
$("#themeBtn").onclick = () => {
  const idx = THEME_ORDER.indexOf(gThemeState.preset);
  gThemeState.preset = THEME_ORDER[(idx + 1) % THEME_ORDER.length];
  if (gThemeState.sync) gThemeState.screenPreset = gThemeState.preset;
  saveThemeToDevice(true);
};

/* --------------------------------- EULA --------------------------------- */
const EULA_TEXT =
`LILYSTRIKE END USER LICENSE & RESPONSIBILITY AGREEMENT

This device runs penetration-testing firmware intended SOLELY for
authorized security assessments on systems you own or have explicit
written permission to test.

By continuing you acknowledge and agree that:

1. AUTHORIZED USE ONLY. You will only use this device on networks,
   computers and systems that you own or have express, prior
   authorization to test (e.g. signed scope authorization, lab
   equipment, CTF environments).

2. NO WARRANTY. This firmware is provided "as is" without warranty
   of any kind. The authors and contributors accept NO LIABILITY
   for any damage, data loss, or legal consequences arising from
   its use or misuse.

3. YOUR RESPONSIBILITY. Unauthorized access to computer systems is
   a crime in most jurisdictions (e.g. CFAA, Computer Misuse Act).
   You are solely responsible for complying with all applicable
   local, state and federal laws.

4. NO ILLICIT USE. The device will not be used to access, damage,
   disrupt or exfiltrate data from systems without authorization.

If you do not agree, discontinue use of this device immediately.
`;

async function checkEula() {
  try {
    const e = await api("/api/eula");
    if (e.agreed) return;
    // NOTE: no scroll-gating - ticking the checkbox IS the agreement.
    // Scroll detection proved unreliable across mobile browsers.
    // IMPORTANT: modal() returns a Promise that resolves only when the modal
    // CLOSES - so handlers must be wired immediately after the call, NOT
    // after awaiting it (awaiting here deadlocked the whole dialog).
    modal(`<h3>Before you begin</h3>
      <div class="eula-text" id="eulaBox">${esc(EULA_TEXT)}</div>
      <label style="margin-top:12px"><input type="checkbox" id="eulaChk">
        I have read and agree to the terms above</label>
      <div class="row-end"><button class="primary" id="eulaBtn" disabled
        onclick="window._eulaGo()">Agree &amp; Continue</button></div>`);
    const chk = $("#eulaChk"), btn = $("#eulaBtn");
    chk.onchange = () => btn.disabled = !chk.checked;
    window._eulaGo = async () => {
      await jpost("/api/eula", {agreed:true});
      $("#modalHost").innerHTML = "";
      toast("Welcome to LilyStrike");
    };
  } catch(e) {}
}

/* ============================== TOOLS VIEW ============================== */
let curScript = "";
function toolsView() {
  view.innerHTML = `
  <div class="panel">
    <h2>${icon("bolt")} BadUSB &mdash; Script Studio</h2>
    <div style="display:flex;gap:8px;margin-bottom:10px;flex-wrap:wrap">
      <button class="small" onclick="saveScript()">${icon("file",13)} Save</button>
      <button class="small danger" onclick="delScript()">Delete</button>
      <span style="flex:1"></span>
      <button class="small ok primary" id="runBtn" onclick="runScript()">&#9654; Run</button>
      <button class="small danger" id="stopBtn" onclick="api('/api/stop',{method:'POST'})"
        style="display:none">&#9632; Stop</button>
    </div>
    <div class="ide">
      <div class="script-list" id="scriptList">
        <div class="sl-head">Scripts <button class="small" onclick="newScript()">+</button></div>
      </div>
      <div style="flex:1;min-width:0">
        <div class="editor-wrap">
          <pre id="gutter">1</pre>
          <div class="editor-stack">
            <pre id="hl"></pre>
            <textarea id="code" spellcheck="false" autocomplete="off"
              autocorrect="off" autocapitalize="off" wrap="off"
              placeholder="Type DuckyScript here..."></textarea>
          </div>
        </div>
        <div class="ed-status">
          <span id="edPos" class="mono">Ln 1, Col 1</span>
          <span id="edLines" class="mono">1 line</span>
          <span id="edDirty" class="ed-dirty" style="display:none">● Modified</span>
          <span class="ed-hints muted">Tab Indent · Ctrl+S Save · Ctrl+Enter Run · Ctrl+/ Comment · Ctrl+D Dup · Alt+↑/↓ Move</span>
        </div>
        <div style="display:flex;gap:8px;margin-top:10px;flex-wrap:wrap">
          <input id="scriptName" placeholder="filename.ds" style="max-width:200px">
          <input id="scriptDesc" maxlength="60" placeholder="Short description (shown in sidebar)" style="flex:1;min-width:180px">
          <select id="scriptLayout" style="max-width:130px" title="Keyboard layout for this script"></select>
        </div>
      </div>
    </div>
  </div>

  <div class="panel"><h2>${icon("gauge")} Script Scheduler <span class="muted" style="font-size:12px">(cron-lite; needs client network + NTP time)</span></h2>
    <div id="schedList"></div>
    <div style="display:flex;gap:8px;margin-top:8px;flex-wrap:wrap;align-items:center">
      <select id="schedScript" style="width:auto"></select>
      <select id="schedType" style="width:auto" onchange="schedTypeChange()">
        <option value="interval">Every N minutes</option>
        <option value="once">Once at epoch time</option>
      </select>
      <input id="schedInterval" type="number" min="1" value="60" style="max-width:90px" title="minutes">
      <input id="schedAt" type="datetime-local" style="max-width:200px;display:none">
      <button class="small primary" onclick="addSched()">Add schedule</button>
    </div>
  </div>

  <div class="panel"><h2>${icon("bolt")} Autostart Queue <span class="muted" style="font-size:12px">(max 5, runs in order on plug-in)</span></h2>
    <div id="autoList"></div>
    <div style="display:flex;gap:8px;margin-top:8px">
      <select id="autoPick" style="width:auto"></select>
      <button class="small" onclick="addAuto()">Add</button>
      <button class="small danger" onclick="clearAuto()">Clear all</button>
    </div>
  </div>`;
  const code = CODE();
  code.value = code.value.replace(/\r\n?/g, "\n");
  initCodeEditor(code);
  highlight(); syncScroll(); updateEdStatus();
  loadLayouts();
  refreshScriptFiles();
}

/* -------- IDE editor -------- */
const CODE = () => $("#code");
let edDirty = false;
function setEdDirty(v){
  edDirty = !!v;
  const el = $("#edDirty");
  if(el) el.style.display = edDirty ? "" : "none";
}
function updateEdStatus(){
  const c = CODE(); if(!c) return;
  const pos = c.selectionStart || 0;
  const before = c.value.slice(0, pos);
  const ln = before.split("\n").length;
  const col = pos - before.lastIndexOf("\n");
  const total = c.value.split("\n").length;
  const selLen = Math.abs((c.selectionEnd||0) - pos);
  const pEl = $("#edPos"), lEl = $("#edLines");
  if(pEl) pEl.textContent = `Ln ${ln}, Col ${col}` + (selLen ? ` (${selLen} sel)` : "");
  if(lEl) lEl.textContent = `${total} ${total===1?"line":"lines"}`;
}
// Undo-safe text replacement for textarea (preserves browser Ctrl+Z / Ctrl+Y stack)
function edReplace(c, start, end, text, newSelStart, newSelEnd){
  c.focus();
  c.setSelectionRange(start, end);
  let ok = false;
  try { ok = document.execCommand("insertText", false, text); } catch(e) { ok = false; }
  if(!ok) c.setRangeText(text, start, end, "end");
  if(typeof newSelStart === "number")
    c.setSelectionRange(newSelStart, typeof newSelEnd === "number" ? newSelEnd : newSelStart);
  highlight(); syncScroll(); updateEdStatus(); setEdDirty(true);
}
function initCodeEditor(c){
  const IND = "  ";
  const PAIRS = { '"':'"', "'":"'", "(":")", "[":"]" };
  const CLOSERS = new Set(Object.values(PAIRS));
  c.addEventListener("input", () => { highlight(); syncScroll(); updateEdStatus(); setEdDirty(true); });
  c.addEventListener("scroll", syncScroll);
  c.addEventListener("click", updateEdStatus);
  c.addEventListener("keyup", updateEdStatus);
  c.addEventListener("select", updateEdStatus);
  c.addEventListener("keydown", (e) => {
    const mod = e.ctrlKey || e.metaKey;
    const val = c.value;
    const s = c.selectionStart, en = c.selectionEnd;

    // Ctrl/Cmd+S -> Save
    if(mod && !e.shiftKey && e.key.toLowerCase() === "s"){
      e.preventDefault(); saveScript(); return;
    }
    // Ctrl/Cmd+Enter -> Run
    if(mod && e.key === "Enter"){
      e.preventDefault(); runScript(); return;
    }
    // Ctrl/Cmd+/ -> Toggle REM comment on current or selected lines
    if(mod && e.key === "/"){
      e.preventDefault();
      const lStart = val.lastIndexOf("\n", s - 1) + 1;
      const lEndIdx = val.indexOf("\n", en);
      const lEnd = lEndIdx === -1 ? val.length : lEndIdx;
      const block = val.slice(lStart, lEnd);
      const lines = block.split("\n");
      const allCommented = lines.every(l => /^\s*(REM\s|#)/i.test(l) || !l.trim());
      const next = lines.map(l => {
        if(!l.trim()) return l;
        if(allCommented) return l.replace(/^(\s*)(?:REM\s+|#\s?)/i, "$1");
        return l.replace(/^(\s*)/, "$1REM ");
      }).join("\n");
      edReplace(c, lStart, lEnd, next, lStart, lStart + next.length);
      return;
    }
    // Ctrl/Cmd+D -> Duplicate selection or current line
    if(mod && !e.shiftKey && e.key.toLowerCase() === "d"){
      e.preventDefault();
      if(s !== en){
        const chunk = val.slice(s, en);
        edReplace(c, en, en, chunk, en, en + chunk.length);
      } else {
        const lStart = val.lastIndexOf("\n", s - 1) + 1;
        const lEndIdx = val.indexOf("\n", s);
        const lEnd = lEndIdx === -1 ? val.length : lEndIdx;
        const line = val.slice(lStart, lEnd);
        edReplace(c, lEnd, lEnd, "\n" + line, s + line.length + 1, s + line.length + 1);
      }
      return;
    }
    // Alt+Up / Alt+Down -> Move current or selected lines up/down
    if(e.altKey && !mod && (e.key === "ArrowUp" || e.key === "ArrowDown")){
      e.preventDefault();
      const lStart = val.lastIndexOf("\n", s - 1) + 1;
      const lEndIdx = val.indexOf("\n", en);
      const lEnd = lEndIdx === -1 ? val.length : lEndIdx;
      const block = val.slice(lStart, lEnd);
      if(e.key === "ArrowUp"){
        if(lStart === 0) return;
        const prevEnd = lStart - 1;
        const prevStart = val.lastIndexOf("\n", prevEnd - 1) + 1;
        const prevLine = val.slice(prevStart, prevEnd);
        const delta = prevLine.length + 1;
        edReplace(c, prevStart, lEnd, block + "\n" + prevLine, s - delta, en - delta);
      } else {
        if(lEnd >= val.length) return;
        const nextStart = lEnd + 1;
        const nextEndIdx = val.indexOf("\n", nextStart);
        const nextEnd = nextEndIdx === -1 ? val.length : nextEndIdx;
        const nextLine = val.slice(nextStart, nextEnd);
        const delta = nextLine.length + 1;
        edReplace(c, lStart, nextEnd, nextLine + "\n" + block, s + delta, en + delta);
      }
      return;
    }
    // Tab / Shift+Tab -> Indent / Outdent
    if(e.key === "Tab"){
      e.preventDefault();
      if(s === en && !e.shiftKey){
        edReplace(c, s, en, IND, s + IND.length);
      } else {
        const lStart = val.lastIndexOf("\n", s - 1) + 1;
        const lEndIdx = val.indexOf("\n", en);
        const lEnd = lEndIdx === -1 ? val.length : lEndIdx;
        const lines = val.slice(lStart, lEnd).split("\n");
        let firstDelta = 0, totalDelta = 0;
        const nextLines = lines.map((l, idx) => {
          if(e.shiftKey){
            const m = l.match(/^(  |\t| )/);
            const d = m ? m[0].length : 0;
            if(idx === 0) firstDelta = -d;
            totalDelta -= d;
            return l.slice(d);
          } else {
            if(idx === 0) firstDelta = IND.length;
            totalDelta += IND.length;
            return IND + l;
          }
        });
        const next = nextLines.join("\n");
        const ns = Math.max(lStart, s + firstDelta);
        const ne = Math.max(ns, en + totalDelta);
        edReplace(c, lStart, lEnd, next, ns, ne);
      }
      return;
    }
    // Enter -> Auto-indent (extra indent after IF/ELSE blocks)
    if(e.key === "Enter" && !mod){
      e.preventDefault();
      const lStart = val.lastIndexOf("\n", s - 1) + 1;
      const curLine = val.slice(lStart, s);
      const baseInd = (curLine.match(/^\s*/) || [""])[0];
      const extra = /^\s*(IF|IF_OS|IF_WIFI|IF_SSID|ELSE|ELSE_IF)\b/i.test(curLine) ? IND : "";
      const ins = "\n" + baseInd + extra;
      edReplace(c, s, en, ins, s + ins.length);
      return;
    }
    // Smart Home -> jump to first non-whitespace or col 0
    if(e.key === "Home" && !mod){
      const lStart = val.lastIndexOf("\n", s - 1) + 1;
      const lEndIdx = val.indexOf("\n", s);
      const line = val.slice(lStart, lEndIdx === -1 ? val.length : lEndIdx);
      const firstNonWs = lStart + (line.match(/^\s*/) || [""])[0].length;
      const target = (s === firstNonWs) ? lStart : firstNonWs;
      e.preventDefault();
      if(e.shiftKey) c.setSelectionRange(Math.min(target, en), Math.max(target, en));
      else c.setSelectionRange(target, target);
      updateEdStatus();
      return;
    }
    // Backspace -> delete empty auto-closed pair
    if(e.key === "Backspace" && !mod && s === en && s > 0){
      const prev = val[s - 1], next = val[s];
      if(PAIRS[prev] && PAIRS[prev] === next){
        e.preventDefault();
        edReplace(c, s - 1, s + 1, "", s - 1);
        return;
      }
    }
    // Skip over existing closing delimiter
    if(!mod && s === en && CLOSERS.has(e.key) && val[s] === e.key && !PAIRS[e.key]){
      e.preventDefault();
      c.setSelectionRange(s + 1, s + 1);
      updateEdStatus();
      return;
    }
    // Auto-close quotes & brackets (or wrap selection)
    if(!mod && PAIRS[e.key]){
      const close = PAIRS[e.key];
      if(s === en && val[s] === close && (e.key === '"' || e.key === "'")){
        e.preventDefault();
        c.setSelectionRange(s + 1, s + 1);
        updateEdStatus();
        return;
      }
      e.preventDefault();
      if(s !== en){
        const wrapped = e.key + val.slice(s, en) + close;
        edReplace(c, s, en, wrapped, s + 1, en + 1);
      } else {
        edReplace(c, s, en, e.key + close, s + 1);
      }
      return;
    }
  });
}
// NOTE ordering: longer words first so ELSE_IF is not eaten by ELSE and
// STRINGLN not by STRING. All anchors allow leading indent (tabs/spaces).
// Auto-derived from ducky.cpp command set (longest-first alternation).
// Regenerate when adding commands to ducky.cpp.
const FLOW = /^(ELSE_IF|IF_SSID|IF_WIFI|END_IF|IF_BLE|IF_OS|ELSE|IF)\b/i;
const CMD = /^(DEFAULT_DELAY|DEFAULTDELAY|RELEASE_KEY|RIGHTARROW|LEFTARROW|DOWNARROW|BACKSPACE|PAGEDOWN|CAPSLOCK|STRINGLN|HOLD_KEY|UPARROW|WINDOWS|CONTROL|COMMAND|INSERT|DELETE|PAGEUP|ESCAPE|STRING|REPEAT|SHIFT|SPACE|DELAY|ENTER|ALTGR|CTRL|HOME|APP|GUI|ALT|TAB|F\d{1,2})\b/i;
const CUSTOM = /^(MOUSE_MOVE_SMOOTH|BRUTEFORCE_LOGIN|BRUTEFORCE_PIN|BLE_DISCONNECT|BLE_CONNECTED|SELF_DESTRUCT|SCREEN_ROTATE|DISABLE_CAPS|JIGGLE_MOUSE|PCAP_CAPTURE|SCREEN_STATS|BLE_CONNECT|MOUSE_CLICK|RANDOM_CHAR|SCREEN_TEXT|TRIGGER_KEY|USB_STORAGE|WAIT_BUTTON|BLE_FORGET|CONNECT_AP|HUMAN_TYPE|IR_TVBGONE|RANDOM_NUM|RESET_FIRM|RUN_SCRIPT|SCREEN_CLR|SCREEN_IMG|SCREEN_OFF|DETECT_OS|DISCON_AP|LED_BLINK|SCREEN_ON|SSID_SPAM|USB_SPOOF|BLE_SCAN|BLE_TYPE|BLE_AUTO|ON_ERROR|IR_SEND|LED_OFF|DEAUTH|GET_IP|IR_RAW|LED_ON|REBOOT|TUNNEL|IR_TV|LABEL|GOTO|STOP|LOG|VAR)\b/i;
const FLOW_W = /\b(ELSE_IF|IF_SSID|IF_WIFI|END_IF|IF_BLE|IF_OS|ELSE|IF)\b/gi;
const CUSTOM_W = /\b(MOUSE_MOVE_SMOOTH|BRUTEFORCE_LOGIN|BRUTEFORCE_PIN|BLE_DISCONNECT|BLE_CONNECTED|SELF_DESTRUCT|SCREEN_ROTATE|DISABLE_CAPS|JIGGLE_MOUSE|PCAP_CAPTURE|SCREEN_STATS|BLE_CONNECT|MOUSE_CLICK|RANDOM_CHAR|SCREEN_TEXT|TRIGGER_KEY|USB_STORAGE|WAIT_BUTTON|BLE_FORGET|CONNECT_AP|HUMAN_TYPE|IR_TVBGONE|RANDOM_NUM|RESET_FIRM|RUN_SCRIPT|SCREEN_CLR|SCREEN_IMG|SCREEN_OFF|DETECT_OS|DISCON_AP|LED_BLINK|SCREEN_ON|SSID_SPAM|USB_SPOOF|BLE_SCAN|BLE_TYPE|BLE_AUTO|ON_ERROR|IR_SEND|LED_OFF|DEAUTH|GET_IP|IR_RAW|LED_ON|REBOOT|TUNNEL|IR_TV|LABEL|GOTO|STOP|LOG|VAR)\b/gi;
const CMD_W = /\b(DEFAULT_DELAY|DEFAULTDELAY|RELEASE_KEY|RIGHTARROW|LEFTARROW|DOWNARROW|BACKSPACE|PAGEDOWN|CAPSLOCK|STRINGLN|HOLD_KEY|UPARROW|WINDOWS|CONTROL|COMMAND|INSERT|DELETE|PAGEUP|ESCAPE|REPEAT|SHIFT|SPACE|DELAY|ENTER|ALTGR|CTRL|HOME|APP|GUI|ALT|TAB|F\d{1,2})\b/gi;

function hlArgs(rest) {
  // Highlight quoted strings first, then keywords & numbers outside quotes
  const parts = rest.split(/(&quot;(?:(?!&quot;).)*&quot;|'[^']*')/g);
  return parts.map((p, i) => {
    if (i % 2 === 1) return `<span class="tok-str">${p}</span>`;
    return p
      .replace(FLOW_W, '<span class="tok-flow">$1</span>')
      .replace(CUSTOM_W, '<span class="tok-custom">$1</span>')
      .replace(CMD_W, '<span class="tok-cmd">$1</span>')
      .replace(/\b(\d+)\b/g, '<span class="tok-num">$1</span>');
  }).join("");
}
function highlight() {
  const lines = CODE().value.split("\n");
  let out = "", g = "";
  lines.forEach((ln, i) => {
    g += (i+1) + "\n";
    const ind = (ln.match(/^\s*/) || [""])[0];   // indent preserved outside spans
    const body = ln.slice(ind.length);
    let seg;
    if (/^(REM\b|REM_|#)/i.test(body)) {
      seg = `<span class="tok-rem">${esc(body)}</span>`;
    } else {
      let m = body.match(FLOW);
      if (m) seg = `<span class="tok-flow">${esc(m[0])}</span>` + hlArgs(esc(body.slice(m[0].length)));
      else if ((m = body.match(CUSTOM))) seg = `<span class="tok-custom">${esc(m[0])}</span>` + hlArgs(esc(body.slice(m[0].length)));
      else if ((m = body.match(CMD))) {
        const rest = body.slice(m[0].length);
        seg = `<span class="tok-cmd">${esc(m[0])}</span>` +
              (/^STRING/i.test(m[0]) ? `<span class="tok-str">${esc(rest)}</span>` : hlArgs(esc(rest)));
      } else seg = esc(body).replace(/\b(\d+)\b/g, '<span class="tok-num">$1</span>');
    }
    out += esc(ind) + seg + "\n";
  });
  $("#hl").innerHTML = out + "\n";
  $("#gutter").textContent = g;
}
function syncScroll(){
  const hl=$("#hl"), gt=$("#gutter"), c=CODE();
  if(!hl||!c) return;
  hl.scrollTop=c.scrollTop; hl.scrollLeft=c.scrollLeft;
  if(gt) gt.scrollTop=c.scrollTop;
}
/* poll run state for Run/Stop buttons */
setInterval(async()=>{
  const rb=$("#runBtn"), sb=$("#stopBtn"); if(!rb||!sb)return;
  try{ const s=await api("/api/status");
    const running=(s.scriptState==="RUNNING");
    rb.style.display=running?"none":""; sb.style.display=running?"":"none";
  }catch(e){}
},2000);

/* -------- script file list (sidebar) -------- */
let _scriptsLoaded=false;
async function refreshSched(){
  try{
    const list = await api("/api/sched");
    const box=$("#schedList"); if(!box) return;
    box.innerHTML = list.map((e,i)=>`
      <div class="auto-item">
        <span class="ord">${i+1}</span>${icon("script",13)}
        <span>${esc(e.script)}
          <small class="muted" style="display:block">
            ${e.interval>0 ? "every "+e.interval+" min" : "one-shot at "+(new Date(e.at*1000).toLocaleString())}
            ${e.last?` · last run ${new Date(e.last*1000).toLocaleTimeString()}`:""}
          </small></span>
        <button class="small danger" onclick="delSched(${i})">&#10005;</button>
      </div>`).join("") || `<p class="muted" style="font-size:13px">No scheduled scripts.</p>`;
  }catch(e){}
}
function schedTypeChange(){
  const once=$("#schedType").value==="once";
  $("#schedInterval").style.display=once?"none":"";
  $("#schedAt").style.display=once?"":"none";
}
async function addSched(){
  const script=$("#schedScript").value; if(!script) return toast("Pick a script","err");
  let body;
  if($("#schedType").value==="once"){
    const v=$("#schedAt").value; if(!v) return toast("Pick a date/time","err");
    body={script, at: Math.floor(new Date(v).getTime()/1000)};
  } else {
    const m=+$("#schedInterval").value; if(!m||m<1) return toast("Interval must be >= 1 min","err");
    body={script, intervalMin:m};
  }
  await jpost("/api/sched", body);
  toast("Scheduled "+script); refreshSched();
}
async function delSched(i){
  await api("/api/sched",{method:"DELETE",headers:{"Content-Type":"application/json"},body:JSON.stringify({index:i})});
  refreshSched();
}
async function refreshScriptFiles(retry=true){
  try{
    const list = await api("/api/scripts");
    const box = $("#scriptList");
    if(!box) return;
    box.innerHTML = `<div class="sl-head">Scripts <button class="small" onclick="newScript()">+</button></div>` +
      list.map(s=>`<button class="sfile ${s.name===curScript?"active":""}"
        title="${esc(s.desc||"")}"
        onclick="loadScript('${esc(s.name)}')">${icon("script",13)}
        <span>${esc(s.name)}${s.desc?`<br><small style="color:var(--muted);font-weight:400">${esc(s.desc)}</small>`:""}</span></button>`).join("")
      || `<div class="sl-head" style="font-weight:400">No scripts yet</div>`;
    const pick=$("#autoPick"); if(pick) pick.innerHTML = list.map(s=>`<option>${esc(s.name)}</option>`).join("");
    const sp=$("#schedScript"); if(sp) sp.innerHTML = list.map(s=>`<option>${esc(s.name)}</option>`).join("");
    _scriptsLoaded=true;
    renderAuto(); refreshSched();
  }catch(e){
    if(retry) setTimeout(()=>refreshScriptFiles(false), 800);   // one retry (SD can be slow at boot)
  }
}
async function loadScript(n){
  if (typeof n !== "string") return;
  const t = await api("/api/script?name="+encodeURIComponent(n));
  CODE().value = String(t).replace(/\r\n?/g,"\n");
  curScript = n; $("#scriptName").value = n;
  // load description + layout from the meta sidecar
  api("/api/scriptmeta?name="+encodeURIComponent(n)).then(m=>{
    $("#scriptDesc").value = m.desc||"";
    $("#scriptLayout").value = m.layout||"hu_HU";
  }).catch(()=>{ $("#scriptDesc").value=""; $("#scriptLayout").value="hu_HU"; });
  highlight(); syncScroll(); refreshScriptFiles();
  toast("Loaded "+n);
}
function newScript(){
  CODE().value=""; curScript=""; $("#scriptName").value=""; $("#scriptDesc").value="";
  $("#scriptLayout").value="hu_HU";
  highlight(); syncScroll(); updateEdStatus(); setEdDirty(false); refreshScriptFiles(); toast("New script");
}
let _layoutsLoaded=false;
function loadLayouts(){
  if(_layoutsLoaded) return; _layoutsLoaded=true;
  api("/api/layouts").then(l=>{
    $("#scriptLayout").innerHTML = l.map(x=>`<option>${esc(x)}</option>`).join("");
    $("#scriptLayout").value="hu_HU";
  }).catch(()=>{});
}
async function saveScript(){
  let n=$("#scriptName").value.trim();
  if(!n) return toast("Enter a filename first","err");
  if(!n.endsWith(".ds")) n += ".ds";
  $("#scriptName").value = n;
  await jpost("/api/script",{name:n,text:CODE().value});
  // description + layout saved to an encrypted sidecar next to the script
  await jpost("/api/scriptmeta",{name:n,desc:$("#scriptDesc").value,layout:$("#scriptLayout").value});
  curScript=n; setEdDirty(false); refreshScriptFiles(); toast("Saved "+n);
}
async function delScript(){
  const n = curScript || $("#scriptName").value.trim();
  if(!n || !(await confirmModal("Delete "+n+"?"))) return;
  await api("/api/script?name="+encodeURIComponent(n),{method:"DELETE"});
  newScript(); toast("Deleted "+n);
}
async function runScript(){
  const text=CODE().value.replace(/\r\n?/g,"\n");
  await jpost("/api/run", text.trim()?{text}: {name:curScript});
  toast("Script started");
}

/* -------- autostart queue (max 5, reorderable) -------- */
let autoQ=[];
async function renderAuto(){
  autoQ = await api("/api/autostart");
  const box = $("#autoList"); if(!box) return;
  box.innerHTML = autoQ.map((n,i)=>`
    <div class="auto-item">
      <span class="ord">${i+1}</span>
      ${icon("script",13)}
      <span>${esc(n)}</span>
      <button class="small" title="Up" onclick="moveAuto(${i},-1)" ${i===0?"disabled":""}>&#9650;</button>
      <button class="small" title="Down" onclick="moveAuto(${i},1)" ${i===autoQ.length-1?"disabled":""}>&#9660;</button>
      <button class="small danger" title="Remove" onclick="rmAuto(${i})">&#10005;</button>
    </div>`).join("") || `<p class="muted" style="font-size:13px">No autostart scripts. Add one below.</p>`;
}
async function autoSet(names){
  const r = await jpost("/api/autostart",{names});
  if(r && r.ok===false) toast("Save failed: "+(r.error||"SD write error"),"err");
}
async function moveAuto(i,d){
  const j=i+d;
  [autoQ[i],autoQ[j]]=[autoQ[j],autoQ[i]];
  await autoSet(autoQ); renderAuto();
}
async function addAuto(){
  if(autoQ.length>=5) return toast("Autostart queue is full (max 5)","err");
  const n=$("#autoPick").value; if(!n)return;
  autoQ.push(n); await autoSet(autoQ); renderAuto(); toast("Added to autostart");
}
async function rmAuto(i){ autoQ.splice(i,1); await autoSet(autoQ); renderAuto(); }
async function clearAuto(){ await autoSet([]); renderAuto(); toast("Autostart cleared"); }

/* ============================== FILES VIEW ============================== */
let fbCur="/";
function fileIcon(name,isDir){
  if(isDir) return icon("folder");
  if(name.endsWith(".ds")) return icon("script");
  if(/\.(png|jpg|bmp|gif)$/i.test(name)) return icon("gauge");
  return icon("file");
}
function filesView(){
  view.innerHTML=`<div class="panel"><h2>${icon("folder")} File Manager</h2>
    <div class="crumbs" id="crumbs"></div>
    <div style="display:flex;gap:8px;margin-bottom:10px;flex-wrap:wrap">
      <button class="small" onclick="fbUp()">&#8592; Up</button>
      <span style="flex:1"></span>
      <input type="file" id="upFile" style="display:none" onchange="upload()">
      <button class="small" onclick="$('#upFile').click()">${icon("file",12)} Upload</button>
      <button class="small" onclick="fbNew()">New file</button>
      <button class="small" onclick="fbNewDir()">New folder</button>
    </div>
    <table id="fbTable"></table></div>`;
  fbGo("/");
}
function fbCrumbs(p){
  const parts = p.split("/").filter(x=>x);
  let html = `<a href="#" onclick="fbGo('/');return false">${icon("folder",14)} root</a>`;
  let acc="";
  for(const part of parts){ acc+="/"+part;
    html += ` <span class="sep">/</span> <a href="#" onclick="fbGo('${esc(acc)}');return false">${esc(part)}</a>`; }
  $("#crumbs").innerHTML = html;
}
async function fbGo(p){
  fbCur = (p==="/"||!p.endsWith("/"))?p:p.slice(0,-1);
  $("#fbPath") ; fbCrumbs(fbCur);
  try{
    const items=await api("/api/files?path="+encodeURIComponent(fbCur));
    $("#fbTable").innerHTML="<tr><th>Name</th><th>Size</th><th style='width:40%'>Actions</th></tr>"+
     items.map(f=>{
       const fp=(fbCur==="/")?"/"+f.name:fbCur+"/"+f.name;
       const isImg=/\.(png|jpe?g|gif)$/i.test(f.name);
       const cls=f.dir?"f-dir":f.name.endsWith(".ds")?"f-ds":(isImg||/\.(zip|img|bin)$/i.test(f.name))?"f-img":"f-file";
       const act=f.dir
         ?`<a href="#" onclick="fbGo('${esc(fp)}');return false">Open</a>`
         :`${f.name.endsWith(".ds")?`<a href="#" onclick="runSd('${esc(fp)}');return false">Run</a> · `:""}
           ${isImg?`<a href="#" onclick="showMediaFile('${esc(fp)}');return false">Show</a> · `:""}
           <a href="#" onclick="editSd('${esc(fp)}');return false">Edit</a> ·
           <a href="#" onclick="delFb('${esc(fp)}');return false" class="err">Delete</a>`;
       return `<tr class="frow ${cls}"><td>${fileIcon(f.name,f.dir)}${esc(f.name)}</td>
         <td class="muted">${f.dir?"—":f.size+" B"}</td><td class="f-actions">${act}</td></tr>`;
     }).join("") || `<tr><td colspan="3" class="muted">Empty folder</td></tr>`;
  }catch(e){ toast("Cannot open "+p,"err"); }
}
function fbUp(){ fbGo(fbCur.replace(/\/[^/]*$/,"")||"/"); }
async function delFb(p){ if(await confirmModal("Delete "+p+"?")){await api("/api/file?path="+encodeURIComponent(p),{method:"DELETE"});fbGo(fbCur);} }
async function runSd(p){ await jpost("/api/run",{name:p.split("/").pop()}); toast("Running "+p); }
async function upload(){
  const f=$("#upFile").files[0]; if(!f)return;
  try{
    const b64=btoa(await f.text());
    const r=await fetch("/api/filebin?path="+encodeURIComponent(fbCur+"/"+f.name),
      {method:"POST",headers:{"Content-Type":"application/json"},body:JSON.stringify({b64})});
    if(r.ok){toast("Uploaded "+f.name); fbGo(fbCur);}
    else toast("Upload failed ("+r.status+")","err");
  }catch(e){ toast("Upload failed","err"); }
}
async function editSd(p){
  const t = await fetch("/api/file?path="+encodeURIComponent(p)).then(r=>r.ok?r.text():null).catch(()=>null);
  if(t===null) return toast("Could not read "+p,"err");
  // .ds files open in the Script Studio instead
  if(p.endsWith(".ds")){
    location.hash="#tools";
    setTimeout(()=>{ CODE().value=String(t).replace(/\r\n?/g,"\n");
      curScript=p.split("/").pop(); $("#scriptName").value=curScript;
      highlight(); syncScroll(); },60);
    return;
  }
  await modal(`<label>Edit ${esc(p)}
    <textarea id="mEdit" rows="14" class="mono">${esc(String(t).replace(/\r\n?/g,"\n"))}</textarea></label>
    <div class="row-end"><button class="primary" onclick="_closeModal($('#mEdit').value)">Save</button>
    <button onclick="_closeModal(null)">Cancel</button></div>`)
    .then(async content=>{
      if(content===null)return;
      await jpost("/api/file",{path:p,content});
      toast("Saved "+p); fbGo(fbCur);
    });
}
async function fbNew(){
  const n=await promptModal("New file name"); if(!n)return;
  await jpost("/api/file",{path:(fbCur==="/"?"":fbCur)+"/"+n,content:""});
  fbGo(fbCur); toast("Created "+n);
}
async function fbNewDir(){
  const n=await promptModal("New folder name"); if(!n)return;
  await api("/api/mkdir?path="+encodeURIComponent((fbCur==="/"?"":fbCur)+"/"+n),{method:"POST"});
  fbGo(fbCur);
}

/* =========================== LIVE CONTROL VIEW =========================== */
let ctrlTimer=null, heldMods=new Set();
const KEY_ROWS=[["`","1","2","3","4","5","6","7","8","9","0","-","=","BACKSPACE"],
 ["TAB","q","w","e","r","t","y","u","i","o","p","[","]","\\"],
 ["CAPSLOCK","a","s","d","f","g","h","j","k","l",";","'","ENTER"],
 ["SHIFT","z","x","c","v","b","n","m",",",".","/","UP"],
 ["CTRL","GUI","ALT","SPACE","ESC","LEFT","DOWN","RIGHT"]];
const MOD_NAMES=["CTRL","GUI","ALT","SHIFT","ALTGR"];
let mouseMode="pad";

let physKbEnabled = true;
const physMods = new Set();
const physKeysDown = new Set();
let _physKbAttached = false;

function mapDomKeyToHid(e){
  const k = e.key;
  if(k==="Control") return {mod:"CTRL"};
  if(k==="Shift")   return {mod:"SHIFT"};
  if(k==="Alt")     return {mod:"ALT"};
  if(k==="Meta")    return {mod:"GUI"};
  if(k==="AltGraph")return {mod:"ALTGR"};
  const map={
    Enter:"ENTER", Backspace:"BACKSPACE", Tab:"TAB", Escape:"ESC",
    Delete:"DELETE", Insert:"INSERT", Home:"HOME", End:"END",
    PageUp:"PAGEUP", PageDown:"PAGEDOWN", CapsLock:"CAPSLOCK",
    ArrowUp:"UP", ArrowDown:"DOWN", ArrowLeft:"LEFT", ArrowRight:"RIGHT",
    " ":"SPACE"
  };
  if(map[k]) return {key:map[k]};
  if(/^F([1-9]|1[0-2])$/.test(k)) return {key:k};
  if(k && k.length===1) return {key:k};
  return null;
}
function syncAllMods(){
  const all = new Set([...heldMods, ...physMods]);
  api("/api/hid/mods",{method:"POST",headers:{"Content-Type":"application/json"},
    body:JSON.stringify({mods:[...all]})});
  document.querySelectorAll("#mods .mod").forEach(b=>{
    b.classList.toggle("held", all.has(b.dataset.mod));
  });
}
function releaseAllPhysInput(){
  let modChanged = false;
  if(physMods.size){ physMods.clear(); modChanged = true; }
  for(const hk of physKeysDown){
    api("/api/hid/key",{method:"POST",headers:{"Content-Type":"application/json"},
      body:JSON.stringify({key:hk,type:"up"})});
  }
  physKeysDown.clear();
  if(modChanged) syncAllMods();
}
function onPhysKeyDown(e){
  if(!physKbEnabled) return;
  const tag = (e.target && e.target.tagName) ? e.target.tagName.toUpperCase() : "";
  if(tag==="INPUT" || tag==="TEXTAREA" || tag==="SELECT" || (e.target && e.target.isContentEditable)) return;
  const m = mapDomKeyToHid(e);
  if(!m) return;
  e.preventDefault();
  if(m.mod){
    if(!physMods.has(m.mod)){ physMods.add(m.mod); syncAllMods(); }
    return;
  }
  if(e.repeat) return;
  physKeysDown.add(m.key);
  api("/api/hid/key",{method:"POST",headers:{"Content-Type":"application/json"},
    body:JSON.stringify({key:m.key,type:"down"})});
}
function onPhysKeyUp(e){
  if(!physKbEnabled) return;
  const m = mapDomKeyToHid(e);
  if(!m) return;
  if(m.mod){
    if(physMods.has(m.mod)){ physMods.delete(m.mod); syncAllMods(); }
    return;
  }
  if(physKeysDown.has(m.key)){
    physKeysDown.delete(m.key);
    api("/api/hid/key",{method:"POST",headers:{"Content-Type":"application/json"},
      body:JSON.stringify({key:m.key,type:"up"})});
  }
}
function attachPhysKb(){
  if(_physKbAttached) return;
  window.addEventListener("keydown", onPhysKeyDown);
  window.addEventListener("keyup", onPhysKeyUp);
  window.addEventListener("blur", releaseAllPhysInput);
  _physKbAttached = true;
}
function detachPhysKb(){
  if(!_physKbAttached) return;
  releaseAllPhysInput();
  window.removeEventListener("keydown", onPhysKeyDown);
  window.removeEventListener("keyup", onPhysKeyUp);
  window.removeEventListener("blur", releaseAllPhysInput);
  _physKbAttached = false;
}
function setPhysKb(on){
  physKbEnabled = !!on;
  if(!physKbEnabled) releaseAllPhysInput();
}

function controlView(){
  clearInterval(ctrlTimer);
  let kbHtml="";
  for(const row of KEY_ROWS){
    kbHtml+='<div class="kbrow">';
    for(const k of row){
      const cls = k==="SPACE" ? "key k-space" : (k.length>1 ? "key k-wide" : "key");
      kbHtml+=`<button class="${cls}" data-key="${esc(k)}">${k==="SPACE"?"SPACE":k}</button>`;
    }
    kbHtml+='</div>';
  }
  view.innerHTML=`<div class="panel"><h2>${icon("keyboard")} Live Control</h2>
   <div style="display:flex;justify-content:space-between;align-items:center;flex-wrap:wrap;gap:8px;margin-bottom:6px">
     <p class="muted" style="margin:0">Control the host computer directly. Modifier buttons are sticky.</p>
     <label style="margin:0;display:inline-flex;align-items:center;gap:6px;font-size:12.5px">
       <input type="checkbox" id="physKbCap" ${physKbEnabled?"checked":""} style="width:auto" onchange="setPhysKb(this.checked)">
       Capture physical keyboard (PC)
     </label>
   </div>
   <div class="live-wrap">
    <div class="live-sec live-kbd" style="flex:1.4;min-width:0">
      <h3 style="font-size:13px;color:var(--muted)">KEYBOARD</h3>
      <div class="mod-row" id="mods">
        ${MOD_NAMES.map(m=>`<button class="key mod" data-mod="${m}">${m}</button>`).join("")}
      </div>
      <div id="kbd">${kbHtml}</div>
    </div>
    <div class="live-sec live-ptr" style="flex:1;min-width:250px">
      <h3 style="font-size:13px;color:var(--muted)">HOST LOCK KEYS</h3>
      <div class="lockbox" id="lockKeys" style="margin-bottom:14px">(no reports yet)</div>
      <h3 style="font-size:13px;color:var(--muted)">POINTER</h3>
      <div style="text-align:center;margin-bottom:10px">
        <button class="small" id="modePad" onclick="setMouseMode('pad')">Touchpad</button>
        <button class="small" id="modeBall" onclick="setMouseMode('ball')">Trackball</button>
      </div>
      <div class="touchpad" id="pad" style="${mouseMode==="pad"?"":"display:none"}">
        <div class="padlabel">slide to move &middot; tap corners: bottom-left = left click, bottom-right = right click</div>
      </div>
      <div class="trackball" id="ball" style="${mouseMode==="ball"?"":"display:none"}">
        <div class="knob" id="knob"></div>
      </div>
      <div style="display:flex;gap:8px;justify-content:center;margin-top:12px">
        <button class="key" data-btn="left" style="min-width:64px">Left</button>
        <button class="key" data-btn="middle" style="min-width:56px">Mid</button>
        <button class="key" data-btn="right" style="min-width:56px">Right</button>
      </div>
      <div style="text-align:center;margin-top:10px">
        <button class="key" onclick="mScroll(1)">&#9650;</button>
        <span class="muted" style="margin:0 8px">scroll</span>
        <button class="key" onclick="mScroll(-1)">&#9660;</button>
      </div>
    </div>
   </div></div>`;
  document.querySelectorAll("#kbd .key").forEach(b=>{
    b.onclick=()=>api("/api/hid/key",{method:"POST",headers:{"Content-Type":"application/json"},
      body:JSON.stringify({key:b.dataset.key,type:"tap"})});
  });
  document.querySelectorAll("#mods .mod").forEach(b=>{
    b.onclick=()=>{ toggleMod(b.dataset.mod); };
  });
  attachPhysKb();
  setupPad();
  setupBall();
  document.querySelectorAll("[data-btn]").forEach(b=>{
    b.addEventListener("pointerdown",()=>mButton(b.dataset.btn,true));
    b.addEventListener("pointerup",()=>mButton(b.dataset.btn,false));
  });
  refreshLocks(); ctrlTimer=setInterval(refreshLocks,2000);
}
function setMouseMode(m){
  mouseMode=m;
  $("#pad").style.display = m==="pad"?"":"none";
  $("#ball").style.display = m==="ball"?"":"none";
  $("#modePad").style.fontWeight = m==="pad"?"700":"400";
  $("#modeBall").style.fontWeight = m==="ball"?"700":"400";
}
function toggleMod(m){
  heldMods.has(m)?heldMods.delete(m):heldMods.add(m);
  syncAllMods();
}
/* touchpad: delta streaming */
let mQueue={dx:0,dy:0}, mT=null;
function mFlush(){
  mT=null;
  if(mQueue.dx||mQueue.dy)
    api("/api/hid/mouse",{method:"POST",headers:{"Content-Type":"application/json"},
      body:JSON.stringify({dx:mQueue.dx,dy:mQueue.dy})});
  mQueue={dx:0,dy:0};
}
function mMove(dx,dy){
  mQueue.dx+=dx; mQueue.dy+=dy;
  if(!mT) mT=setTimeout(mFlush,60);
}
function mButton(b,down){
  api("/api/hid/mouse",{method:"POST",headers:{"Content-Type":"application/json"},
    body:JSON.stringify({button:b,down})});
}
function mScroll(n){
  api("/api/hid/mouse",{method:"POST",headers:{"Content-Type":"application/json"},
    body:JSON.stringify({scroll:n})});
}
function setupPad(){
  const pad=$("#pad"); let last=null;
  pad.addEventListener("pointermove",e=>{
    e.preventDefault();
    if(last) mMove(e.clientX-last.x, e.clientY-last.y);
    last={x:e.clientX,y:e.clientY};
  });
  pad.addEventListener("pointerleave",()=>last=null);
  pad.addEventListener("pointerdown",e=>{
    const r=pad.getBoundingClientRect();
    // corner tap zones = mouse clicks (laptop touchpad style)
    if(e.clientY > r.bottom-36){
      if(e.clientX < r.left+r.width*0.45) mButton("left",true),setTimeout(()=>mButton("left",false),60);
      else if(e.clientX > r.right-r.width*0.45) mButton("right",true),setTimeout(()=>mButton("right",false),60);
    }
  });
}
/* trackball/joystick: knob follows finger; offset from centre = velocity.
   BUGFIX: the old version read dx/dy ONLY at pointerdown and had no
   pointermove handler, so the knob never moved and velocity never changed. */
let ballInt=null;
function setupBall(){
  const ball=$("#ball"), knob=$("#knob");
  let vel={x:0,y:0};
  const setKnob=(x,y)=>{ knob.style.left=`calc(50% + ${x}px)`; knob.style.top=`calc(50% + ${y}px)`; };
  const clamp=v=>Math.max(-60,Math.min(60,v));
  const stop=()=>{
    vel={x:0,y:0}; setKnob(0,0);
    if(ballInt){clearInterval(ballInt);ballInt=null;}
  };
  ball.addEventListener("pointerdown",e=>{
    e.preventDefault();
    ball.setPointerCapture(e.pointerId);
    if(!ballInt) ballInt=setInterval(()=>{
      if(vel.x||vel.y) mMove(vel.x,vel.y);
    },50);
  });
  ball.addEventListener("pointermove",e=>{
    e.preventDefault();
    if(!ballInt) return;                       // only while dragging
    const r=ball.getBoundingClientRect();
    const dx=clamp(e.clientX-r.left-r.width/2);
    const dy=clamp(e.clientY-r.top-r.height/2);
    vel={x:Math.round(dx/8), y:Math.round(dy/8)};
    setKnob(dx,dy);
  });
  ball.addEventListener("pointerup",stop);
  ball.addEventListener("pointercancel",stop);
}
async function refreshLocks(){
  const el=$("#lockKeys"); if(!el)return;
  try{ const s=await api("/api/status");
    const lk=s.lockKeys||"";
    el.innerHTML=["CAPS","NUM","SCROLL"].map(k=>
      `<span class="led ${lk.includes(k)?"on":""}"></span>${k}`).join(" &nbsp; ");
  }catch(e){}
}

/* ============================ DEAUTH VIEW ============================= */
let deauthTimer=null;
function deauthView(){
  clearInterval(deauthTimer);
  view.innerHTML=`<div class="panel"><h2>${icon("wifi")} Deauth + Handshake Capture</h2>
   <p class="err">Disruptive attack. Device goes OFFLINE while running (channel conflict) and returns when done. BOOT button aborts. Authorized networks only!</p>
   <label>Target SSID<input id="deauthSsid" placeholder="Network to attack"></label>
   <div style="display:flex;gap:8px;flex-wrap:wrap">
     <label style="flex:1;min-width:140px">Duration (s, 5-300)<input id="deauthSecs" type="number" value="30" min="5" max="300"></label>
     <label style="flex:1;min-width:180px">Method<select id="deauthMethod">
       <option value="0">Deauth (classic, both directions)</option>
       <option value="1">Disassociation</option>
       <option value="2">Authentication flood</option>
       <option value="3">EAPOL-Logoff</option>
       <option value="4">Beacon spam (spoof target)</option>
     </select></label>
   </div>
   <button class="danger" id="deauthBtn" onclick="doDeauth()">Start Deauth + Capture</button>
   <button class="small" id="deauthStopBtn" style="display:none" onclick="api('/api/deauth/stop',{method:'POST'})">Stop</button>
   <div style="display:flex;gap:20px;margin-top:12px;flex-wrap:wrap">
     <div>Deauths: <b id="dDeauths">0</b></div>
     <div>Stations: <b id="dStations">0</b></div>
     <div>EAPOL: <b id="dEapol">0</b></div>
   </div></div>
  <div class="panel"><h2>PCAP Capture (full traffic)</h2>
   <div style="display:flex;gap:8px;align-items:center;flex-wrap:wrap">
     <input id="pcapName" placeholder="cap" style="max-width:140px">
     <select id="pcapChan" style="width:auto">${Array.from({length:13},(_,i)=>`<option value="${i+1}">Ch ${i+1}</option>`).join("")}</select>
     <input id="pcapSecs" type="number" value="30" min="5" max="600" style="max-width:90px">s
     <button class="danger" id="pcapBtn" onclick="doPcap()">Capture</button>
   </div>
   <p class="muted" style="font-size:12px;margin:6px 0 10px">Captures ALL packets on the chosen channel to SD. Device offline while running.</p>
   <h3 style="font-size:13px;color:var(--muted)">CAPTURED FILES</h3>
   <table id="pcapTable"></table></div>`;
  pollDeauth(); deauthTimer=setInterval(pollDeauth,2000); refreshPcapList();
}
async function pollDeauth(){
  try{
    const s=await api("/api/deauth/status");
    const btn=$("#deauthBtn"); if(!btn) return;
    btn.style.display=s.attacking?"none":"";
    const sb=$("#deauthStopBtn"); if(sb) sb.style.display=s.attacking?"":"none";
    $("#dDeauths").textContent=s.deauths+(s.drops?" ("+s.drops+" dropped)":"");
    $("#dStas").textContent=s.stations; $("#dEapol").textContent=s.eapol;
  }catch(e){}
}
async function doDeauth(){
  const ssid=$("#deauthSsid").value.trim(); if(!ssid)return toast("Enter target SSID","err");
  if(!(await confirmModal("Start deauth attack on '"+ssid+"'? Device goes offline until it completes.")))return;
  const secs=+($("#deauthSecs").value||30);
  await jpost("/api/deauth/start",{ssid,seconds:secs,method:+$("#deauthMethod").value});
  toast("Attack started - device going offline","err");
}
async function refreshPcapList(){
  try{
    const list=await api("/api/pcap/list");
    const t=$("#pcapTable"); if(!t)return;
    t.innerHTML="<tr><th>File</th><th>Size</th><th></th></tr>"+
      list.map(f=>`<tr><td>${esc(f.name)}</td><td class="muted">${(f.size/1024).toFixed(1)} KB</td>
        <td><a href="/api/file?path=${encodeURIComponent("/pcap/"+f.name)}">Download</a></td></tr>`).join("")
      || `<tr><td colspan="3" class="muted">No captures yet</td></tr>`;
  }catch(e){}
}
async function doPcap(){
  const name=$("#pcapName").value.trim()||"cap";
  if(!(await confirmModal("Start full-traffic capture? Device goes offline while running.")))return;
  await jpost("/api/pcap/start",{name, channel:+$("#pcapChan").value, seconds:+$("#pcapSecs").value});
  toast("Capture started","err");
}

/* ============================ RECON VIEW ============================= */
const TOP_PORTS = [80,443,22,445,3389,8080,8000,8443,21,23,25,53,110,143,993,995,1433,3306,5432,5900,6379,27017,9100,161,1900];

/* ============================= WIFI SCAN VIEW ============================ */
// Combined WiFi Tools: scanner + live analyzer + host recon.
let scanTimer=null, anTimer=null, anOn=false;
function wifiscanView(){
  clearInterval(scanTimer); clearInterval(anTimer);
  view.innerHTML=`<div class="panel"><h2>${icon("wifi")} WiFi Scanner</h2>
   <p class="muted">Recon for IF_SSID targeting and CONNECT_AP. Uses AP+STA mode so your management AP stays up. Scan takes ~3 seconds.</p>
   <button class="primary" onclick="doScan()">Scan now</button>
   <span class="muted" style="margin-left:10px;font-size:12px" id="scanInfo"></span>
   <table id="scanTable" style="margin-top:12px"></table></div>
  <div class="panel"><h2>${icon("wifi")} Live Packet Analyzer</h2>
   <p class="muted">Channel-hopping live feed with frame + AP details. Device goes OFFLINE while analyzing (single radio); AP returns automatically (max 2 min, or Stop).</p>
   <button class="primary" id="anBtn" onclick="toggleAnalyzer()">Start Analyzer</button>
   <div id="liveStats" style="margin-top:12px">
     <div style="display:flex;gap:20px;flex-wrap:wrap;margin-bottom:8px">
       <div>Total: <b id="lvTotal">0</b></div>
       <div>Mgmt: <b id="lvMgmt">0</b></div>
       <div>Data: <b id="lvData">0</b></div>
       <div>Ctrl: <b id="lvCtrl">0</b></div>
       <div>Channel: <b id="lvCh">-</b></div>
     </div>
     <div class="muted" style="font-size:12px;margin-bottom:4px">Last frame:
       <span class="mono" id="lvLast">-</span></div>
     <table id="liveAps"></table>
   </div></div>
  <div class="panel"><h2>${icon("gauge")} Host Reconnaissance</h2>
   <p class="muted">Requires the device to be joined to the target network (script: CONNECT_AP). ARP sweep finds live hosts; port scan probes one host.</p>
   <button class="primary" id="arpBtn" onclick="doArpSweep()">ARP Sweep (find hosts)</button>
   <table id="hostTable" style="margin-top:12px"></table>
   <div style="display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin-top:12px">
     <input id="psIp" placeholder="192.168.x.x" style="max-width:180px">
     <input id="psPorts" placeholder="ports: empty=top25, or 22,80,443" style="max-width:220px">
     <button class="small primary" id="psBtn" onclick="doPortScan()">Scan ports</button>
   </div>
   <div id="psResult" style="margin-top:10px"></div></div>`;
  doScan();
  pollLive();
}
async function pollLive(){
  try{ const s=await api("/api/analyzer/live");
    $("#lvTotal").textContent=s.total; $("#lvMgmt").textContent=s.mgmt;
    $("#lvData").textContent=s.data; $("#lvCtrl").textContent=s.ctrl;
    $("#lvCh").textContent=s.channel||"-";
    $("#lvLast").textContent = s.last
      ? `${s.last.type}/${s.last.subtype} ${esc(s.last.src)} -> ${esc(s.last.dst)} ${s.last.len}B ${s.last.rssi}dBm ch${s.last.channel}`
      : "-";
    $("#liveAps").innerHTML="<tr><th>SSID</th><th>BSSID</th><th>Ch</th><th>Security</th><th>Signal</th></tr>"+
      s.aps.map(x=>`<tr><td>${esc(x.ssid)}</td><td class="mono">${esc(x.bssid)}</td>
        <td>${x.channel}</td><td>${x.secure?"<span class='badge run'>Secured</span>":"<span class='badge sb'>Open</span>"}</td>
        <td>${x.rssi} dBm</td></tr>`).join("")
      || `<tr><td colspan="5" class="muted">No APs recorded yet</td></tr>`;
  }catch(e){}
}
async function toggleAnalyzer(){
  const btn=$("#anBtn");
  if(anOn){
    await api("/api/analyzer/stop",{method:"POST"});
    anOn=false; btn.textContent="Start Analyzer";
    clearInterval(anTimer); anTimer=null;
    setTimeout(pollLive, 2500);
  } else {
    if(!(await confirmModal("Start live packet analyzer?\nThe device goes offline until analysis completes.")))return;
    await api("/api/analyzer/start",{method:"POST"});
    anOn=true; btn.textContent="Stop Analyzer";
    pollLive();
    anTimer=setInterval(pollLive,1000);
  }
}
async function doScan(){
  $("#scanInfo").textContent="scanning...";
  $("#scanTable").innerHTML="";
  try{
    const list=await api("/api/wifiscan");
    list.sort((a,b)=>b.rssi-a.rssi);
    $("#scanInfo").textContent=list.length+" network(s)";
    $("#scanTable").innerHTML="<tr><th>SSID</th><th>BSSID</th><th>Ch</th><th>Security</th><th>Signal</th><th></th></tr>"+
      list.map(n=>{
        const bars=n.rssi>-55?4:n.rssi>-67?3:n.rssi>-75?2:1;
        const sec=n.hidden?"hidden":n.secure?"Secured":"Open";
        const acts=`<a href="#" onclick="sendToDeauth('${esc(n.ssid)}');return false">Deauth</a> ·
          <a href="#" onclick="sendToEvil('${esc(n.ssid)}');return false">EvilAP</a>`;
        return `<tr><td>${esc(n.ssid)}</td>
          <td class="mono">${n.bssid||"-"}</td>
          <td>${n.ch}</td>
          <td>${n.secure?"<span class='badge run'>Secured</span>":"<span class='badge sb'>Open</span>"}</td>
          <td>${"&#9679;".repeat(bars)}${"&#9675;".repeat(4-bars)} <span class="muted">${n.rssi} dBm</span></td>
          <td class="f-actions">${acts}</td></tr>`;
      }).join("") || `<tr><td colspan="6" class="muted">No networks found</td></tr>`;
  }catch(e){ $("#scanInfo").textContent="scan failed"; }
}
function sendToDeauth(ssid){
  location.hash="#deauth";
  setTimeout(()=>{ const el=$("#deauthSsid"); if(el){ el.value=ssid; toast("Target loaded: "+ssid); } }, 60);
}
function sendToEvil(ssid){
  location.hash="#evilap";
  setTimeout(()=>{ const el=$("#evilSsid"); if(el){ el.value=ssid; toast("EvilAP SSID loaded: "+ssid); } }, 60);
}
async function doArpSweep(){
  const btn=$("#arpBtn"), tbl=$("#hostTable");
  btn.disabled=true; btn.textContent="Sweeping...";
  try{
    const r=await jpost("/api/recon/arp",{});
    if(!r.ok){ toast(r.error||"sweep failed","err"); btn.disabled=false; btn.textContent="ARP Sweep (find hosts)"; return; }
    // poll until the background sweep completes
    while(true){
      await new Promise(r=>setTimeout(r,1500));
      const st=await api("/api/recon/arp");
      btn.textContent=`Sweeping ${st.progress}%...`;
      if(!st.scanning){
        tbl.innerHTML=st.hosts.length
          ? "<tr><th>IP</th><th>MAC</th></tr>"+st.hosts.map(h=>`<tr><td class="mono">${esc(h.ip)}</td><td class="mono">${esc(h.mac)}</td></tr>`).join("")
          : `<tr><td colspan="2" class="muted">No live hosts found</td></tr>`;
        toast(st.hosts.length+" host(s) found");
        break;
      }
    }
  }catch(e){ toast("Sweep failed","err"); }
  btn.disabled=false; btn.textContent="ARP Sweep (find hosts)";
}

async function doPortScan(){
  const ip=$("#psIp").value.trim(); if(!ip)return toast("Enter a host IP","err");
  const plist=$("#psPorts").value.trim();
  $("#psBtn").disabled=true; $("#psBtn").textContent="Scanning...";
  $("#psResult").innerHTML='<span class="muted">scanning (up to ~30s for filtered ports)...</span>';
  try{
    const r=await jpost("/api/recon/ports",{ip, ports: plist||undefined});
    const open=r.open||[];
    $("#psResult").innerHTML=open.length
      ? `<b>Open ports:</b> ${open.map(p=>`<span class="badge run" style="margin:2px">${p}</span>`).join(" ")}`
      : `<span class="muted">No open ports found</span>`;
  }catch(e){ $("#psResult").innerHTML='<span class="err">scan failed</span>'; }
  $("#psBtn").disabled=false; $("#psBtn").textContent="Scan ports";
}

/* ============================= EVILAP VIEW ============================= */
let evilTimer=null, TPLS=["Generic WiFi","Apple","Google"];
function evilapView(){
  clearInterval(evilTimer);
  view.innerHTML=`<div class="panel"><h2>${icon("wifi")} EvilAP / Captive Portal</h2>
   <p class="err">Starting replaces your management AP until stopped. Stop via this page, http://portal-ip/disable, or holding BOOT ~1.5s.</p>
   <label>Portal SSID<input id="evilSsid" placeholder="Free WiFi"></label>
   <label>Template<select id="evilTpl">${TPLS.map(t=>`<option>${t}</option>`).join("")}</select></label>
   <div style="display:flex;gap:8px">
     <button class="danger" id="evilStartBtn" onclick="evilStart()">Start EvilAP</button>
     <button class="small" id="evilStopBtn" style="display:none" onclick="api('/api/evilap/stop',{method:'POST'})">Stop</button>
   </div></div>
  <div class="panel"><h2>Karma Attack (probe lure)</h2>
   <p class="muted">Sniffs for devices asking "is my network here?" (probe requests) and lists the names they want. Device goes OFFLINE while probing; the AP returns when you stop or spawn the portal.</p>
   <div style="display:flex;gap:8px;margin-bottom:10px">
     <button class="primary" id="karmaBtn" onclick="karmaToggle()">Start Probe Sniffing</button>
     <span class="muted" id="karmaInfo" style="font-size:12px;align-self:center"></span>
   </div>
   <table id="karmaTable"></table></div>
  <div class="panel"><h2>Capture Statistics</h2><table>
   <tr><td>Portal hits</td><td id="eHits">-</td></tr>
   <tr><td>Credentials captured</td><td id="eCaps">-</td></tr></table>
   <div style="display:flex;gap:8px;margin-top:10px">
     <button class="small primary" onclick="showCreds()">View captured logins</button>
     <button class="small danger" onclick="clearCreds()">Clear captured logins</button>
   </div>
   <pre id="credsBox" style="display:none;margin-top:10px;background:var(--code-bg);padding:10px;border-radius:8px;max-height:240px;overflow:auto" class="mono"></pre></div>
  <div class="panel"><h2>Custom Portal Page</h2>
   <p class="muted">Stored encrypted as /portal.html.enc on the SD card. Overrides any template.</p>
   <textarea id="evilHtml" rows="11" class="mono" placeholder="<html>...custom login page..."></textarea>
   <div class="row-end">
     <button class="small" onclick="loadEvilHtml()">Load current</button>
     <button class="small primary" onclick="saveEvilHtml()">Save page</button>
     <button class="small danger" onclick="clearEvilHtml()">Remove custom page</button>
   </div></div>`;
  refreshEvil(); refreshKarma(); evilTimer=setInterval(()=>{ refreshEvil(); refreshKarma(); },2000);
}
async function karmaToggle(){
  if(karmaOn){
    await api("/api/karma/stop",{method:"POST"}).catch(()=>{});
    karmaOn=false; toast("Karma probing stopped"); refreshKarma();
  } else {
    await jpost("/api/karma/start",{});
    karmaOn=true; toast("Karma probing - watching for probe requests"); refreshKarma();
  }
}
async function refreshKarma(){
  const btn=$("#karmaBtn"); if(!btn)return;
  try{
    const probes=await api("/api/karma/probes");
    // infer state: probes API returns list; track button label locally too
    btn.textContent = karmaOn ? "Stop Probe Sniffing" : "Start Probe Sniffing";
    $("#karmaInfo").textContent = karmaOn ? `${probes.length} SSID(s) probed` : "";
    $("#karmaTable").innerHTML = probes.length
      ? "<tr><th>Probed SSID</th><th>Requests</th><th></th></tr>" +
        probes.sort((x,y)=>y.count-x.count).map(p=>
          `<tr><td>${esc(p.ssid)}</td><td>${p.count}</td>
           <td><button class="small danger" onclick="karmaSpawn('${esc(p.ssid)}')">Spawn portal</button></td></tr>`).join("")
      : (karmaOn ? `<tr><td colspan="3" class="muted">listening for probe requests...</td></tr>` : "");
  }catch(e){}
}
let karmaOn=false;
async function karmaSpawn(ssid){
  if(!(await confirmModal("Spawn portal as '"+ssid+"'? Devices probing for it will connect.")))return;
  await jpost("/api/karma/spawn",{ssid});
  karmaOn=false;
  toast("Karma portal running as "+ssid,"err");
  refreshEvil(); refreshKarma();
}
async function refreshEvil(){
  try{ const s=await api("/api/evilap/status");
    $("#eHits").textContent=s.hits; $("#eCaps").textContent=s.captures;
    $("#evilStartBtn").style.display=s.running?"none":"";
    $("#evilStopBtn").style.display=s.running?"":"none";
  }catch(e){}
}
async function evilStart(){
  const ssid=$("#evilSsid").value.trim(); if(!ssid)return toast("Enter an SSID","err");
  if(!(await confirmModal("Start EvilAP '"+ssid+"'?\nYour management AP will be replaced until you stop it.")))return;
  await jpost("/api/evilap/start",{ssid,template:$("#evilTpl").value});
  toast("EvilAP started"); refreshEvil();
}
async function loadEvilHtml(){
  const t=await fetch("/api/evilap/html").then(r=>r.text());
  $("#evilHtml").value=t.replace(/\r\n?/g,"\n"); toast("Loaded custom page");
}
async function saveEvilHtml(){
  await jpost("/api/evilap/html",{content:$("#evilHtml").value});
  toast("Custom portal page saved");
}
async function clearEvilHtml(){
  if(!(await confirmModal("Remove custom page (fall back to template)?")))return;
  await jpost("/api/evilap/html",{content:""});
  $("#evilHtml").value=""; toast("Custom page removed");
}
async function showCreds(){
  const t=await fetch("/api/evilap/creds").then(r=>r.text());
  const box=$("#credsBox");
  box.style.display="block";
  box.textContent=t.trim()||"(nothing captured yet)";
}
async function clearCreds(){
  if(!(await confirmModal("Delete all captured credentials?")))return;
  await api("/api/file?path="+encodeURIComponent("/logs/creds.enc"),{method:"DELETE"});
  showCreds(); toast("Captured credentials cleared");
}

/* ============================ REFERENCE VIEW ============================= */
const REF_GROUPS=[
["Core DuckyScript",[
 ["DELAY <ms>","Pause for the given milliseconds (max 60000 per line). Essential before and after GUI commands so the host can react.","DELAY 1000\nGUI r\nDELAY 500\nSTRING notepad\nENTER"],
 ["DEFAULTDELAY <ms>","A pause inserted automatically after every command line. Set it once near the top of a script instead of sprinkling DELAYs everywhere.","DEFAULTDELAY 200\nGUI r\nSTRING calc\nENTER"],
 ["STRING <text>","Types text exactly as written (5 ms/char pacing). Value commands like GET_IP or RANDOM_CHAR 12 are evaluated and substituted when used as whole words.","STRING Hello world\nSTRING password: RANDOM_CHAR 12"],
 ["STRINGLN <text>","Types text, then presses Enter.","STRINGLN echo done"],
 ["Modifier combos","Hold modifiers and tap keys: GUI, CTRL, ALT, SHIFT, ALTGR. Combine in one line: `CTRL-SHIFT ESC` opens Task Manager. Also works alone: `ENTER`, `F5`.","GUI r\nCTRL-SHIFT ESC\nALT F4"],
 ["Special keys","ENTER SPACE TAB ESC ESCAPE BACKSPACE DELETE DEL HOME END INSERT PAGEUP PAGEDOWN CAPSLOCK APP UP DOWN LEFT RIGHT (ARROW variants too).","ENTER\nTAB\nBACKSPACE"],
 ["REPEAT <n>","Re-executes the previous command line n times. The line being repeated is the last non-REPEAT line.","STRINGLN spam\nREPEAT 5"],
 ["REM / REM_BLOCK","Comments. REM skips one line; REM_BLOCK_START ... REM_BLOCK_END skips a whole block.","REM this line is ignored\nREM_BLOCK_START\nNothing here runs\nREM_BLOCK_END"],
]],
["Logic & Conditions",[
 ["RUN_SCRIPT <name>","Execute another saved script inline (max depth 3). The outer script pauses, the sub-script runs to completion, then this script resumes. Great for modular payloads and shared cleanup routines.","RUN_SCRIPT hello_notepad.ds\nDELAY 1000\nRUN_SCRIPT light_show.ds\nSCREEN_TEXT Chain done"],
 ["GOTO <label>","Unconditional jump to a LABEL - forward or backward. A jump budget of 256 per run guards against infinite loops, so backward loops end with a budget-exceeded error: prefer forward-jump patterns (jump past a block you want to skip).","IF_SSID TargetCorp\n  GOTO found\nEND_IF\nLED_ON #FF0000\nGOTO done\nLABEL found\nLED_BLINK 3 #00FF00\nLABEL done"],
 ["LABEL <name>","Named marker targeted by GOTO and ON_ERROR JUMP. Lines with LABEL are no-ops during execution.","LABEL cleanup\nLED_OFF\nSCREEN_CLR"],
 ["IF / ELSE_IF / ELSE / END_IF","The general conditional. Conditions compare VALUE COMMANDS (see below) against literals with = or !=, or use bare truthiness. Blocks nest, and ELSE_IF is evaluated lazily top-to-bottom.","IF GET_IP = 192.168.0.1\n  STRING we are on the home network\nELSE_IF WIFI_CONNECTED != false\n  STRING on some other network\nELSE\n  STRING offline\nEND_IF"],
 ["IF_OS <name>","Runs the block only if the last DETECT_OS result matches: windows, linux, macos, ios, android, chromeos or unknown. Requires DETECT_OS to have run (device auto-detect can be enabled in Settings).","DETECT_OS\nIF_OS windows\n  GUI r\nELSE_IF macos\n  GUI SPACE\nEND_IF"],
 ["IF_SSID <name>","True if a WiFi access point with that SSID is currently visible. Scans for ~2 seconds.","IF_SSID HomeNetwork\n  CONNECT_AP HomeNetwork mypassword\nEND_IF"],
 ["IF_WIFI","True when the device is connected to a network as a client (after a successful CONNECT_AP).","CONNECT_AP Office ap-password\nIF_WIFI\n  STRING connected\nELSE\n  STRING failed\nEND_IF"],
 ["ELSE_IF <value>","Alternative branch that INHERITS the parent condition type: inside IF_OS it compares OS names, inside IF_SSID it checks another SSID.","IF_SSID CorpWiFi\n  CONNECT_AP CorpWiFi pw1\nELSE_IF HomeWiFi\n  CONNECT_AP HomeWiFi pw2\nEND_IF"],
 ["Value commands","Commands that produce a value usable in STRING payloads or IF conditions: GET_IP, DETECT_OS, WIFI_CONNECTED, RANDOM_NUM <min> <max>, RANDOM_CHAR <len>.","STRING IP is GET_IP\nIF RANDOM_NUM 1 10 = 7\n  STRING lucky\nEND_IF"],
 ["VAR <name> <value> / $name","Store a script variable and reference it anywhere with $name. Values are evaluated when VAR runs, so they can contain value commands. Variables are per-run (cleared at script start).","VAR target $notepad\nVAR user RANDOM_CHAR 8\nSTRINGLN run as $target\nSTRING pass: $user"],
]],
["Device Hardware",[
 ["LED_ON #RRGGBB","Light the status LED with a hex color.","LED_ON #FF00AA"],
 ["LED_OFF","Turn the LED off.","LED_OFF"],
 ["LED_BLINK <times> #RRGGBB","Blink n times, 250 ms on/off. Defaults: 5x red.","LED_BLINK 3 #00FF00"],
 ["SCREEN_ON / SCREEN_OFF","Backlight on/off.","SCREEN_ON\nDELAY 2000\nSCREEN_OFF"],
 ["SCREEN_TEXT <text> [#RRGGBB]","Show text on the built-in screen, optional hex color. Wrap text containing spaces in quotes to pass it as a single argument.","SCREEN_TEXT \"Hello World\" #00FF00"],
 ["SCREEN_IMG <path>","Display a PNG, JPG, or animated GIF on the built-in ST7735 screen (auto-scaled & centered for current rotation). Supports SD paths like /media/logo.png or LittleFS lfs:/media/logo.png.","SCREEN_IMG \"/media/my logo.png\""],
 ["SCREEN_ROTATE <0|1|2|3|FLIP>","Rotate the built-in screen (0=Portrait 0°, 1=Landscape 90°, 2=Portrait 180°, 3=Landscape 270°). Use FLIP to rotate 180° when plugged into the opposite USB side. Persists in NVS.","SCREEN_ROTATE FLIP"],
 ["SCREEN_CLR","Clear the display and stop any active GIF animation.","SCREEN_CLR"],
 ["WAIT_BUTTON [secs] [CONTINUE|STOP]","Wait for the BOOT button. If timeout expires: CONTINUE (default) keeps running, STOP aborts the script.","WAIT_BUTTON 60 STOP\nSTRING nobody pressed the button in 60s"],
]],
["Input & Randomness",[
 ["HUMAN_TYPE <text>","Types at ~40 wpm with random jitter - defeats keystroke-timing analysis and looks natural on screen.","HUMAN_TYPE this looks like a human typed it"],
 ["RANDOM_NUM <min> <max>","Types a random number in range.","STRING PIN: RANDOM_NUM 1000 9999"],
 ["RANDOM_CHAR <len>","Types len random alphanumeric characters.","STRING password: RANDOM_CHAR 16"],
 ["JIGGLE_MOUSE <secs>","Move the mouse 1px every half second so the host never sleeps. Subtle by design.","JIGGLE_MOUSE 300"],
]],
["Network & System",[
 ["GET_IP","Types the device IP (station IP if connected, else the AP IP). As a value command it can be compared in IF blocks.","IF GET_IP = 192.168.0.42\n  STRING home network\nEND_IF"],
 ["CONNECT_AP <ssid> [password]","Join a WiFi network as a client while keeping the config AP alive. Logs the result.","CONNECT_AP MyNetwork s3cret"],
 ["DISCON_AP [erase]","Drop the station (client) WiFi link; the config AP stays up. Add 'erase' to also wipe the saved station credentials from NVS. Logs the result.","DISCON_AP"],
 ["WIFI_CONNECTED","Value command: true/false depending on station state.","IF WIFI_CONNECTED = true\n  STRING online\nEND_IF"],
 ["DETECT_OS","Fingerprint the host OS via the keyboard-LED side channel (~10 s, toggles your lock keys and restores them). Result is cached until unplug and shown on Status.","DETECT_OS\nIF_OS windows\n  GUI r\nEND_IF"],
 ["RESET_FIRM","Factory-reset all settings and reboot. DESTRUCTIVE.","RESET_FIRM"],
 ["HOLD_KEY <key> [ms]","Press and HOLD a key - either for ms milliseconds, or across following lines until RELEASE_KEY. Lets you do things combos can't: hold Windows while the mouse drags, sticky shift, etc.","HOLD_KEY GUI\nDELAY 500\nMOUSE_CLICK left\nRELEASE_KEY GUI"],
 ["RELEASE_KEY <key>","Release a key held by HOLD_KEY. Safety: releases ALL held keys so nothing sticks.","RELEASE_KEY SHIFT"],
 ["MOUSE_CLICK <left|right|middle|double>","Deliberate mouse click (JIGGLE_MOUSE only wiggles). Double does a proper double-click with the OS timing window.","MOUSE_CLICK double"],
 ["MOUSE_MOVE_SMOOTH <x> <y> [ms]","Glide the mouse x,y pixels over ms using smoothstep easing - looks human on screen recordings. Relative to current position.","MOUSE_MOVE_SMOOTH 300 0 800\nMOUSE_CLICK left"],
 ["SCREEN_STATS","Render live system info on the display: firmware, CPU, free RAM, current IP and running script name. Turns the screen into a status panel during long payloads.","SCREEN_STATS"],
 ["ON_ERROR <CONTINUE|STOP|JUMP <label>>","Set what happens when a command fails (e.g. unknown command). CONTINUE (default) keeps going, STOP aborts, JUMP jumps to a LABEL. Pairs with IF_OS guards before destructive steps.","ON_ERROR STOP\nIF_OS windows\n  STRING windows only\nEND_IF\nLABEL cleanup\nLOG done"],
 ["DISABLE_CAPS","Checks the host's caps lock state (via LED reports) and turns it off if on. Use before payloads that type mixed-case strings.","DISABLE_CAPS\nSTRINGLN all lowercase guaranteed"],
 ["TRIGGER_KEY <caps|num|scroll> <timeoutMs> <RUN|SKIP>","Waits for the HUMAN to press that lock key. RUN: continue only if pressed within timeout, otherwise abort. SKIP: abort the rest of the script if pressed (cooldown escape).","TRIGGER_KEY scroll 30000 RUN\nSTRING user pressed scroll lock in time\n# ... rest runs only after the press"],
 ["SELF_DESTRUCT","Wipes EVERYTHING including firmware. Recovery only by re-flash. Absolute last resort.","SELF_DESTRUCT"],
 ["LOG <message>","Write a message to the encrypted device log (Status page).","LOG payload finished cleanly"],
 ["USB_STORAGE <enable|disable>","Expose the SD card as a USB drive alongside HID so scripts can move files. Re-enumerates USB on change.","USB_STORAGE enable\nDELAY 3000"],
 ["USB_SPOOF <vid> <pid> [mfr [product]]","Set the USB identity (hex VID/PID + optional strings), e.g. look like a generic office keyboard. Persisted - applies at NEXT boot (descriptors are read once at enumeration). Pairs with REBOOT to apply immediately.","USB_SPOOF 046D C31C Logitech Keyboard"],
 ["REBOOT","Clean device restart. Use after USB_SPOOF to apply the new identity, or to recover from a weird state.","USB_SPOOF 1234 5678 Fake Keyboard\nDELAY 500\nREBOOT"],
 ["BRUTEFORCE_PIN <len> [delayMs]","Types every numeric code of the given length (0000, 0001, ...), pressing Enter after each and backspacing for the next. Default 500 ms between attempts. Stop anytime via the web UI.","BRUTEFORCE_PIN 4 300"],
 ["BRUTEFORCE_LOGIN <file>","Types user/password pairs from a file on the SD card (lines like user:pass or user,pass). Tab between fields, Enter to submit, 800 ms pace.","BRUTEFORCE_LOGIN /creds.txt"],
 ["TUNNEL ON|OFF","Enable or disable external relay access (Settings > External Access).","TUNNEL ON"],
 ["DEAUTH <ssid> [seconds] [method]","Deauth attack against an AP by SSID: scans for it, captures stations via promiscuous sniffing, sends deauth frames, captures EAPOL handshakes to /pcap/. Methods: 0=deauth, 1=disassoc, 2=auth flood, 3=EAPOL-Logoff, 4=beacon spam. Runs once for the given time then restores normal WiFi. Device OFFLINE during. BOOT aborts. AUTHORIZED NETWORKS ONLY.","DEAUTH TargetNetwork 30 0"],
 ["SSID_SPAM <seconds> [name1,name2,...]","Beacon flood: broadcasts fake AP beacons (up to 16 networks, sweeping channels 1-13 so scanners everywhere see them). No names = 16 random networks. Blocks the script; device OFFLINE during. AUTHORIZED USE ONLY.","SSID_SPAM 60 CoffeeShop,Airport_Free_WiFi,Hotel_Guest"],
 ["PCAP_CAPTURE <seconds> [channel]","Promiscuous full-traffic WiFi capture to /pcap/*.pcap on SD (openable in Wireshark). Blocks the script while running. Captures containing WPA handshakes are auto-converted to hashcat 22000 format (.22000 next to the .pcap).","PCAP_CAPTURE 60 6"],
 ["Quoted Arguments (\"...\" / '...')","Multi-argument commands (CONNECT_AP, DEAUTH, USB_SPOOF, SCREEN_TEXT, SCREEN_IMG, VAR, IF_SSID, SSID_SPAM, BRUTEFORCE_LOGIN, etc.) recognize double and single quotes so strings with spaces count as 1 argument and are passed as-is.","CONNECT_AP \"My Home WiFi\" 'my pass 123'\nUSB_SPOOF 046D C31C \"Logitech Inc\" \"USB Keyboard\""],
]],
["IR Remote (T-Dongle S3 Plus)",[
 ["IR_TV <brand> <button>","Send a built-in TV remote command via the GPIO7 IR LED. Brands: samsung, lg, sony, panasonic, philips, tcl, hisense, toshiba, vizio, sharp. Buttons: power, mute, vol_up, vol_down, ch_up, ch_down, source, menu, up, down, left, right, ok, back, home, info, exit, 0..9.","IR_TV samsung power\nDELAY 1000\nIR_TV samsung mute"],
 ["IR_SEND <protocol> <hex> [bits] [repeat]","Send a custom IR code. Protocols: NEC, SAMSUNG, SONY, LG, RC5, RC6, PANASONIC, JVC, SHARP.","IR_SEND SAMSUNG 0xE0E040BF 32 0"],
 ["IR_RAW <kHz> <us1,us2,...>","Transmit a raw IR mark/space timing array in microseconds at the specified carrier frequency (typically 38 kHz).","IR_RAW 38 9000,4500,560,560,560,1690"],
 ["IR_TVBGONE [START|STOP]","Cycle through 24 universal TV power-off codes across major brands (Samsung, LG, Sony, Panasonic, Philips, TCL, Hisense, Toshiba, Vizio, Sharp, JVC, etc.).","IR_TVBGONE START"],
]],
["Bluetooth Dongle (BLE → USB HID)",[
 ["BLE_SCAN [seconds] [all]","Scan for nearby BLE HID peripherals (default 4 seconds, 2..10). Pass 'all' to also include non-HID BLE devices. Blocks until scan finishes.","BLE_SCAN 4"],
 ["BLE_CONNECT <mac_or_name> [type]","Connect & pair to a saved or scanned BLE device by MAC address or name, and forward its input to USB HID. Optional type: auto, keyboard, mouse, gamepad.","BLE_SCAN 4\nBLE_CONNECT \"Xbox Wireless Controller\" gamepad"],
 ["BLE_DISCONNECT [mac_or_name]","Disconnect a connected BLE device by MAC or name, or disconnect all BLE devices if no argument is given.","BLE_DISCONNECT"],
 ["BLE_FORGET <mac_or_name>","Disconnect, unpair, and remove a saved BLE device from SD/LittleFS.","BLE_FORGET \"My BLE Mouse\""],
 ["BLE_TYPE <mac_or_name> <type>","Override a BLE device's USB HID pass-through type (auto, keyboard, mouse, gamepad).","BLE_TYPE AA:BB:CC:DD:EE:FF keyboard"],
 ["BLE_AUTO <ON|OFF>","Enable or disable automatic reconnection to saved BLE devices.","BLE_AUTO ON"],
 ["IF_BLE [mac_or_name]","True if any BLE device is connected (no argument) or if the specified MAC/name is currently connected. Also supports value command BLE_CONNECTED (count of connected devices).","IF_BLE \"Xbox Wireless Controller\"\n  SCREEN_TEXT \"Controller Ready 🎮\"\nEND_IF"],
]],
];

function refView(){
  let html = `<div class="panel"><h2>${icon("book")} DuckyScript Reference</h2>
   <p class="muted">Click any command to expand its explanation and example. Samples that can be loaded straight into the editor are at the bottom.</p>`;
  for(const [group, cmds] of REF_GROUPS){
    html += `<div class="refgroup">${group}</div>`;
    for(const [cmd,desc,ex] of cmds){
      html += `<details class="refitem"><summary><span class="mono" style="color:var(--accent2)">${esc(cmd)}</span></summary>
        <div class="refbody"><p>${esc(desc)}</p>
        ${ex?`<pre class="example">${esc(ex)}</pre>`:""}</div></details>`;
    }
  }
  html += `</div><div class="panel"><h2>${icon("script")} Sample Programs</h2>
   <p class="muted">One click loads them into the Script Studio.</p><div id="samples"></div></div>`;
  view.innerHTML = html;
  const box=$("#samples");
  for(const [title,desc,code] of SAMPLES){
    const d=document.createElement("details");
    d.className="refitem";
    d.innerHTML=`<summary><span style="color:var(--accent2)">${esc(title)}</span>
      <span class="muted" style="font-weight:400;font-size:12px">&nbsp;${esc(desc)}</span></summary>
      <div class="refbody"><pre class="example">${esc(code)}</pre>
      <button class="small" onclick="loadSample('${esc(title)}')">Load into editor</button></div>`;
    box.appendChild(d);
  }
}
function loadSample(title){
  const s = SAMPLES.find(x=>x[0]===title); if(!s) return;
  location.hash = "#tools";
  setTimeout(()=>{
    CODE().value = s[2].replace(/\r\n?/g,"\n");
    $("#scriptName").value = title.toLowerCase().replace(/[^a-z0-9]+/g,"_")+".ds";
    curScript=""; highlight(); syncScroll();
    toast("Sample loaded: "+title);
  }, 60);
}

/* ============================ STATUS VIEW ============================= */
let statusTimer=null;
function statusView(){
  view.innerHTML=`<div id="safeWarn"></div>
  <div class="panel"><h2>${icon("gauge")} System Status</h2><table id="statT"></table></div>
  <div class="panel"><h2>${icon("file")} Debug Log</h2>
    <button class="small" onclick="refreshLog()">Refresh</button>
    <pre id="logBox" style="max-height:280px;overflow:auto;background:var(--code-bg);padding:10px;border-radius:8px;margin-top:10px" class="mono"></pre></div>
  </div>`;
  refreshStatus(); statusTimer=setInterval(refreshStatus,2000); refreshLog();
}
async function doReboot(){ if(await confirmModal("Reboot device?")) await jpost("/api/reboot",{}); toast("Rebooting..."); }
async function doReset(){ if(await confirmModal("Factory reset ALL settings?")) await jpost("/api/reset",{}); toast("Settings reset"); }
async function doFormat(){ if(await confirmModal("Wipe the SD card? ALL FILES WILL BE LOST!"))
  if(await confirmModal("Are you REALLY sure? This cannot be undone.")) await jpost("/api/format-sd",{}); toast("SD wiped"); }
async function doDestroy(){
  if(!(await confirmModal("SELF DESTRUCT? Wipes ALL settings, web files, SD contents AND the firmware!")))return;
  if(!(await confirmModal("FINAL WARNING: recovery requires a full re-flash. Continue?")))return;
  await fetch("/api/selfdestruct?confirm=DESTROY",{method:"POST"});
  toast("Self destruct executed","err");
}
async function refreshStatus(){
  const s=await api("/api/status");
  handleStatus(s);
  applyStatus(s);
}
function applyStatus(s){
  const up=Math.floor(s.uptime), hh=Math.floor(up/3600), mm=Math.floor(up%3600/60), ss=up%60;
  const st=s.scriptState==="RUNNING"?["run","Running"]:s.scriptState==="FINISHED"?["fin","Finished"]:["sb","Standby"];
  $("#safeWarn").innerHTML = s.safeMode
    ? `<div class="panel" style="border-color:var(--warn)"><h2 style="color:var(--warn)">⚠ Safe Mode Active</h2>
       <p class="muted" style="font-size:13px">The device failed to boot normally 3+ times, so it started with FACTORY DEFAULTS (in RAM only — your saved settings are intact). Fix whatever caused the crashes, then Reboot in the Settings page to restore your configuration.</p></div>`
    : "";
  $("#statT").innerHTML=`
   <tr><td>Firmware</td><td>${esc(s.fwName||"")} <span class="muted">v${esc(s.fw||"")}</span></td></tr>
   <tr><td>Free RAM</td><td>${(s.heap/1024).toFixed(0)} KB${s.psramFree>0?' (+'+(s.psramFree>=1048576?(s.psramFree/1048576).toFixed(1)+' MB':((s.psramFree/1024)|0)+' KB')+')':''} <span class="muted">(min ${(s.heapMin/1024)|0} KB)</span></td></tr>
   <tr><td>CPU</td><td>${s.cpuMhz} MHz</td></tr>
   <tr><td>Uptime</td><td>${hh}h ${mm}m ${ss}s</td></tr>
   <tr><td>SD Free</td><td>${s.sdTotal?((s.sdFree/1048576).toFixed(1)+" / "+(s.sdTotal/1048576).toFixed(1)+" MB"):"not detected"}</td></tr>
   <tr><td>Connection</td><td>${s.usbHost?"Plugged into computer":"Power only"}${s.detectedOS&&s.detectedOS!=="Unknown"?` — <span style="color:var(--accent)">${icon("os",15)}</span> ${esc(s.detectedOS)}`:""}</td></tr>
   <tr><td>WiFi AP</td><td>${s.ip} (${s.wifiClients} client(s))${s.wifiHidden?" · <span class='muted'>hidden</span>":""}</td></tr>
   <tr><td>MCP / AI</td><td>${s.mcpEnabled
     ? `<span class="badge ${s.mcpAiConnected?"run":"sb"}">${s.mcpAiConnected?"AI connected":"enabled, no client"}</span>`
     : "<span class='muted'>disabled</span>"}</td></tr>
   <tr><td>Client Network</td><td>${s.netConnected
     ? `${icon("wifi",15)} Connected to <b>${esc(s.netSsid)}</b> — device IP: <b class="mono">${esc(s.netIp)}</b>`
     : "<span class='muted'>Not connected (AP only)</span>"}</td></tr>
   <tr><td>Script</td><td><span class="badge ${st[0]}">${st[1]}</span> ${esc(s.scriptName)}</td></tr>`;
}
async function refreshLog(){ const b=$("#logBox"); if(b) b.textContent=await api("/api/log"); }

/* =========================== SETTINGS VIEW ============================ */
function settingsView(){
  // No <form> wrapper: the page contains many independent actions (per-card
  // saves), which Chrome flags as "multiple forms should be separate". All
  // saves are explicit button/XHR actions anyway.
  view.innerHTML=`
  <div class="setgrid">
  <div class="setcard"><h3>${icon("wifi")} WiFi Access Point</h3>
    <p class="desc">The management network this device broadcasts for browser access. Applies after reboot.</p>
    <label>SSID<input id="ssid"></label>
    <label>Password<input id="wifiPass" type="password" autocomplete="new-password" onkeydown="if(event.key==='Enter')event.preventDefault()"></label>
    <label>Hostname (device reachable at &lt;hostname&gt;.local on networks it joins)
      <input id="hostname" placeholder="lilystrike"></label>
    <label><input type="checkbox" id="wifiHidden" style="width:auto"> Hidden SSID — won't broadcast; join manually</label>
  </div>
  <div class="setcard"><h3>${icon("wifi")} WiFi Network (LAN) &amp; Hotspot</h3>
    <p class="desc">Join a WiFi network so the Web UI is hosted on your LAN. Once connected to an AP, the hotspot automatically turns off to save DRAM; re-enable it here or double-press BOOT on the Status screen.</p>
    <div id="lanStatus" class="muted" style="font-size:12.5px;margin-bottom:8px">Checking LAN status...</div>
    <div style="display:flex;gap:8px;align-items:center;margin-bottom:10px;flex-wrap:wrap">
      <span id="apStateBadge" class="badge">Hotspot: ...</span>
      <button class="small" id="apToggleBtn" onclick="toggleHotspot()">Toggle Hotspot</button>
    </div>
    <div style="display:flex;gap:8px;align-items:center;margin-bottom:8px;flex-wrap:wrap">
      <button class="small" id="lanScanBtn" onclick="scanLanWifi()">Scan Networks</button>
      <select id="lanScanList" style="flex:1;min-width:160px;display:none" onchange="pickLanWifi()"></select>
    </div>
    <label>Network SSID<input id="lanSsid" placeholder="Select scanned network or type SSID"></label>
    <label>WiFi Password<input id="lanPass" type="password" autocomplete="new-password" placeholder="Leave blank for open network or saved password" onkeydown="if(event.key==='Enter')connectLanWifi()"></label>
    <div style="display:flex;gap:8px;flex-wrap:wrap;margin-top:6px">
      <button class="small primary" id="lanConnBtn" onclick="connectLanWifi()">Connect &amp; Save</button>
      <button class="small danger" id="lanDiscBtn" onclick="disconnectLanWifi(true)">Disconnect &amp; Forget</button>
    </div>
  </div>
  <div class="setcard"><h3>${icon("gauge")} Login Credentials</h3>
    <p class="desc">Web interface login. Leave a box empty to keep the current value.</p>
    <label>Username<input id="user"></label>
    <label>Password<input id="webPass" type="password" autocomplete="new-password" onkeydown="if(event.key==='Enter')event.preventDefault()"></label>
  </div>
  <div class="setcard"><h3>${icon("file")} Encryption Password</h3>
    <p class="desc">Encrypts scripts, logs and captured data on the SD card (AES-256-GCM). Changing it makes previously stored files unreadable.</p>
    <label>Password<input id="encPassword" type="password" autocomplete="new-password" onkeydown="if(event.key==='Enter')event.preventDefault()"></label>
  </div>
  <div class="setcard"><h3>${icon("bolt")} Hardware Defaults</h3>
    <p class="desc">Boot behavior of the screen and LED. Stealth by default: everything off.</p>
    <label><input type="checkbox" id="screenOnBoot" style="width:auto"> Screen on at boot</label>
    <label><input type="checkbox" id="ledOnBoot" style="width:auto"> LED on at boot</label>
    <label>Backlight brightness (0–255)
      <input type="number" id="brightness" min="0" max="255" value="128"></label>
    <label>Screen rotation (USB orientation)
      <select id="screenRotation">
        <option value="0">0 — Portrait 0° (80×160)</option>
        <option value="1">1 — Landscape 90° (160×80, USB right)</option>
        <option value="2">2 — Portrait 180° (80×160)</option>
        <option value="3">3 — Landscape 270° (160×80, USB left)</option>
      </select></label>
    <label>BOOT button short press (ignored while WAIT_BUTTON is active)
      <select id="bootBtnScript">
        <option value="">Do nothing (default)</option>
      </select></label>
    <label><input type="checkbox" id="autoDetectOS" style="width:auto"> Auto-detect OS on plug-in (cached until unplug)</label>
  </div>
  <div class="setcard"><h3>${icon("keyboard")} USB Identity (Spoofing)</h3>
    <p class="desc">What the host sees at enumeration. Applies on next plug-in.</p>
    <label>Preset<select id="spoofPreset" onchange="applyPreset()"><option value="">— custom —</option></select></label>
    <label>VID (hex)<input id="spoofVid" style="max-width:140px"></label>
    <label>PID (hex)<input id="spoofPid" style="max-width:140px"></label>
    <label>Vendor<input id="spoofVendor"></label>
    <label>Product<input id="spoofProduct"></label>
    <label>Serial (empty = random)<input id="spoofSerial"></label>
    <label><input type="checkbox" id="spoofRandBoot" style="width:auto"> New random identity on every boot</label>
    <div style="display:flex;gap:8px">
      <button class="small primary" onclick="saveSpoof()">Save Identity</button>
      <button class="small" onclick="randomSpoof()">Randomize now</button>
    </div>
  </div>
  <div class="setcard"><h3>${icon("folder")} USB Storage &amp; Stealth Drive</h3>
    <p class="desc">Expose the Micro-SD as a USB drive, or boot as a read-only "innocent" stick backed by an isolated disk image containing only disk.zip. Recovery token: put UNLOCK.txt on the card root.</p>
    <label>False Thumbdrive mode
      <select id="thumbMode" onchange="saveMsc()">
        <option value="0">Off</option>
        <option value="1">First Load — always boots as thumbdrive</option>
        <option value="2">Second Load — normal once, then always thumbdrive</option>
      </select></label>
    <label><input type="checkbox" id="usbStorage" style="width:auto" onchange="saveMsc()">
      USB_STORAGE — full card read-write alongside HID</label>
  </div>
  <div class="setcard"><h3>${icon("gauge")} Power Mode</h3>
    <p class="desc">CPU clock + WiFi transmit power. High may trip weak USB ports. Script DELAY timings change with clock speed — re-tune payloads when switching.</p>
    <label>Mode<select id="powerMode" onchange="savePower()">
      <option value="0">Low — 80 MHz | 10 dBm (max stealth)</option>
      <option value="1">Normal — 160 MHz | 17 dBm</option>
      <option value="2">High — 240 MHz | 19.5 dBm</option>
    </select></label>
  </div>
  <div class="setcard"><h3>${icon("os")} MAC Spoofing</h3>
    <p class="desc">Changes the MAC address the device presents over WiFi. Applies at next boot.</p>
    <label>Mode<select id="macMode" onchange="saveMac()">
      <option value="0">Hardware default</option>
      <option value="1">Randomize on every boot</option>
      <option value="2">Custom MAC</option>
    </select></label>
    <label>Custom MAC (AA:BB:CC:DD:EE:FF)<input id="macCustom" placeholder="02:AB:CD:EF:11:22" onchange="saveMac()"></label>
  </div>
  <div class="setcard"><h3>${icon("wifi")} External Access (Tunnel)</h3>
    <p class="desc">Reach this device's interface from outside its network via a relay. Run <b class="mono">tools/relay_server.py</b> on any VPS, then point the device here. Browser: <b class="mono">http://relay/t/&lt;token&gt;/</b></p>
    <label>Relay URL<input id="tunnelUrl" placeholder="http://my-vps:5000" onchange="saveTunnel()"></label>
    <label>Token (auto-generated; override if you like)<input id="tunnelToken" onchange="saveTunnel()"></label>
    <label><input type="checkbox" id="tunnelEnabled" style="width:auto" onchange="saveTunnel()"> Enable tunnel when on an internet network</label>
  </div>
  <div class="setcard"><h3>${icon("folder")} Config Backup</h3>
    <p class="desc">Encrypted snapshot of every setting (WiFi, login, encryption password, MCP, tunnel, power, MAC/USB spoof) to <b class="mono">/backup.enc</b> on the card. Restore requires the same encryption password. Kill switches are never restored.</p>
    <div style="display:flex;gap:8px;flex-wrap:wrap">
      <button class="small primary" onclick="cfgExport()">Export backup</button>
      <button class="small danger" onclick="cfgImport()">Restore backup</button>
    </div>
    <p class="muted" style="font-size:12px;margin-top:6px">Restore applies the snapshot and reboots the device.</p>
  </div>
  <div class="setcard"><h3>${icon("bolt")} MCP / AI Mode</h3>
    <p class="desc">Lets LLM agents (Claude Desktop, MCP clients) drive the device via the MCP protocol at <b class="mono">/mcp</b>. Safe tools only — destructive actions stay human-only.</p>
    <label><input type="checkbox" id="mcpEnabled" style="width:auto" onchange="saveMcp()"> Enable MCP server at boot</label>
    <label>Access token (used by AI clients as ?token= or X-MCP-Token header)
      <input id="mcpToken" onchange="saveMcpToken()"></label>
  </div>
  <div class="setcard"><h3>${icon("gear")} Interface Availability</h3>
    <p class="desc">Temporarily disable the web interface (hold BOOT 1.5 s on next boot to re-enable). Permanent mode requires a firmware re-flash to undo.</p>
    <label><input type="checkbox" id="tempOff" style="width:auto"> Temporarily disable web interface</label>
    <p class="err" style="font-size:12px">Permanent disable is irreversible without a re-flash!</p>
    <button class="danger" onclick="permDisable()">Enable Permanent Disable</button>
  </div>
  </div>
  <div class="setcard" style="margin-top:14px;border-color:var(--err)">
  <div class="setcard"><h3>${icon("gear")} Firmware Update (OTA)</h3>
    <p class="desc">Update directly from the cloud (downloads to SD card, verifies SHA-256, and flashes automatically) or upload local .bin files.</p>
    <div style="padding:10px;background:var(--bg2);border:1px solid var(--border);border-radius:8px;margin-bottom:12px">
      <div style="font-weight:600;font-size:13px;margin-bottom:6px">Cloud Update (GitHub)</div>
      <div style="display:flex;gap:8px;align-items:center;flex-wrap:wrap">
        <button class="small" id="cloudChkBtn" onclick="cloudOtaCheck()">Check for Updates</button>
        <button class="small primary" id="cloudAllBtn" style="display:none" onclick="cloudOtaStart('both')">Update All (Firmware + Web UI)</button>
        <button class="small" id="cloudFwBtn" style="display:none" onclick="cloudOtaStart('firmware')">Firmware Only</button>
        <button class="small" id="cloudFsBtn" style="display:none" onclick="cloudOtaStart('webui')">Web UI Only</button>
      </div>
      <div id="cloudOtaInfo" class="muted" style="font-size:12px;margin-top:6px">Requires LAN WiFi with internet access and a Micro-SD card.</div>
      <div id="cloudOtaBarWrap" style="display:none;margin-top:6px;height:6px;background:var(--bg);border-radius:4px;overflow:hidden">
        <div id="cloudOtaBar" style="height:100%;width:0%;background:var(--accent);transition:width .2s"></div>
      </div>
    </div>
    <div style="display:flex;gap:8px;align-items:center;flex-wrap:wrap">
      <input type="file" id="otaFile" accept=".bin" style="max-width:260px">
      <button class="small primary" id="otaBtn" onclick="otaUpload()">Upload & flash</button>
    </div>
    <div style="display:flex;gap:8px;align-items:center;flex-wrap:wrap;margin-top:8px">
      <input type="file" id="fsFile" accept=".bin" style="max-width:260px">
      <button class="small primary" id="fsBtn" onclick="fsUpload()">Upload web UI</button>
    </div>
    <div id="otaProgress" class="muted" style="font-size:12px;margin-top:6px"></div>
  </div>
  <div class="setcard"><h3 style="color:var(--err)">${icon("bolt")} System / Danger Zone</h3>
    <p class="desc">Destructive operations. Self destruct wipes settings, web files, SD card AND the firmware itself — recovery only by re-flashing.</p>
    <div style="display:flex;gap:10px;flex-wrap:wrap">
      <button class="danger" onclick="doReboot()">Reboot</button>
      <button class="danger" onclick="doReset()">Reset Firmware Settings</button>
      <button class="danger" onclick="doFormat()">Wipe Micro-SD</button>
      <button class="danger" onclick="doDestroy()">SELF DESTRUCT</button>
    </div>
  </div>
  </div>
  <div style="margin-top:16px"><button class="primary" onclick="saveSettings()">Save Settings</button></div>`;
  loadSettingsState();
}
async function loadSettingsState(){
  try{
    const s=await api("/api/settings");
    $("#ssid").value=s.ssid||""; $("#user").value=s.user||"";
    $("#hostname").value=s.hostname||"lilystrike";
    $("#wifiHidden").checked=!!s.wifiHidden;
    $("#screenOnBoot").checked=!!s.screenOnBoot;
    $("#ledOnBoot").checked=!!s.ledOnBoot;
    $("#brightness").value=s.brightness??128;
    $("#screenRotation").value=String(s.rotation??3);
    const savedBtnScr=s.bootBtnScript||"";
    const btnSel=$("#bootBtnScript");
    if(btnSel){
      let opts=`<option value="">Do nothing (default)</option>`;
      try{
        const scripts=await api("/api/scripts");
        const names=scripts.map(x=>x.name);
        if(savedBtnScr && !names.includes(savedBtnScr)) names.unshift(savedBtnScr);
        opts+=names.map(n=>`<option value="${esc(n)}">${esc(n)}</option>`).join("");
      }catch(e){
        if(savedBtnScr) opts+=`<option value="${esc(savedBtnScr)}">${esc(savedBtnScr)}</option>`;
      }
      btnSel.innerHTML=opts;
      btnSel.value=savedBtnScr;
    }
    $("#autoDetectOS").checked=!!s.autoDetectOS;
      if(s.permOff) toast("Interface is PERMANENTLY disabled (on reboot)","err");
    $("#mcpEnabled").checked=!!s.mcpEnabled;
    $("#mcpToken").value=s.mcpToken||"";
    $("#mcpEnabled").checked=!!s.mcpEnabled;
    $("#mcpToken").value=s.mcpToken||"";
  }catch(e){}
  api("/api/sys").then(c=>{
    $("#powerMode").value=String(c.powerMode);
    $("#macMode").value=String(c.macMode);
    $("#macCustom").value=c.macCustom||"";
    $("#tunnelUrl").value=c.tunnelUrl||"";
    $("#tunnelToken").value=c.tunnelToken||"";
    $("#tunnelEnabled").checked=!!c.tunnelEnabled;
  }).catch(()=>{});
  api("/api/msc").then(m=>{
    $("#thumbMode").value=String(m.thumb);
    $("#usbStorage").checked=!!m.storage;
  }).catch(()=>{});
  loadLanWifiStatus();
  loadSpoof();
}

async function loadLanWifiStatus(){
  const el=$("#lanStatus"); if(!el) return;
  try{
    const w=await api("/api/wifi/status");
    const ssidIn=$("#lanSsid");
    if(ssidIn && !ssidIn.value && w.savedSsid) ssidIn.value=w.savedSsid;
    if(w.connected){
      const url=`http://${w.ip}/`;
      const mdns=`http://${w.hostname||"lilystrike"}.local/`;
      el.innerHTML=`<span class="ok">● Connected to <b>${esc(w.ssid)}</b></span> (${w.rssi} dBm)<br>`+
        `LAN Web UI: <a href="${esc(url)}" target="_blank" class="mono">${esc(url)}</a> &middot; `+
        `<a href="${esc(mdns)}" target="_blank" class="mono">${esc(mdns)}</a>`;
    } else if(w.enabled && w.savedSsid){
      el.innerHTML=`<span style="color:var(--warn)">● Not connected</span> (auto-connecting to <b>${esc(w.savedSsid)}</b>; hotspot active at <span class="mono">${esc(w.apIp||"192.168.4.1")}</span>)`;
    } else {
      el.innerHTML=`<span class="muted">Not connected (AP only at <span class="mono">${esc(w.apIp||"192.168.4.1")}</span>)</span>`;
    }
    const apB=$("#apStateBadge"), apBtn=$("#apToggleBtn");
    if(apB){
      apB.textContent=w.apOn?`Hotspot: ON (${w.apIp||"192.168.4.1"})`:"Hotspot: OFF (STA only)";
      apB.className="badge "+(w.apOn?"ok":"");
    }
    if(apBtn){
      apBtn.dataset.on=w.apOn?"1":"0";
      apBtn.textContent=w.apOn?"Turn Hotspot OFF":"Turn Hotspot ON";
      apBtn.disabled=(w.apOn && !w.connected);
    }
  }catch(e){ el.textContent="Unable to read WiFi status"; }
}

async function toggleHotspot(){
  const btn=$("#apToggleBtn"); if(!btn) return;
  const next=btn.dataset.on!=="1";
  btn.disabled=true;
  try{
    await jpost("/api/wifi/hotspot",{enabled:next});
    toast(next?"Hotspot enabled":"Hotspot disabled");
    await loadLanWifiStatus();
  }catch(e){ toast(e.message||"Hotspot toggle failed","err"); }
  btn.disabled=false;
}

async function scanLanWifi(){
  const btn=$("#lanScanBtn"), sel=$("#lanScanList");
  if(btn){ btn.disabled=true; btn.textContent="Scanning..."; }
  try{
    const nets=await api("/api/wifiscan");
    const seen=new Set();
    const list=(nets||[])
      .filter(n=>n.ssid && !n.hidden && n.ssid!=="(hidden)")
      .sort((a,b)=>(b.rssi||-99)-(a.rssi||-99))
      .filter(n=>{ if(seen.has(n.ssid)) return false; seen.add(n.ssid); return true; });
    if(!list.length){
      toast("No WiFi networks found","err");
      if(sel) sel.style.display="none";
    } else if(sel){
      sel.innerHTML=`<option value="">— Select network (${list.length} found) —</option>`+
        list.map(n=>`<option value="${esc(n.ssid)}">${esc(n.ssid)} (${n.rssi} dBm${n.secure?" · 🔒":" · open"})</option>`).join("");
      sel.style.display="";
      toast(`Found ${list.length} WiFi network(s)`);
    }
  }catch(e){ toast("WiFi scan failed","err"); }
  if(btn){ btn.disabled=false; btn.textContent="Scan Networks"; }
}

function pickLanWifi(){
  const sel=$("#lanScanList"), ssidIn=$("#lanSsid");
  if(sel && ssidIn && sel.value) ssidIn.value=sel.value;
}

async function connectLanWifi(){
  const ssid=($("#lanSsid")?.value||"").trim();
  const pass=$("#lanPass")?.value||"";
  if(!ssid) return toast("Enter or select a WiFi SSID first","err");
  const btn=$("#lanConnBtn"), st=$("#lanStatus");
  if(btn){ btn.disabled=true; btn.textContent="Connecting..."; }
  if(st) st.innerHTML=`<span style="color:var(--warn)">Connecting to <b>${esc(ssid)}</b>...</span>`;
  try{
    await jpost("/api/wifi/connect",{ssid,pass});
    let ok=false;
    for(let i=0;i<15;i++){
      await new Promise(r=>setTimeout(r,1000));
      try{
        const w=await api("/api/wifi/status");
        if(w.connected && w.ip){
          ok=true;
          await loadLanWifiStatus();
          toast(`Connected to ${w.ssid} (${w.ip})`);
          break;
        }
      }catch(_){}
    }
    if(!ok){
      await loadLanWifiStatus();
      toast("Still connecting / failed — hotspot remains active","err");
    }
  }catch(e){
    toast("Connect request failed","err");
    await loadLanWifiStatus();
  }
  if(btn){ btn.disabled=false; btn.textContent="Connect & Save"; }
}

async function disconnectLanWifi(forget){
  try{
    await jpost("/api/wifi/disconnect",{forget:!!forget});
    if(forget){ if($("#lanSsid")) $("#lanSsid").value=""; if($("#lanPass")) $("#lanPass").value=""; }
    await loadLanWifiStatus();
    toast(forget?"Disconnected and forgot LAN WiFi":"Disconnected from LAN WiFi");
  }catch(e){ toast("Disconnect failed","err"); }
}
// Per-group saves: only the group the user touched is sent + toasted.
let _lastSys = {};
async function saveMcp(){
  await jpost("/api/settings",{mcpEnabled:$("#mcpEnabled").checked});
  toast($("#mcpEnabled").checked ? "MCP enabled — active after reboot" : "MCP disabled — active after reboot");
}
async function saveMcpToken(){
  await jpost("/api/mcptoken",{token:$("#mcpToken").value});
  toast("MCP token updated");
}
async function savePower(){
  const v = +$("#powerMode").value;
  if (_lastSys.powerMode === v) return;
  _lastSys.powerMode = v;
  await jpost("/api/sys",{powerMode:v});
  toast("Power mode saved and applied");
}
async function saveMac(){
  const mode = +$("#macMode").value, custom = $("#macCustom").value.trim();
  if (_lastSys.macMode === mode && _lastSys.macCustom === custom) return;
  _lastSys.macMode = mode; _lastSys.macCustom = custom;
  await jpost("/api/sys",{macMode:mode, macCustom:custom});
  toast("MAC saved - applies at next boot");
}
function fsUpload(){
  const f=$("#fsFile").files[0];
  if(!f) return toast("Choose the littlefs.bin file first","err");
  const btn=$("#fsBtn"), prog=$("#otaProgress");
  btn.disabled=true; prog.textContent="Uploading web UI 0% - do not power off";
  const xhr=new XMLHttpRequest();
  xhr.open("POST","/api/fsota");
  xhr.upload.onprogress=e=>{ if(e.lengthComputable) prog.textContent=`Uploading web UI ${(e.loaded/e.total*100).toFixed(0)}%`; };
  xhr.onload=()=>{
    btn.disabled=false;
    if(xhr.status===200){ prog.textContent="Web UI updated"; toast("Filesystem updated"); setTimeout(()=>location.reload(),1500); }
    else { prog.textContent=""; toast("FS update failed: "+xhr.responseText.substring(0,120),"err"); }
  };
  xhr.onerror=()=>{ btn.disabled=false; prog.textContent=""; toast("Upload failed","err"); };
  xhr.send(f);
}
async function cfgExport(){
  const r=await jpost("/api/config/export",{});
  r.ok ? toast("Backup written to /backup.enc") : toast(r.error||"export failed","err");
}
let cloudOtaTimer=null;
function setCloudBtnsDisabled(dis){
  ["cloudChkBtn","cloudAllBtn","cloudFwBtn","cloudFsBtn"].forEach(id=>{
    const b=$("#"+id); if(b) b.disabled=dis;
  });
}
async function cloudOtaCheck(){
  const info=$("#cloudOtaInfo");
  const allBtn=$("#cloudAllBtn"), fwBtn=$("#cloudFwBtn"), fsBtn=$("#cloudFsBtn");
  if(allBtn) allBtn.style.display="none";
  if(fwBtn)  fwBtn.style.display="none";
  if(fsBtn)  fsBtn.style.display="none";
  setCloudBtnsDisabled(true);
  if(info) info.textContent="Checking GitHub for latest build...";
  try{
    const r=await api("/api/ota/cloud/check");
    if(!r.ok){
      if(info) info.textContent="Check failed: "+(r.error||"unknown error");
      toast(r.error||"Cloud check failed","err");
    }else{
      const status = r.updateAvailable ? "Update available!" : "Already up to date.";
      const fwState = r.fwChanged ? "update available" : "up to date";
      const uiState = r.fsChanged ? "update available" : "up to date";
      if(r.updateAvailable){
        if(allBtn) allBtn.style.display = (r.fwChanged && r.fsChanged) ? "" : "none";
        if(fwBtn)  fwBtn.style.display  = r.fwChanged ? "" : "none";
        if(fsBtn)  fsBtn.style.display  = r.fsChanged ? "" : "none";
      }
      if(info) info.textContent=`${status} Firmware: ${fwState} · Web UI: ${uiState}${r.sdReady?"":" — SD card not detected"}`;
      toast(status);
    }
  }catch(e){
    if(info) info.textContent="Check failed (network error)";
    toast("Cloud check failed","err");
  }
  setCloudBtnsDisabled(false);
}
async function cloudOtaStart(target){
  const label = target==="both"?"Firmware + Web UI":(target==="firmware"?"Firmware":"Web UI");
  if(!(await confirmModal(`Download and flash latest ${label} from GitHub?\nDo not unplug the device during the update.`))) return;
  const info=$("#cloudOtaInfo"), wrap=$("#cloudOtaBarWrap"), bar=$("#cloudOtaBar");
  setCloudBtnsDisabled(true);
  if(wrap) wrap.style.display="";
  if(bar) bar.style.width="0%";
  if(info) info.textContent="Starting cloud update...";
  try{
    const r=await jpost("/api/ota/cloud/update",{target});
    if(!r.ok){
      setCloudBtnsDisabled(false);
      if(wrap) wrap.style.display="none";
      if(info) info.textContent="Error: "+(r.error||"failed to start");
      return toast(r.error||"Cloud update failed","err");
    }
    clearInterval(cloudOtaTimer);
    cloudOtaTimer=setInterval(cloudOtaPoll, 700);
  }catch(e){
    setCloudBtnsDisabled(false);
    if(wrap) wrap.style.display="none";
    toast("Cloud update request failed","err");
  }
}
async function cloudOtaPoll(){
  try{
    const s=await api("/api/ota/cloud/status");
    const info=$("#cloudOtaInfo"), wrap=$("#cloudOtaBarWrap"), bar=$("#cloudOtaBar");
    if(info) info.textContent = s.error ? ("Error: "+s.error) : (s.stage||"Updating...");
    if(bar) bar.style.width = Math.max(0, Math.min(100, s.progress||0)) + "%";
    if(s.error){
      clearInterval(cloudOtaTimer); cloudOtaTimer=null;
      setCloudBtnsDisabled(false);
      toast("Cloud update failed: "+s.error,"err");
    }else if(s.done){
      clearInterval(cloudOtaTimer); cloudOtaTimer=null;
      setCloudBtnsDisabled(false);
      toast(s.rebooting ? "Update complete — rebooting..." : "Web UI updated!");
      setTimeout(()=>location.reload(), s.rebooting ? 7000 : 1500);
    }else if(!s.running){
      clearInterval(cloudOtaTimer); cloudOtaTimer=null;
      setCloudBtnsDisabled(false);
      if(wrap) wrap.style.display="none";
    }
  }catch(e){
    // Device may have just rebooted after flashing firmware
  }
}
async function otaUpload(){
  const f=$("#otaFile").files[0];
  if(!f) return toast("Choose a .bin file first","err");
  if(!f.name.endsWith(".bin")) return toast("Not a .bin file","err");
  const btn=$("#otaBtn"), prog=$("#otaProgress");
  btn.disabled=true; prog.textContent="Flashing 0% - do not power off";
  const xhr=new XMLHttpRequest();
  xhr.open("POST","/api/ota");
  xhr.upload.onprogress=e=>{ if(e.lengthComputable) prog.textContent=`Flashing ${(e.loaded/e.total*100).toFixed(0)}% - do not power off`; };
  xhr.onload=()=>{
    btn.disabled=false;
    if(xhr.status===200){ prog.textContent="Flashed - device reboots in a moment"; toast("Firmware updated"); setTimeout(()=>location.reload(),8000); }
    else { btn.disabled=false; prog.textContent=""; toast("OTA failed: "+xhr.responseText.substring(0,120),"err"); }
  };
  xhr.onerror=()=>{ btn.disabled=false; prog.textContent=""; toast("Upload failed","err"); };
  xhr.send(f);
}
async function cfgImport(){
  if(!(await confirmModal("Restore config from /backup.enc?\nCurrent settings are overwritten and the device reboots.")))return;
  const r=await jpost("/api/config/import",{});
  if(r.ok) toast("Restored - rebooting..."); else toast(r.error||"restore failed","err");
}
async function saveTunnel(){
  const payload = {tunnelUrl:$("#tunnelUrl").value, tunnelToken:$("#tunnelToken").value,
                   tunnelEnabled:$("#tunnelEnabled").checked};
  const sig = JSON.stringify(payload);
  if (_lastSys.tunnel === sig) return;
  _lastSys.tunnel = sig;
  await jpost("/api/sys", payload);
  toast("Tunnel settings saved");
}
async function saveMsc(){
  await jpost("/api/msc",{thumb:+$("#thumbMode").value, storage:$("#usbStorage").checked});
  toast("USB storage settings saved");
}
async function loadSpoof(){
  try{
    const sp=await api("/api/spoof");
    $("#spoofVid").value=sp.vid; $("#spoofPid").value=sp.pid;
    $("#spoofVendor").value=sp.vendor; $("#spoofProduct").value=sp.product;
    $("#spoofSerial").value=sp.serial;
    $("#spoofRandBoot").checked=!!sp.randomPerBoot;
    $("#spoofPreset").innerHTML='<option value="">— custom —</option>'+
      sp.presets.map((p,i)=>`<option value="${i}">${esc(p.vendor)} — ${esc(p.product)}</option>`).join("");
    window._presets=sp.presets;
  }catch(e){}
}
function applyPreset(){
  const i=$("#spoofPreset").value; if(i==="")return;
  const p=window._presets[+i];
  $("#spoofVid").value=p.vid; $("#spoofPid").value=p.pid;
  $("#spoofVendor").value=p.vendor; $("#spoofProduct").value=p.product;
}
async function saveSpoof(){
  await jpost("/api/spoof",{vid:$("#spoofVid").value,pid:$("#spoofPid").value,
    vendor:$("#spoofVendor").value,product:$("#spoofProduct").value,serial:$("#spoofSerial").value});
  await jpost("/api/spoof",{randomPerBoot:$("#spoofRandBoot").checked});
  toast("Identity saved - applies on next boot/plug-in");
}
async function randomSpoof(){
  await jpost("/api/spoof",{randomize:true});
  loadSpoof(); toast("Random identity saved");
}
async function saveSettings(){
  const b={};
  for(const [id,key] of [["ssid","ssid"],["wifiPass","wifiPass"],["user","user"],
                          ["webPass","webPass"],["encPassword","encPassword"],["hostname","hostname"]]){
    const v=$("#"+id).value; if(v.length) b[key]=v;
  }
  b.wifiHidden=$("#wifiHidden").checked;
  b.screenOnBoot=$("#screenOnBoot").checked;
  b.ledOnBoot=$("#ledOnBoot").checked;
  b.brightness=+$("#brightness").value;
  b.rotation=+$("#screenRotation").value;
  b.bootBtnScript=$("#bootBtnScript")?$("#bootBtnScript").value:"";
  b.autoDetectOS=$("#autoDetectOS").checked;
  b.tempOff=$("#tempOff").checked;
  await jpost("/api/settings", b);
  toast("Settings saved. Some changes apply after reboot.");
}
async function permDisable(){
  if(!(await confirmModal("PERMANENTLY disable web interface?\nOnly a firmware re-flash can undo this!")))return;
  await jpost("/api/settings",{permOff:true});
  toast("Interface will stay off after next reboot.","err");
}

/* ============================== SAMPLES ============================== */
const SAMPLES=[
 ["Hello Notepad","Opens Notepad on Windows and types a message.",
`REM Basic Windows payload
DELAY 1000
GUI r
DELAY 500
STRING notepad
ENTER
DELAY 1000
STRING Hello from LilyStrike!`],
 ["OS-Aware Greeting","Different run dialog per operating system.",
`DETECT_OS
IF_OS windows
  DELAY 1000
  GUI r
  STRING notepad
  ENTER
ELSE_IF macos
  DELAY 1000
  GUI SPACE
  STRING textedit
  ENTER
ELSE_IF linux
  ALT F2
  STRING gedit
  ENTER
ELSE
  LOG unknown host OS
END_IF`],
 ["Stealth Check","Waits for you to press BOOT before firing.",
`REM Wait up to 60s for button press; abort if nobody does
WAIT_BUTTON 60 STOP
DELAY 1000
LED_BLINK 3 #00FF00
GUI r
STRING notepad
ENTER
DELAY 800
STRING Button-triggered!`],
 ["Human Typing Demo","Random password + human-like typing.",
`DELAY 1000
STRING username: admin
ENTER
STRING password: RANDOM_CHAR 12
ENTER
DELAY 500
HUMAN_TYPE This sentence was typed like a human at about forty words per minute.`],
 ["Network Report","Joins WiFi and reports the device IP.",
`DELAY 1000
GUI r
STRING cmd
ENTER
DELAY 1500
CONNECT_AP MyHomeNetwork MyPassword
IF_WIFI
  STRING Device IP: GET_IP
  ENTER
ELSE
  STRING Could not connect to WiFi
  ENTER
END_IF`],
 ["Light Show","Pure hardware demo - no host needed.",
`LED_BLINK 3 #FF0000
LED_ON #00FF00
DELAY 1000
LED_OFF
SCREEN_TEXT LilyStrike ready #00FF00
DELAY 2000
SCREEN_CLR
SCREEN_OFF`],
];

/* ============================== IR REMOTE ============================= */
let irTimer=null, irBrandsCache=null;
function irView(){
  view.innerHTML=`<div class="setgrid">
    <div class="setcard"><h3>${icon("ir")} TV Remote Emulator (GPIO7 IR)</h3>
      <p class="desc">Point the T-Dongle S3 Plus IR emitter toward the TV and pick a brand.</p>
      <label>TV Brand<select id="irBrand" onchange="irRenderPad()"></select></label>
      <div id="irProtoHint" class="muted" style="font-size:12px;margin-bottom:8px"></div>
      <div class="ir-pad" id="irPad"></div>
      <div class="ir-num" id="irNum"></div>
    </div>
    <div class="setcard"><h3>${icon("bolt")} Saved Remote Buttons</h3>
      <p class="desc">Click any saved custom button to transmit it immediately over the GPIO7 IR LED.</p>
      <div id="irSavedList" class="ir-saved-grid"></div>
    </div>
    <div class="setcard"><h3>${icon("bolt")} TV-B-Gone (Universal Power Off)</h3>
      <p class="desc">Sweeps 24 major TV power-off codes (Samsung, LG, Sony, Panasonic, Philips, TCL, Hisense, Toshiba, Vizio, Sharp, JVC, and more).</p>
      <div style="display:flex;gap:8px;flex-wrap:wrap">
        <button class="primary" id="tvbgStart" onclick="irTvbgStart()">Start TV-B-Gone</button>
        <button class="danger" id="tvbgStop" onclick="irTvbgStop()">Stop</button>
      </div>
      <div class="pbar"><div id="tvbgBar" style="width:0%"></div></div>
      <div id="tvbgStat" class="muted" style="font-size:12px">Idle</div>
    </div>
    <div class="setcard"><h3>${icon("ir")} Custom IR Code</h3>
      <p class="desc">Transmit or save any protocol + hex value directly over the IR LED.</p>
      <label>Protocol<select id="irProto">
        <option>NEC</option><option>SAMSUNG</option><option>SONY</option>
        <option>LG</option><option>RC5</option><option>RC6</option>
        <option>PANASONIC</option><option>JVC</option><option>SHARP</option>
      </select></label>
      <label>Hex Code<input id="irCode" placeholder="0xE0E040BF" value="0xE0E040BF"></label>
      <div style="display:grid;grid-template-columns:1fr 1fr;gap:8px">
        <label>Bits (0 = default)<input id="irBits" type="number" min="0" max="64" value="32"></label>
        <label>Repeat<input id="irRep" type="number" min="0" max="10" value="0"></label>
      </div>
      <div style="display:flex;gap:8px;flex-wrap:wrap">
        <button class="small primary" onclick="irSendCustom()">Send IR Code</button>
        <button class="small" onclick="irSaveCustom()">Save as Button</button>
      </div>
    </div>
    <div class="setcard"><h3>${icon("ir")} Raw IR Timings</h3>
      <p class="desc">Send raw mark/space durations in microseconds (comma or space separated).</p>
      <label>Carrier (kHz)<input id="irKhz" type="number" min="20" max="60" value="38"></label>
      <label>Timings (µs)<textarea id="irRaw" rows="3" placeholder="9000, 4500, 560, 560, 560, 1690"></textarea></label>
      <button class="small primary" onclick="irSendRaw()">Send Raw IR</button>
    </div>

    <div class="setcard"><h3>${icon("folder")} Flipper Zero .ir Files</h3>
      <p class="desc">Load standard Flipper Zero <code>.ir</code> files (parsed &amp; raw) from <code>/ir/</code> on SD card or upload one below. DuckyScript: <code>IR_FLIPPER file.ir Power</code>.</p>
      <div style="display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin-bottom:8px">
        <input type="file" id="irFlipFile" accept=".ir,.txt" style="width:auto">
        <button class="small primary" onclick="irUploadFlipper()">Upload .ir</button>
        <button class="small" onclick="irLoadFlipper()">Refresh</button>
      </div>
      <div id="irFlipList" class="media-list" style="margin-bottom:8px"></div>
      <div id="irFlipSigs" style="display:flex;gap:6px;flex-wrap:wrap"></div>
    </div>

    <div class="setcard"><h3>${icon("bolt")} IR Macro Scheduler</h3>
      <p class="desc">Schedule recurring or one-shot IR commands (power-on/off timers for TVs, studio gear, monitors). Works offline once synced with browser clock.</p>
      <div style="display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin-bottom:8px">
        <button class="small" onclick="syncDeviceClock(true)">Sync Clock from Browser</button>
        <span id="irSchedClock" class="muted" style="font-size:12px"></span>
      </div>
      <div style="display:grid;grid-template-columns:1fr 1fr;gap:8px">
        <label>Action Spec<input id="irSchedSpec" placeholder="IR:TV:samsung:power or IR:FLIPPER:ac.ir:Power" value="IR:TV:samsung:power"></label>
        <label>Repeat Every (min, 0 = one-shot)<input id="irSchedInt" type="number" min="0" value="60"></label>
      </div>
      <div style="display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin:6px 0">
        <label style="flex:1;min-width:200px">Or One-Shot Date/Time<input id="irSchedAt" type="datetime-local"></label>
        <button class="small primary" style="margin-top:14px" onclick="irSchedAdd()">Add IR Timer</button>
      </div>
      <div id="irSchedList" class="media-list"></div>
    </div>
  </div>`;
  irLoadBrands();
  irLoadSaved();
  irLoadFlipper();
  irSchedLoad();
  irPollTvbg();
  irTimer=setInterval(irPollTvbg, 1000);
}
async function irLoadBrands(){
  try{
    if(!irBrandsCache){ const r=await api("/api/ir/brands"); irBrandsCache=r.brands||[]; }
    const sel=$("#irBrand"); if(!sel)return;
    sel.innerHTML=irBrandsCache.map(b=>`<option value="${esc(b.id)}">${esc(b.label||b.name||b.id)}</option>`).join("");
    irRenderPad();
  }catch(e){ toast("Failed to load IR brands","err"); }
}
function irRenderPad(){
  const sel=$("#irBrand"); if(!sel||!irBrandsCache)return;
  const b=irBrandsCache.find(x=>x.id===sel.value)||irBrandsCache[0]; if(!b)return;
  const hint=$("#irProtoHint"); if(hint) hint.textContent=b.label||b.name||b.id;
  const has=k=>(b.buttons||[]).includes(k);
  const btn=(k,lbl,cls="")=>has(k)?`<button class="${cls}" onclick="irPress('${esc(b.id)}','${esc(k)}')">${lbl}</button>`:`<span></span>`;
  $("#irPad").innerHTML=[
    btn("power","POWER","ir-pwr"), btn("source","INPUT"), btn("mute","MUTE"),
    btn("vol_up","VOL +"), btn("up","▲"), btn("ch_up","CH +"),
    btn("left","◀"), btn("ok","OK","ir-ok"), btn("right","▶"),
    btn("vol_dn","VOL −"), btn("down","▼"), btn("ch_dn","CH −"),
    btn("menu","MENU"), btn("home","HOME"), btn("back","BACK"),
    btn("info","INFO"), btn("exit","EXIT"), "<span></span>"
  ].join("");
  const nums=["1","2","3","4","5","6","7","8","9","0"];
  $("#irNum").innerHTML=nums.filter(has).map(n=>`<button onclick="irPress('${esc(b.id)}','${n}')">${n}</button>`).join("");
}
async function irSaveCustom(){
  const name=prompt("Button name to save:");
  if(!name||!name.trim()) return;
  try{
    const r=await jpost("/api/ir/saved",{
      name:name.trim(), proto:$("#irProto").value, code:$("#irCode").value.trim(),
      bits:+$("#irBits").value||0, raw:"", khz:38
    });
    if(r.ok){ toast("Saved button: "+name.trim()); irLoadSaved(); }
    else toast(r.error||"Save failed","err");
  }catch(e){ toast("Save failed","err"); }
}
async function irLoadSaved(){
  const list=$("#irSavedList"); if(!list) return;
  try{
    const arr=await api("/api/ir/saved");
    if(!arr||!arr.length){
      list.innerHTML=`<p class="muted" style="font-size:12.5px;margin:0">No saved IR buttons yet. Record one from a remote or save a custom code.</p>`;
      return;
    }
    list.innerHTML=arr.map(c=>`
      <div class="ir-saved-item">
        <button class="small" style="flex:1;text-align:left" onclick="irSendSaved('${esc(c.name)}')">
          <strong>${esc(c.name)}</strong>
          <small class="muted" style="display:block;font-weight:400">${esc(c.proto||"RAW")} ${esc(c.code||"")}</small>
        </button>
        <button class="small danger" title="Delete" onclick="irDelSaved('${esc(c.name)}')">&#10005;</button>
      </div>`).join("");
  }catch(e){}
}
async function irSendSaved(name){
  try{
    const r=await jpost("/api/ir/saved/send",{name});
    r.ok ? toast("Sent: "+name) : toast(r.error||"Send failed","err");
  }catch(e){ toast("Send failed","err"); }
}
async function irDelSaved(name){
  if(!(await confirmModal("Delete saved button "+name+"?"))) return;
  try{
    await api("/api/ir/saved?name="+encodeURIComponent(name),{method:"DELETE"});
    toast("Deleted "+name);
    irLoadSaved();
  }catch(e){ toast("Delete failed","err"); }
}
async function irPress(brand, button){
  try{
    const r=await jpost("/api/ir/tv",{brand, button});
    r.ok ? toast(`IR sent: ${brand} ${button}`) : toast(r.error||"IR send failed","err");
  }catch(e){ toast("IR error","err"); }
}
async function irSendCustom(){
  try{
    const r=await jpost("/api/ir/send",{
      protocol:$("#irProto").value,
      code:$("#irCode").value.trim(),
      bits:+$("#irBits").value||0,
      repeat:+$("#irRep").value||0
    });
    r.ok ? toast("Custom IR sent") : toast(r.error||"IR send failed","err");
  }catch(e){ toast("IR send failed","err"); }
}
async function irSendRaw(){
  const raw=$("#irRaw").value.split(/[\s,]+/).map(x=>parseInt(x,10)).filter(n=>Number.isFinite(n)&&n>0);
  if(!raw.length) return toast("Enter timing values in microseconds","err");
  try{
    const r=await jpost("/api/ir/raw",{khz:+$("#irKhz").value||38, raw});
    r.ok ? toast(`Raw IR sent (${raw.length} pulses)`) : toast(r.error||"Raw IR failed","err");
  }catch(e){ toast("Raw IR failed","err"); }
}
async function irTvbgStart(){
  try{ await jpost("/api/ir/tvbgone/start",{}); toast("TV-B-Gone started"); irPollTvbg(); }
  catch(e){ toast("Failed to start TV-B-Gone","err"); }
}
async function irTvbgStop(){
  try{ await jpost("/api/ir/tvbgone/stop",{}); toast("TV-B-Gone stopped"); irPollTvbg(); }
  catch(e){ toast("Failed to stop TV-B-Gone","err"); }
}
async function irPollTvbg(){
  const stat=$("#tvbgStat"), bar=$("#tvbgBar"); if(!stat||!bar)return;
  try{
    const s=await api("/api/ir/tvbgone/status");
    const sent=s.progress??s.sent??0;
    const pct=s.total?Math.round(100*sent/s.total):0;
    bar.style.width=(s.running?pct:(sent===s.total&&s.total?100:0))+"%";
    stat.textContent=s.running?`Transmitting code ${sent} / ${s.total}...`:(sent?`Finished (${sent} / ${s.total} codes sent)`:"Idle");
  }catch(e){}
}

/* =========================== DISPLAY & MEDIA ========================== */
function displayView(){
  view.innerHTML=`<div class="setgrid">
    <div class="setcard"><h3>${icon("display")} Orientation &amp; Rotation</h3>
      <p class="desc">Flip 180° when the USB port is on the opposite side so pictures and text are never upside down. Saved automatically.</p>
      <div style="display:flex;gap:8px;flex-wrap:wrap;margin-bottom:8px">
        <button class="primary" onclick="scrFlip()">↻ Flip 180°</button>
        <button class="small" onclick="scrCmd({on:true})">Screen On</button>
        <button class="small" onclick="scrCmd({on:false})">Screen Off</button>
        <button class="small" onclick="scrCmd({clear:true})">Clear</button>
      </div>
      <div class="rot-grid" id="rotBtns">
        <button class="small rot-btn" data-r="0" onclick="scrRotate(0)">0° Portrait (80×160)</button>
        <button class="small rot-btn" data-r="1" onclick="scrRotate(1)">90° Landscape (USB Right)</button>
        <button class="small rot-btn" data-r="2" onclick="scrRotate(2)">180° Portrait (80×160)</button>
        <button class="small rot-btn" data-r="3" onclick="scrRotate(3)">270° Landscape (USB Left)</button>
      </div>
      <label>Brightness: <span id="scrBrVal" class="mono">128</span>
        <input type="range" id="scrBr" min="0" max="255" value="128"
          oninput="$('#scrBrVal').textContent=this.value"
          onchange="scrCmd({brightness:+this.value})"></label>
      <div id="scrInfo" class="muted" style="font-size:12px"></div>
    </div>
    <div class="setcard"><h3>${icon("display")} Quick Text</h3>
      <p class="desc">Draw custom text on the built-in 160×80 ST7735 screen.</p>
      <label>Text<input id="scrTxt" placeholder="Hello LilyStrike"></label>
      <div style="display:flex;gap:4px;flex-wrap:wrap;margin:-4px 0 8px">
        ${["🔥","😀","😎","❤️","✅","❌","💀","🚀","🎮","⚡","⚠️","🇭🇺"].map(e=>`<button type="button" class="small" style="padding:3px 7px;font-size:14px" onclick="const t=$('#scrTxt');t.value+=this.textContent;t.focus()">${e}</button>`).join("")}
      </div>
      <div style="display:flex;gap:12px;align-items:center;margin-bottom:10px">
        <label style="margin:0">Text <input type="color" id="scrFg" value="#fe8019" style="width:44px;height:30px;padding:2px"></label>
        <label style="margin:0">BG <input type="color" id="scrBg" value="#282828" style="width:44px;height:30px;padding:2px"></label>
      </div>
      <button class="small primary" onclick="scrSendText()">Show Text</button>
    </div>
    <div class="setcard"><h3>${icon("folder")} Upload Picture / GIF</h3>
      <p class="desc">Upload PNG, JPG, or animated GIF images to the SD card (or LittleFS fallback). Auto-scaled &amp; centered for the current screen orientation.</p>
      <input type="file" id="mediaUp" accept=".png,.jpg,.jpeg,.gif,image/png,image/jpeg,image/gif" onchange="onMediaFilePick()">
      <div id="gifOptBox" style="display:none;margin-top:10px;padding:10px;background:var(--bg2);border:1px solid var(--border);border-radius:8px">
        <div style="display:flex;justify-content:space-between;font-size:11.5px;font-weight:600;margin-bottom:4px">
          <span>High Framerate</span>
          <span id="gifModeLbl" style="color:var(--accent)">Balanced (120×60)</span>
          <span>High Quality</span>
        </div>
        <input type="range" id="gifMode" min="0" max="2" step="1" value="1" oninput="updateGifModeLbl()">
        <div class="muted" style="font-size:11.5px;margin-top:4px">Saves all 3 versions (<code>_fps</code>, <code>_mid</code>, <code>_hq</code>) and displays the selected mode.</div>
      </div>
      <label style="margin-top:8px"><input type="checkbox" id="mediaAutoShow" checked style="width:auto"> Display immediately after upload</label>
      <div style="display:flex;gap:8px;margin-top:8px;align-items:center">
        <button class="small primary" id="mediaUpBtn" onclick="mediaUpload()">Upload Image</button>
        <span id="mediaUpStat" class="muted" style="font-size:12px"></span>
      </div>
    </div>
    <div class="setcard"><h3>${icon("display")} Stored Media (PNG / JPG / GIF)</h3>
      <div style="display:flex;gap:8px;flex-wrap:wrap;margin-bottom:8px">
        <button class="small" onclick="mediaRefresh()">Refresh</button>
        <button class="small danger" onclick="mediaStop()">Stop GIF</button>
      </div>
      <div id="mediaNow" class="muted" style="font-size:12px;margin-bottom:6px"></div>
      <div id="mediaList" class="media-list"></div>
    </div>

    <div class="setcard"><h3>${icon("bolt")} RGB LED Control (APA102)</h3>
      <p class="desc">Set custom color and hardware 5-bit brightness (0–100%) on the onboard APA102 RGB LED. Temporary status blinks automatically restore your chosen LED state.</p>
      <div style="display:flex;gap:10px;align-items:center;flex-wrap:wrap;margin-bottom:8px">
        <input id="ledColor" type="color" value="#8000c0" style="width:46px;height:32px;padding:2px;cursor:pointer" oninput="ledApply(true)">
        <div style="flex:1;min-width:140px">
          <div style="display:flex;justify-content:space-between;font-size:12px" class="muted">
            <span>Brightness</span><span id="ledBrightLbl">32%</span>
          </div>
          <input id="ledBright" type="range" min="0" max="100" value="32" style="width:100%" oninput="$('#ledBrightLbl').textContent=this.value+'%'" onchange="ledApply(true)">
        </div>
        <button class="small primary" onclick="ledApply(true)">On</button>
        <button class="small danger" onclick="ledApply(false)">Off</button>
      </div>
      <div style="display:flex;gap:6px;flex-wrap:wrap;align-items:center">
        <span class="muted" style="font-size:12px">Presets:</span>
        <button class="small" style="border-color:#fb4934" onclick="ledPreset('#ff0000')">Red</button>
        <button class="small" style="border-color:#fe8019" onclick="ledPreset('#ff4800')">Orange</button>
        <button class="small" style="border-color:#fabd2f" onclick="ledPreset('#ffcc00')">Yellow</button>
        <button class="small" style="border-color:#b8bb26" onclick="ledPreset('#00e838')">Green</button>
        <button class="small" style="border-color:#8ec07c" onclick="ledPreset('#00d0b0')">Teal</button>
        <button class="small" style="border-color:#83a598" onclick="ledPreset('#0060ff')">Blue</button>
        <button class="small" style="border-color:#d3869b" onclick="ledPreset('#8000c0')">Purple</button>
        <button class="small" style="border-color:#ff2090" onclick="ledPreset('#ff2090')">Pink</button>
        <button class="small" style="border-color:#ebdbb2" onclick="ledPreset('#ffffff')">White</button>
      </div>
      <div id="ledStat" class="muted" style="font-size:12px;margin-top:6px"></div>
    </div>

    <div class="setcard"><h3>${icon("bolt")} Multi-Page Physical UI (BOOT Button)</h3>
      <p class="desc">Cycle the 160×80 ST7735 screen with the BOOT button: <b>Short press</b> = next page, <b>Double press</b> = page action (toggle Hotspot / next TOTP / toggle BLE Pairing / start-pause timer / check or install Cloud OTA), <b>Long press</b> = USB-type TOTP / toggle BLE Scan / reset timer / screen off.</p>
      <div id="physUiStat" class="muted" style="font-size:12px;margin-bottom:8px"></div>
      <div style="display:flex;gap:6px;flex-wrap:wrap">
        <button class="small" onclick="physUiSet(1)">1. IP / Status</button>
        <button class="small" onclick="physUiSet(2)">2. TOTP 2FA</button>
        <button class="small" onclick="physUiSet(3)">3. BLE / Pairing</button>
        <button class="small" onclick="physUiSet(4)">4. DRAM / PSRAM</button>
        <button class="small" onclick="physUiSet(5)">5. Quick Clock</button>
        <button class="small" onclick="physUiSet(6)">6. Stopwatch / Timer</button>
        <button class="small" onclick="physUiSet(7)">7. Cloud OTA</button>
        <button class="small" onclick="jpost('/api/physui/refresh',{}).then(()=>toast('Screen refreshed'))">Refresh Screen</button>
        <button class="small danger" onclick="physUiSet(0)">Screen Off</button>
      </div>
    </div>

    <div class="setcard"><h3>${icon("gauge")} Desk Stopwatch &amp; Countdown Timer</h3>
      <p class="desc">Shows live time on the dongle's screen. When a countdown reaches zero, the APA102 RGB LED flashes and cycles rainbow colors until stopped.</p>
      <div style="display:flex;align-items:center;gap:12px;flex-wrap:wrap;margin-bottom:8px">
        <span id="dtReadout" style="font-family:monospace;font-size:26px;font-weight:700;color:var(--accent)">00:00.0</span>
        <span id="dtState" class="badge sb">Idle</span>
      </div>
      <div style="display:flex;gap:6px;flex-wrap:wrap;margin-bottom:8px">
        <button class="small primary" onclick="dtStopwatch()">Start Stopwatch</button>
        <button class="small" onclick="dtToggle()">Pause / Resume</button>
        <button class="small" onclick="dtReset()">Reset</button>
        <button class="small danger" id="dtStopAlarmBtn" style="display:none" onclick="dtStopAlarm()">Stop LED Alarm</button>
      </div>
      <div style="display:flex;gap:6px;flex-wrap:wrap;align-items:center">
        <span class="muted" style="font-size:12px">Countdown:</span>
        <button class="small" onclick="dtCountdown(60)">1 min</button>
        <button class="small" onclick="dtCountdown(300)">5 min</button>
        <button class="small" onclick="dtCountdown(600)">10 min</button>
        <button class="small" onclick="dtCountdown(1500)">25 min</button>
        <input id="dtCustomSec" type="number" min="1" max="86400" value="180" style="width:82px" title="Custom seconds">
        <button class="small primary" onclick="dtCountdown(+$('#dtCustomSec').value||60)">Start (s)</button>
      </div>
    </div>

    <div class="setcard" style="grid-column:1 / -1"><h3>${icon("display")} Themes &amp; Custom Theme Builder (Web UI + Screen)</h3>
      <p class="desc">Pick a built-in theme or design your own custom palette. Saved to NVS and SD <code>/config.json</code> so both the Web UI and the 160×80 ST7735 screen keep your theme across reboots &amp; flashes.</p>
      <div style="display:flex;gap:14px;flex-wrap:wrap;align-items:center;margin-bottom:8px">
        <label style="margin:0;display:flex;align-items:center;gap:6px">
          <input type="checkbox" id="thmSync" onchange="onThemeSyncToggle(this.checked)"> Sync Web UI &amp; Dongle Screen
        </label>
        <div id="thmScrWrap" style="display:none;align-items:center;gap:6px">
          <span class="muted" style="font-size:12px">Dongle Screen Theme:</span>
          <select id="thmScrSel" style="width:auto;padding:4px 8px" onchange="onScreenThemeChange(this.value)"></select>
        </div>
      </div>
      <div id="themeGrid" class="theme-grid"></div>
      <hr style="border:none;border-top:1px solid var(--border);margin:14px 0">
      <div style="display:flex;justify-content:space-between;align-items:center;flex-wrap:wrap;gap:8px">
        <strong style="font-size:13px">Custom Theme Builder</strong>
        <div style="display:flex;gap:6px;flex-wrap:wrap;align-items:center">
          <select id="thmLoadBase" style="width:auto;padding:4px 8px" title="Copy colors from preset"></select>
          <button class="small" onclick="loadPresetIntoBuilder()">Load Preset</button>
          <button class="small" onclick="exportThemeJson()">Export JSON</button>
          <button class="small" onclick="importThemeJson()">Import JSON</button>
        </div>
      </div>
      <div class="st7735-wrap">
        <div id="thmBuilderGrid" class="theme-builder" style="flex:1;min-width:260px"></div>
        <div>
          <div class="muted" style="font-size:11px;margin-bottom:4px">Live 160×80 ST7735 Screen Preview</div>
          <div id="st7735Prev" class="st7735-preview">
            <div class="st7735-hdr" id="spHdr"><span id="spTitle">STOPWATCH</span><span id="spPg">6/6</span></div>
            <div class="st7735-body">
              <div class="st7735-time" id="spTime">01:24.6</div>
              <div class="st7735-sub" id="spSub">RUNNING</div>
            </div>
            <div class="st7735-foot" id="spFoot"><span>2x:Start/Stop</span><span id="spWarn">Hold:Rst</span></div>
          </div>
        </div>
      </div>
      <div style="display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin-top:8px">
        <button class="small primary" onclick="applyCustomTheme()">Apply &amp; Save Custom Theme</button>
        <span class="muted" style="font-size:11.5px">Color changes preview live on the Web UI and screen mockup before saving.</span>
      </div>
    </div>
  </div>`;
  mediaRefresh();
  ledRefresh();
  physUiRefresh();
  dtRefresh();
  renderThemeUI();
  syncThemeFromDevice();
  dispTimer=setInterval(()=>{ dtRefresh(); physUiRefresh(); }, 1000);
}
async function ledRefresh() {
  try {
    const r = await jget("/api/led");
    if (!r || !r.ok) return;
    if ($("#ledColor") && r.hex) $("#ledColor").value = r.hex;
    if ($("#ledBright") && r.pct !== undefined) {
      $("#ledBright").value = r.pct;
      if ($("#ledBrightLbl")) $("#ledBrightLbl").textContent = r.pct + "%";
    }
    if ($("#ledStat")) $("#ledStat").textContent = r.on ? `LED ON · ${r.hex.toUpperCase()} · ${r.pct}% (${r.brightness}/31)` : `LED OFF · last ${r.hex.toUpperCase()} (${r.pct}%)`;
  } catch(_) {}
}
async function ledApply(on) {
  const hex = $("#ledColor") ? $("#ledColor").value : "#8000c0";
  const pct = $("#ledBright") ? parseInt($("#ledBright").value, 10) : 32;
  const r = await jpost("/api/led", { on, hex, pct });
  if (r && r.ok) {
    if ($("#ledStat")) $("#ledStat").textContent = r.on ? `LED ON · ${r.hex.toUpperCase()} · ${r.pct}% (${r.brightness}/31)` : `LED OFF · last ${r.hex.toUpperCase()} (${r.pct}%)`;
  }
}
function ledPreset(hex) {
  if ($("#ledColor")) $("#ledColor").value = hex;
  ledApply(true);
}
let dispTimer=null;
const THEME_FIELDS = [
  ["bg","Background"], ["panel","Panel / Header"], ["text","Text"],
  ["muted","Muted"], ["accent","Accent"], ["accent2","Secondary"],
  ["ok","OK / Good"], ["warn","Warning"], ["err","Error / Alert"]
];
function updateScreenPreview(pal) {
  const p = $("#st7735Prev"); if (!p || !pal) return;
  p.style.background = pal.bg;
  $("#spHdr").style.background = pal.panel;
  $("#spTitle").style.color = pal.accent;
  $("#spPg").style.color = pal.muted;
  $("#spTime").style.color = pal.accent2;
  $("#spSub").style.color = pal.ok;
  $("#spFoot").style.color = pal.muted;
  $("#spWarn").style.color = pal.warn;
}
function renderThemeUI() {
  const grid = $("#themeGrid");
  if (!grid) return;
  const syncCb = $("#thmSync"), scrWrap = $("#thmScrWrap"), scrSel = $("#thmScrSel"), baseSel = $("#thmLoadBase");
  if (syncCb) syncCb.checked = !!gThemeState.sync;
  if (scrWrap) scrWrap.style.display = gThemeState.sync ? "none" : "flex";
  const allIds = [...Object.keys(THEME_PRESETS), "custom"];
  if (scrSel) {
    scrSel.innerHTML = allIds.map(id => {
      const nm = id === "custom" ? "Custom Theme" : THEME_PRESETS[id].name;
      return `<option value="${id}"${(gThemeState.screenPreset===id)?" selected":""}>${nm}</option>`;
    }).join("");
  }
  if (baseSel && !baseSel.options.length) {
    baseSel.innerHTML = Object.keys(THEME_PRESETS).map(id =>
      `<option value="${id}">${THEME_PRESETS[id].name}</option>`
    ).join("");
  }
  grid.innerHTML = allIds.map(id => {
    const pal = resolveThemePalette(id);
    const nm  = id === "custom" ? "Custom Theme" : THEME_PRESETS[id].name;
    const act = gThemeState.preset === id ? " active" : "";
    const dots = [pal.bg, pal.panel, pal.accent, pal.accent2, pal.text]
      .map(c => `<i style="background:${c}"></i>`).join("");
    return `<button type="button" class="theme-swatch${act}" onclick="pickThemePreset('${id}')">
      <span class="ts-name">${nm}</span>
      <span class="ts-dots">${dots}</span>
    </button>`;
  }).join("");

  const bGrid = $("#thmBuilderGrid");
  if (bGrid) {
    bGrid.innerHTML = THEME_FIELDS.map(([k, lbl]) => `
      <label class="theme-field"><span>${lbl}</span>
        <input type="color" value="${gThemeState.custom[k] || '#282828'}"
          oninput="onThemeColorInput('${k}', this.value)">
      </label>`).join("");
  }
  updateScreenPreview(resolveThemePalette(gThemeState.sync ? gThemeState.preset : gThemeState.screenPreset));
}
function pickThemePreset(id) {
  gThemeState.preset = id;
  if (gThemeState.sync) gThemeState.screenPreset = id;
  saveThemeToDevice(true);
}
function onThemeSyncToggle(checked) {
  gThemeState.sync = !!checked;
  if (gThemeState.sync) gThemeState.screenPreset = gThemeState.preset;
  saveThemeToDevice(false);
}
function onScreenThemeChange(id) {
  gThemeState.screenPreset = id;
  saveThemeToDevice(true);
}
function onThemeColorInput(key, val) {
  gThemeState.custom[key] = val;
  applyThemePalette(gThemeState.custom);
  updateScreenPreview(gThemeState.custom);
}
function loadPresetIntoBuilder() {
  const id = $("#thmLoadBase")?.value || "gruvbox-dark";
  const src = THEME_PRESETS[id];
  if (!src) return;
  for (const [k] of THEME_FIELDS) gThemeState.custom[k] = src[k];
  renderThemeUI();
  applyThemePalette(gThemeState.custom);
  updateScreenPreview(gThemeState.custom);
  toast(`Loaded ${src.name} into builder`);
}
function applyCustomTheme() {
  gThemeState.preset = "custom";
  if (gThemeState.sync) gThemeState.screenPreset = "custom";
  saveThemeToDevice(true);
}
function exportThemeJson() {
  const out = JSON.stringify(gThemeState.custom, null, 2);
  if (navigator.clipboard && navigator.clipboard.writeText) {
    navigator.clipboard.writeText(out).then(() => toast("Custom theme JSON copied to clipboard"))
      .catch(() => prompt("Copy custom theme JSON:", out));
  } else {
    prompt("Copy custom theme JSON:", out);
  }
}
function importThemeJson() {
  const raw = prompt("Paste custom theme JSON:");
  if (!raw) return;
  try {
    const obj = JSON.parse(raw);
    for (const [k] of THEME_FIELDS) {
      if (typeof obj[k] === "string" && /^#[0-9a-fA-F]{6}$/.test(obj[k])) {
        gThemeState.custom[k] = obj[k];
      }
    }
    gThemeState.preset = "custom";
    if (gThemeState.sync) gThemeState.screenPreset = "custom";
    saveThemeToDevice(true);
  } catch(e) {
    toast("Invalid theme JSON", "err");
  }
}
async function physUiRefresh(){
  const st=$("#physUiStat"); if(!st) return;
  try{
    const r=await api("/api/physui");
    st.textContent = r.page ? `Active physical page: ${r.page}/6 (${r.pageName})` : "Physical UI: OFF (press BOOT button or pick a page below)";
  }catch(e){}
}
async function physUiSet(page){
  await jpost("/api/physui",{page});
  physUiRefresh();
}
async function dtRefresh(){
  const rd=$("#dtReadout"), st=$("#dtState"), ab=$("#dtStopAlarmBtn");
  if(!rd) return;
  try{
    const r=await api("/api/timer/status");
    rd.textContent=r.formatted||"00:00.0";
    if(st){
      if(r.alarm){ st.className="badge err"; st.textContent="TIME'S UP! (LED Alarm)"; }
      else if(r.running){ st.className="badge run"; st.textContent=(r.mode==="countdown"?"Countdown":"Stopwatch")+" Running"; }
      else{ st.className="badge sb"; st.textContent=(r.mode==="countdown"?"Countdown":"Stopwatch")+" Paused"; }
    }
    if(ab) ab.style.display=r.alarm?"":"none";
  }catch(e){}
}
async function dtStopwatch(){ await jpost("/api/timer/stopwatch",{}); toast("Stopwatch started"); dtRefresh(); }
async function dtCountdown(seconds){ await jpost("/api/timer/countdown",{seconds}); toast(`Countdown started (${seconds}s)`); dtRefresh(); }
async function dtToggle(){ await jpost("/api/timer/toggle",{}); dtRefresh(); }
async function dtReset(){ await jpost("/api/timer/reset",{}); dtRefresh(); }
async function dtStopAlarm(){ await jpost("/api/timer/stop_alarm",{}); toast("LED alarm stopped"); dtRefresh(); }
function scrUpdateRotUI(rot, w, h){
  document.querySelectorAll("#rotBtns .rot-btn").forEach(b=>b.classList.toggle("active", +b.dataset.r===rot));
  const info=$("#scrInfo"); if(info) info.textContent=`Active orientation: rotation ${rot} (${w}×${h})`;
}
async function scrRotate(r){
  const res=await jpost("/api/dev/screen",{rotate:r});
  scrUpdateRotUI(res.rotation??r, res.width??160, res.height??80);
  toast(`Screen rotated to ${res.rotation??r}`);
}
async function scrFlip(){
  const res=await jpost("/api/dev/screen",{flip:true});
  scrUpdateRotUI(res.rotation??3, res.width??160, res.height??80);
  toast(`Screen flipped 180° (rotation ${res.rotation??""})`);
}
async function scrCmd(body){
  await jpost("/api/dev/screen", body);
  toast("Display updated");
}
async function scrSendText(){
  const text=$("#scrTxt").value;
  if(!text.length) return toast("Enter text first","err");
  await jpost("/api/dev/screen",{text, fg:$("#scrFg").value, bg:$("#scrBg").value});
  toast("Text shown on screen");
}
async function showMediaFile(path){
  try{
    const r=await jpost("/api/media/show",{path});
    if(r.ok){
      window._mediaCurrent=path;
      const now=$("#mediaNow");
      if(now) now.textContent=`Currently showing: ${path}${/\.gif$/i.test(path)?" (playing GIF)":""}`;
      toast("Displaying "+path);
    }else toast(r.error||"Failed to display image","err");
  }catch(e){ toast("Failed to display image","err"); }
}
async function mediaStop(){
  await jpost("/api/media/stop",{});
  window._mediaCurrent="";
  toast("Playback stopped");
  mediaRefresh();
}
async function mediaDelete(path){
  if(!(await confirmModal("Delete "+path+"?"))) return;
  await api("/api/media?path="+encodeURIComponent(path),{method:"DELETE"});
  toast("Deleted "+path);
  mediaRefresh();
}
const GIF_MODE_META={
  fps:{order:0, label:"High Framerate (80×40)", short:"High FPS"},
  mid:{order:1, label:"Balanced (120×60)", short:"Balanced"},
  hq: {order:2, label:"High Quality (160×80)", short:"High Quality"}
};
function onGifGroupInput(gi, val){
  const g=(window._gifGroups||[])[gi]; if(!g) return;
  const m=g.modes[+val]||g.modes[0];
  const lbl=$("#gifGLbl_"+gi), sz=$("#gifGSize_"+gi);
  if(lbl) lbl.textContent=m.label;
  if(sz) sz.textContent=`${(m.file.size/1024).toFixed(1)} KB · ${g.storage}`;
}
function onGifGroupChange(gi, val){
  onGifGroupInput(gi, val);
  const g=(window._gifGroups||[])[gi]; if(!g) return;
  const cur=window._mediaCurrent||"";
  if(g.modes.some(m=>m.file.path===cur)) showGifGroup(gi);
}
async function showGifGroup(gi){
  const g=(window._gifGroups||[])[gi]; if(!g) return;
  const sl=$("#gifGSl_"+gi);
  const m=g.modes[+(sl?.value??0)]||g.modes[0];
  await showMediaFile(m.file.path);
}
async function deleteGifGroup(gi){
  const g=(window._gifGroups||[])[gi]; if(!g) return;
  if(!(await confirmModal(`Delete ${g.base}.gif (${g.modes.length} saved modes)?`))) return;
  for(const m of g.modes){
    await api("/api/media?path="+encodeURIComponent(m.file.path),{method:"DELETE"});
  }
  toast(`Deleted ${g.base}.gif`);
  mediaRefresh();
}
async function mediaRefresh(){
  try{
    const r=await api("/api/media");
    scrUpdateRotUI(r.rotation??3, r.width??160, r.height??80);
    window._mediaCurrent=r.current||"";
    const now=$("#mediaNow");
    if(now) now.textContent=r.current?`Currently showing: ${r.current}${r.playing?" (playing GIF)":""}`:"No image currently displayed";
    const list=$("#mediaList"); if(!list)return;
    const files=r.files||[];
    if(!files.length){ list.innerHTML=`<div class="muted" style="font-size:12.5px">No PNG, JPG, or GIF files found yet. Upload one above!</div>`; return; }

    // Group *_fps.gif / *_mid.gif / *_hq.gif variants so the user can pick
    // quality/framerate with a slider whenever displaying a GIF later.
    const groups=new Map();
    const order=[];
    for(const f of files){
      const match=/^(.*)_(fps|mid|hq)\.gif$/i.exec(f.name||"");
      if(match){
        const base=match[1], mode=match[2].toLowerCase(), st=f.storage||"sd";
        const key=st+"::"+base.toLowerCase();
        if(!groups.has(key)){
          const g={kind:"gifgroup", base, storage:st, byMode:{}};
          groups.set(key, g);
          order.push(g);
        }
        groups.get(key).byMode[mode]=f;
      }else{
        order.push({kind:"single", file:f});
      }
    }

    const gifGroups=[];
    const cur=r.current||"";
    list.innerHTML=order.map(item=>{
      if(item.kind==="gifgroup"){
        const modes=["fps","mid","hq"].filter(k=>item.byMode[k]).map(k=>({
          key:k, label:GIF_MODE_META[k].label, short:GIF_MODE_META[k].short, file:item.byMode[k]
        }));
        if(modes.length===1){
          const f=modes[0].file;
          return `<div class="media-row">
            <span class="m-tag">${esc(f.type||"gif")}</span>
            <span class="m-name">${esc(f.name)}</span>
            <span class="muted" style="font-size:11.5px">${(f.size/1024).toFixed(1)} KB · ${esc(f.storage||"sd")}</span>
            <button class="small primary" onclick="showMediaFile('${esc(f.path)}')">Show</button>
            <button class="small danger" onclick="mediaDelete('${esc(f.path)}')">Delete</button>
          </div>`;
        }
        const gi=gifGroups.length;
        gifGroups.push({base:item.base, storage:item.storage, modes});
        let initIdx=modes.findIndex(m=>m.file.path===cur);
        if(initIdx<0) initIdx=modes.findIndex(m=>m.key==="mid");
        if(initIdx<0) initIdx=0;
        const sel=modes[initIdx];
        const leftLbl=modes[0].short, rightLbl=modes[modes.length-1].short;
        return `<div class="media-row">
          <span class="m-tag">gif</span>
          <span class="m-name">${esc(item.base)}.gif</span>
          <span id="gifGSize_${gi}" class="muted" style="font-size:11.5px">${(sel.file.size/1024).toFixed(1)} KB · ${esc(item.storage)}</span>
          <button class="small primary" onclick="showGifGroup(${gi})">Show</button>
          <button class="small danger" onclick="deleteGifGroup(${gi})">Delete</button>
          <div class="gif-pick">
            <div class="gif-pick-hdr">
              <span class="muted">${esc(leftLbl)}</span>
              <span id="gifGLbl_${gi}" style="color:var(--accent)">${esc(sel.label)}</span>
              <span class="muted">${esc(rightLbl)}</span>
            </div>
            <input type="range" id="gifGSl_${gi}" min="0" max="${modes.length-1}" step="1" value="${initIdx}"
              oninput="onGifGroupInput(${gi}, this.value)" onchange="onGifGroupChange(${gi}, this.value)">
          </div>
        </div>`;
      }
      const f=item.file;
      return `<div class="media-row">
        <span class="m-tag">${esc(f.type||"img")}</span>
        <span class="m-name">${esc(f.name)}</span>
        <span class="muted" style="font-size:11.5px">${(f.size/1024).toFixed(1)} KB · ${esc(f.storage||"sd")}</span>
        <button class="small primary" onclick="showMediaFile('${esc(f.path)}')">Show</button>
        <button class="small danger" onclick="mediaDelete('${esc(f.path)}')">Delete</button>
      </div>`;
    }).join("");
    window._gifGroups=gifGroups;
  }catch(e){ toast("Could not load media list","err"); }
}
async function optimizeMediaImage(f){
  // Keep GIFs untouched so animated frames are preserved.
  if(/\.gif$/i.test(f.name)) return {blob:f, name:f.name, note:""};
  return new Promise(resolve=>{
    const url=URL.createObjectURL(f);
    const img=new Image();
    img.onload=()=>{
      URL.revokeObjectURL(url);
      const w=img.naturalWidth, h=img.naturalHeight;
      // Already fits the 160x80 screen (landscape or portrait) -> keep as-is
      const fits=(Math.max(w,h)<=160 && Math.min(w,h)<=80);
      if(!w || !h || fits) return resolve({blob:f, name:f.name, note:""});
      // Aspect-preserving scale without cropping
      const maxW=(w>=h)?160:80, maxH=(w>=h)?80:160;
      const sc=Math.min(maxW/w, maxH/h);
      const nw=Math.max(1, Math.round(w*sc));
      const nh=Math.max(1, Math.round(h*sc));
      const cv=document.createElement("canvas");
      cv.width=nw; cv.height=nh;
      const ctx=cv.getContext("2d");
      ctx.imageSmoothingEnabled=true;
      ctx.imageSmoothingQuality="high";
      ctx.drawImage(img,0,0,nw,nh);
      // Detect transparency so transparent PNGs keep alpha; opaque images use JPEG for smaller size
      let hasAlpha=false;
      if(/\.png$/i.test(f.name)){
        const d=ctx.getImageData(0,0,nw,nh).data;
        for(let i=3;i<d.length;i+=4){ if(d[i]<250){ hasAlpha=true; break; } }
      }
      const finish=(blob, outName)=>{
        if(!blob || blob.size>=f.size) return resolve({blob:f, name:f.name, note:""});
        const note=`Optimized ${w}×${h} (${(f.size/1024).toFixed(1)} KB) → ${nw}×${nh} (${(blob.size/1024).toFixed(1)} KB)`;
        resolve({blob, name:outName, note});
      };
      if(hasAlpha){
        cv.toBlob(b=>finish(b, f.name), "image/png");
      }else{
        // Fill black behind any subtle alpha before JPEG encoding
        const cv2=document.createElement("canvas");
        cv2.width=nw; cv2.height=nh;
        const c2=cv2.getContext("2d");
        c2.fillStyle="#000"; c2.fillRect(0,0,nw,nh);
        c2.drawImage(cv,0,0);
        const outName=f.name.replace(/\.png$/i,".jpg");
        cv2.toBlob(b=>finish(b, outName), "image/jpeg", 0.84);
      }
    };
    img.onerror=()=>{ URL.revokeObjectURL(url); resolve({blob:f, name:f.name, note:""}); };
    img.src=url;
  });
}

function onMediaFilePick(){
  const f=$("#mediaUp")?.files?.[0];
  const box=$("#gifOptBox");
  if(!box) return;
  const isGif=!!(f && (/\.gif$/i.test(f.name) || f.type==="image/gif"));
  box.style.display=isGif?"":"none";
  if(isGif) updateGifModeLbl();
}
function updateGifModeLbl(){
  const m=+($("#gifMode")?.value??1);
  const lbl=$("#gifModeLbl");
  if(!lbl) return;
  const names=["High Framerate (80×40)","Balanced (120×60)","High Quality (160×80)"];
  lbl.textContent=names[m]||names[1];
}
function uploadMediaBlob(name, blob, onProg){
  return new Promise((resolve, reject)=>{
    const xhr=new XMLHttpRequest();
    xhr.open("POST","/api/media/upload?name="+encodeURIComponent(name));
    xhr.upload.onprogress=e=>{ if(e.lengthComputable && onProg) onProg(Math.round(100*e.loaded/e.total)); };
    xhr.onload=()=>{
      if(xhr.status===200){
        let res={}; try{ res=JSON.parse(xhr.responseText); }catch{}
        resolve(res);
      }else{
        let msg="HTTP "+xhr.status;
        try{ const j=JSON.parse(xhr.responseText); if(j && j.error) msg=j.error; }
        catch{ if(xhr.responseText) msg=xhr.responseText.slice(0,160); }
        reject(new Error(msg));
      }
    };
    xhr.onerror=()=>reject(new Error("Network error"));
    xhr.send(blob);
  });
}

async function mediaUpload(){
  const f=$("#mediaUp").files[0];
  if(!f) return toast("Choose a PNG, JPG, or GIF file first","err");
  if(!/\.(png|jpe?g|gif)$/i.test(f.name)) return toast("Only PNG, JPG, and GIF files are supported","err");
  const btn=$("#mediaUpBtn"), st=$("#mediaUpStat");
  btn.disabled=true;

  if((/\.gif$/i.test(f.name) || f.type==="image/gif") && window.GifOpt){
    const MAX_MEDIA_BYTES=2*1024*1024;
    const chosenIdx=Math.max(0, Math.min(2, +($("#gifMode")?.value??1)));
    let variants=null;
    try{
      st.textContent="Encoding 3 GIF modes (FPS / Balanced / HQ)...";
      await new Promise(r=>setTimeout(r,20)); // allow UI repaint
      variants=await window.GifOpt.encodeGifModes(f);
    }catch(e){
      // Fallback to raw GIF upload only if the GIF decoder itself failed
      st.textContent="GIF re-encode skipped, uploading original...";
    }
    if(variants){
      const uploaded=[];
      const skipped=[];
      const fitList=variants.map((v,idx)=>({v,idx})).filter(({v})=>{
        if(v.blob.size>MAX_MEDIA_BYTES){
          skipped.push(`${v.label} (${(v.blob.size/(1024*1024)).toFixed(2)} MB > 2 MB)`);
          return false;
        }
        return true;
      });
      for(let k=0;k<fitList.length;k++){
        const {v,idx}=fitList[k];
        st.textContent=`Uploading ${k+1}/${fitList.length} (${v.label} · ${(v.blob.size/1024).toFixed(1)} KB)...`;
        try{
          const res=await uploadMediaBlob(v.name, v.blob, pct=>{
            st.textContent=`Uploading ${k+1}/${fitList.length} (${v.label}) ${pct}%...`;
          });
          uploaded.push({idx, v, path: res.path||("/media/"+v.name)});
        }catch(err){
          skipped.push(`${v.label} (${err.message||"upload error"})`);
        }
      }
      if(!uploaded.length){
        st.textContent="Upload failed: all GIF modes exceeded the 2 MB limit.";
        toast("All GIF modes exceeded the 2 MB limit","err");
        btn.disabled=false;
        return;
      }
      // Prefer the slider-selected mode; if it was skipped for size, pick the
      // highest-quality mode that fit (closest lower index, else first uploaded).
      let active=uploaded.find(u=>u.idx===chosenIdx);
      if(!active){
        const lower=uploaded.filter(u=>u.idx<chosenIdx);
        active=lower.length ? lower[lower.length-1] : uploaded[0];
      }
      const skipNote=skipped.length ? ` (skipped: ${skipped.join(", ")})` : "";
      st.textContent=`Saved ${uploaded.length} GIF mode${uploaded.length===1?"":"s"}${skipNote}; showing ${active.v.label} (${active.v.width}×${active.v.height})`;
      toast(`Uploaded ${uploaded.length} GIF mode${uploaded.length===1?"":"s"} — ${active.v.label} active${skipped.length?" (oversized mode skipped)":""}`);
      if($("#mediaAutoShow").checked && active.path) await showMediaFile(active.path);
      mediaRefresh();
      btn.disabled=false;
      return;
    }
  }

  try{
    st.textContent="Optimizing image...";
    const opt=await optimizeMediaImage(f);
    st.textContent="Uploading 0%...";
    const res=await uploadMediaBlob(opt.name, opt.blob, pct=>{
      st.textContent=`Uploading ${pct}%...`;
    });
    st.textContent="Uploaded "+(res.path||opt.name)+(opt.note?" — "+opt.note:"");
    toast(opt.note||"Image uploaded");
    if($("#mediaAutoShow").checked && res.path) await showMediaFile(res.path);
    mediaRefresh();
  }catch(e){
    st.textContent="";
    toast("Upload failed: "+(e.message||e),"err");
  }
  btn.disabled=false;
}

/* ============================== BLUETOOTH (BLE DONGLE) ================ */
let bleTimer=null;
function bluetoothView(){
  $("#view").innerHTML=`<div class="setwrap">
    <div class="setcard"><h3>${icon("ble")} BLE Sleep &amp; Pairing Mode</h3>
      <p class="desc">BLE stays asleep at boot to save ~45 KB of internal DRAM. Turn on Pairing Mode here (or double-press BOOT on the BLE screen) when you want to pair a phone companion app or BLE HID host.</p>
      <div style="display:flex;gap:10px;flex-wrap:wrap;align-items:center">
        <span id="blePairBadge" class="badge">BLE: Checking...</span>
        <button class="small primary" id="blePairBtn" onclick="bleTogglePairing()">Enter Pairing Mode</button>
      </div>
    </div>

    <div class="setcard"><h3>${icon("ble")} Bluetooth Dongle (BLE → USB HID)</h3>
      <p class="desc">Connect BLE keyboards, mice, and game controllers (Xbox BLE, 8BitDo BLE, modern BLE peripherals) and pass their inputs straight through to the PC over USB HID. Up to 3 devices simultaneously. <span class="muted">(ESP32-S3 supports Bluetooth Low Energy / BLE only, not Bluetooth Classic.)</span></p>
      <div style="display:flex;gap:10px;flex-wrap:wrap;align-items:center;margin-bottom:8px">
        <span id="bleStat" class="muted" style="font-size:12.5px">Loading Bluetooth status...</span>
        <label style="margin-left:auto;display:flex;align-items:center;gap:6px;font-size:12.5px">
          <input type="checkbox" id="bleAuto" checked style="width:auto" onchange="bleSetAuto(this.checked)"> Auto-reconnect saved devices
        </label>
      </div>
      <div id="bleConnList" class="media-list"></div>
    </div>

    <div class="setcard"><h3>${icon("wifi")} Scan &amp; Pair BLE Peripherals</h3>
      <p class="desc">Put your BLE keyboard, mouse, or controller into pairing mode, then click Scan.</p>
      <div style="display:flex;gap:10px;flex-wrap:wrap;align-items:center;margin-bottom:8px">
        <button class="small primary" id="bleScanBtn" onclick="bleScan()">Scan BLE Devices</button>
        <label style="display:flex;align-items:center;gap:6px;font-size:12.5px">
          <input type="checkbox" id="bleShowAll" style="width:auto"> Show non-HID BLE devices
        </label>
      </div>
      <div id="bleScanList" class="media-list"></div>
    </div>

    <div class="setcard"><h3>${icon("folder")} Paired / Saved Devices</h3>
      <div id="bleSavedList" class="media-list"></div>
    </div>

    <div class="setcard"><h3>${icon("keyboard")} BLE HID Remote (Wireless Keyboard, Mouse &amp; Clicker)</h3>
      <p class="desc">Pair any laptop, tablet, phone, or Smart TV to <b>LilyStrike-Plus</b> over Bluetooth to use it as a wireless keyboard, mouse, or presentation clicker — no USB port required.</p>
      <div id="bleRemStat" class="muted" style="font-size:12.5px;margin-bottom:8px">Checking BLE HID Peripheral...</div>
      <div style="display:flex;gap:6px;flex-wrap:wrap;margin-bottom:8px">
        <button class="small primary" onclick="bleRemAct('prev')">◀ Prev Slide</button>
        <button class="small primary" onclick="bleRemAct('next')">Next Slide ▶</button>
        <button class="small" onclick="bleRemAct('start')">F5 Start</button>
        <button class="small" onclick="bleRemAct('black')">Black (B)</button>
        <button class="small" onclick="bleRemAct('esc')">Esc</button>
        <button class="small" onclick="bleRemAct('play')">⏯ Play/Pause</button>
        <button class="small" onclick="bleRemAct('voldown')">Vol −</button>
        <button class="small" onclick="bleRemAct('volup')">Vol +</button>
        <button class="small" onclick="bleRemAct('mute')">Mute</button>
      </div>
      <div style="display:flex;gap:8px;flex-wrap:wrap;margin-bottom:8px">
        <input id="bleRemTxt" placeholder="Type text wirelessly over BLE..." style="flex:1;min-width:180px" onkeydown="if(event.key==='Enter')bleRemSendText()">
        <button class="small primary" onclick="bleRemSendText()">Send Text</button>
        <button class="small" onclick="bleRemAct('enter')">Enter</button>
      </div>
      <div style="display:flex;gap:6px;flex-wrap:wrap;align-items:center">
        <span class="muted" style="font-size:12px">Mouse:</span>
        <button class="small" onclick="bleRemMove(-25,0,0)">◀</button>
        <button class="small" onclick="bleRemMove(0,-25,0)">▲</button>
        <button class="small" onclick="bleRemMove(0,25,0)">▼</button>
        <button class="small" onclick="bleRemMove(25,0,0)">▶</button>
        <button class="small" onclick="bleRemAct('click')">Left Click</button>
        <button class="small" onclick="bleRemAct('rclick')">Right Click</button>
        <button class="small" onclick="bleRemMove(0,0,3)">Scroll ▲</button>
        <button class="small" onclick="bleRemMove(0,0,-3)">Scroll ▼</button>
      </div>
    </div>

    <div class="setcard"><h3>${icon("antenna")} BLE Passive Scanner &amp; Proximity Logger</h3>
      <p class="desc">Passively listens for nearby BLE advertisements, beacons, AirTags / FindMy, Tile, Samsung SmartTags, and Flipper Zero devices. Logs detections to <code>/ble_scan.csv</code> on SD.</p>
      <div style="display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin-bottom:8px">
        <button class="small primary" id="bleProxStartBtn" onclick="bleProxStart(false)">Scan 6s</button>
        <button class="small" id="bleProxContBtn" onclick="bleProxStart(true)">Continuous Monitor</button>
        <button class="small danger" onclick="bleProxStop()">Stop</button>
        <button class="small" onclick="bleProxClear()">Clear Table</button>
        <a class="btn small" href="/api/ble/scanner/csv" download="ble_scan.csv" style="text-decoration:none">Download CSV</a>
        <button class="small" onclick="bleProxCsvDel()">Wipe CSV</button>
        <label style="display:flex;align-items:center;gap:5px;font-size:12px">
          <input type="checkbox" id="bleProxLogSd" checked style="width:auto"> Log to SD
        </label>
      </div>
      <div id="bleProxStat" class="muted" style="font-size:12px;margin-bottom:6px"></div>
      <div id="bleProxList" class="media-list"></div>
    </div>
  </div>`;
  bleRefresh();
  bleRemRefresh();
  bleProxRefresh();
  bleTimer=setInterval(()=>{ bleRefresh(); bleRemRefresh(); bleProxRefresh(); }, 2500);
}
async function bleTogglePairing(){
  const btn=$("#blePairBtn"); if(!btn) return;
  const next=btn.dataset.on!=="1";
  btn.disabled=true;
  try{
    const r=await jpost("/api/ble/pairing",{enabled:next});
    toast(r.pairing?"BLE Pairing Mode ON (advertising)":"BLE Pairing Mode OFF");
    await bleRefresh();
  }catch(e){ toast("BLE pairing toggle failed","err"); }
  btn.disabled=false;
}
async function bleRefresh(){
  try{
    const [s,p]=await Promise.all([api("/api/ble/status"), api("/api/ble/pairing").catch(()=>null)]);
    if(p){
      const pb=$("#blePairBadge"), pbtn=$("#blePairBtn");
      if(pb){
        pb.textContent=p.connected?"BLE: Phone Connected":(p.pairing?"BLE: PAIRING (Advertising)":(p.awake?"BLE: Awake":"BLE: Sleeping"));
        pb.className="badge "+(p.connected||p.pairing?"ok":"");
      }
      if(pbtn){
        pbtn.dataset.on=p.pairing?"1":"0";
        pbtn.textContent=p.pairing?"Stop Pairing / Sleep BLE":"Enter Pairing Mode";
      }
    }
    const st=$("#bleStat");
    if(st) st.textContent=s.status||(s.ready?"BLE Ready":"BLE Idle (click Scan to initialize)");
    const auto=$("#bleAuto"); if(auto) auto.checked=!!s.autoReconnect;
    const sbtn=$("#bleScanBtn");
    if(sbtn){
      sbtn.disabled=!!(s.scanning||s.connecting);
      sbtn.textContent=s.scanning?"Scanning...":(s.connecting?"Connecting...":"Scan BLE Devices");
    }

    const cl=$("#bleConnList");
    if(cl){
      const conn=s.connected||[];
      cl.innerHTML=conn.length ? conn.map(d=>`<div class="media-row">
        <span class="m-tag">${esc(d.kind||"hid")}</span>
        <span class="m-name">${esc(d.name||d.addr)}</span>
        <span class="muted" style="font-size:11.5px">${esc(d.addr)} · ${d.reports||0} reports${d.rssi?` · ${d.rssi} dBm`:""}</span>
        <select class="small" style="width:auto;padding:4px 8px" onchange="bleSetKind('${esc(d.addr)}',this.value)">
          <option value="auto" ${d.configured==="auto"?"selected":""}>Auto (${esc(d.kind)})</option>
          <option value="keyboard" ${d.configured==="keyboard"?"selected":""}>Keyboard</option>
          <option value="mouse" ${d.configured==="mouse"?"selected":""}>Mouse</option>
          <option value="gamepad" ${d.configured==="gamepad"?"selected":""}>Controller</option>
        </select>
        <button class="small danger" onclick="bleDisconnect('${esc(d.addr)}')">Disconnect</button>
      </div>`).join("") : `<div class="muted" style="font-size:12.5px">No BLE devices currently connected.</div>`;
    }

    const sl=$("#bleScanList");
    if(sl){
      const sc=s.scanned||[];
      sl.innerHTML=sc.length ? sc.map(d=>`<div class="media-row">
        <span class="m-tag">${esc(d.guess&&d.guess!=="auto"?d.guess:(d.isHid?"hid":"ble"))}</span>
        <span class="m-name">${esc(d.name||"(unnamed)")}</span>
        <span class="muted" style="font-size:11.5px">${esc(d.addr)} · ${d.rssi} dBm</span>
        ${d.connected
          ? `<span class="badge ok">Connected</span>`
          : `<button class="small primary" ${s.connecting?"disabled":""} onclick="bleConnect('${esc(d.addr)}',${d.addrType||0},'${esc(d.name||"")}','${esc(d.guess||"auto")}')">Connect &amp; Pair</button>`}
      </div>`).join("") : `<div class="muted" style="font-size:12.5px">${s.scanning?"Scanning nearby BLE devices...":"No scan results yet. Put your peripheral in pairing mode and click Scan."}</div>`;
    }

    const sv=$("#bleSavedList");
    if(sv){
      const saved=s.saved||[];
      sv.innerHTML=saved.length ? saved.map(d=>`<div class="media-row">
        <span class="m-tag">${esc(d.kind||"hid")}</span>
        <span class="m-name">${esc(d.name||d.addr)}</span>
        <span class="muted" style="font-size:11.5px">${esc(d.addr)} · ${d.connected?"Connected":"Offline"}</span>
        ${d.connected
          ? `<button class="small" onclick="bleDisconnect('${esc(d.addr)}')">Disconnect</button>`
          : `<button class="small primary" ${s.connecting?"disabled":""} onclick="bleConnect('${esc(d.addr)}',${d.addrType||0},'${esc(d.name||"")}','${esc(d.kind||"auto")}')">Connect</button>`}
        <button class="small danger" onclick="bleForget('${esc(d.addr)}','${esc(d.name||d.addr)}')">Forget</button>
      </div>`).join("") : `<div class="muted" style="font-size:12.5px">No paired BLE devices saved yet.</div>`;
    }
  }catch(e){}
}
async function bleScan(){
  try{
    const showAll=!!$("#bleShowAll")?.checked;
    const r=await jpost("/api/ble/scan",{seconds:4, all:showAll});
    if(r.ok){ toast("Scanning BLE devices (4s)..."); bleRefresh(); }
    else toast(r.error||"Scan busy","err");
  }catch(e){ toast("BLE scan failed","err"); }
}
async function bleConnect(addr, addrType, name, kind){
  try{
    const r=await jpost("/api/ble/connect",{addr, addrType, name, kind});
    if(r.ok){ toast("Connecting to "+(name||addr)+"..."); bleRefresh(); }
    else toast(r.error||"BLE busy","err");
  }catch(e){ toast("Connect failed","err"); }
}
async function bleDisconnect(addr){
  await jpost("/api/ble/disconnect",{addr});
  toast("Disconnected "+addr);
  bleRefresh();
}
async function bleForget(addr, label){
  if(!(await confirmModal("Forget paired device "+label+"?"))) return;
  await jpost("/api/ble/forget",{addr});
  toast("Forgot "+label);
  bleRefresh();
}
async function bleSetKind(addr, kind){
  await jpost("/api/ble/type",{addr, kind});
  toast("Device mode set to "+kind);
  bleRefresh();
}
async function bleSetAuto(enabled){
  await jpost("/api/ble/auto",{enabled});
  toast("BLE auto-reconnect "+(enabled?"enabled":"disabled"));
}

/* ==================== FLIPPER .IR + IR MACRO SCHEDULER ================= */
let irFlipActiveFile="";
async function irLoadFlipper(){
  const el=$("#irFlipList"); if(!el) return;
  try{
    const r=await api("/api/ir/flipper");
    const files=r.files||[];
    el.innerHTML=files.length ? files.map(f=>`<div class="media-row">
      <span class="m-tag">.ir</span>
      <span class="m-name">${esc(f.name)}</span>
      <span class="muted" style="font-size:11.5px">${((f.size||0)/1024).toFixed(1)} KB</span>
      <button class="small primary" onclick="irOpenFlipper('${esc(f.name)}')">Load Signals</button>
      <button class="small danger" onclick="irDeleteFlipper('${esc(f.name)}')">Delete</button>
    </div>`).join("") : `<div class="muted" style="font-size:12.5px">No .ir files in /ir/ yet. Upload any Flipper Zero .ir file above.</div>`;
  }catch(e){ el.innerHTML=`<div class="muted">Failed to list .ir files</div>`; }
}
async function irUploadFlipper(){
  const inp=$("#irFlipFile");
  if(!inp||!inp.files||!inp.files[0]) return toast("Pick a .ir file first","err");
  const f=inp.files[0];
  const content=await f.text();
  try{
    const r=await jpost("/api/ir/flipper/upload",{name:f.name, content});
    if(r.ok){ toast("Uploaded "+f.name); inp.value=""; irLoadFlipper(); irOpenFlipper(f.name); }
    else toast(r.error||"Upload failed","err");
  }catch(e){ toast("Upload failed","err"); }
}
async function irOpenFlipper(name){
  irFlipActiveFile=name;
  const el=$("#irFlipSigs"); if(!el) return;
  el.innerHTML=`<span class="muted">Parsing ${esc(name)}...</span>`;
  try{
    const r=await api("/api/ir/flipper/signals?file="+encodeURIComponent(name));
    const sigs=r.signals||[];
    el.innerHTML=sigs.length
      ? `<div style="width:100%;font-size:12px;color:var(--muted);margin-bottom:4px"><b>${esc(name)}</b> (${sigs.length} signals):</div>` +
        sigs.map(s=>`<button class="small" title="${esc(s.type==='parsed'?s.protocol:(s.frequency+'Hz raw'))}" onclick="irSendFlipper('${esc(name)}','${esc(s.name)}')">${esc(s.name)}</button>`).join("")
      : `<span class="muted">No signals found in ${esc(name)}</span>`;
  }catch(e){ el.innerHTML=`<span class="muted">Parse error</span>`; }
}
async function irSendFlipper(file, signal){
  try{
    const r=await jpost("/api/ir/flipper/send",{file, signal});
    if(r.ok) toast(`IR Sent: ${signal}`);
    else toast(r.error||"IR send failed","err");
  }catch(e){ toast("IR send failed","err"); }
}
async function irDeleteFlipper(file){
  if(!confirm("Delete "+file+"?")) return;
  await fetch("/api/ir/flipper?file="+encodeURIComponent(file),{method:"DELETE"});
  toast("Deleted "+file);
  if(irFlipActiveFile===file){ irFlipActiveFile=""; const el=$("#irFlipSigs"); if(el) el.innerHTML=""; }
  irLoadFlipper();
}

async function syncDeviceClock(showToast=false){
  const epoch=Math.floor(Date.now()/1000);
  try{
    await jpost("/api/clock/sync",{epoch});
    if(showToast) toast("Device RTC synced to browser time");
    return true;
  }catch(e){ return false; }
}
async function irSchedLoad(){
  const el=$("#irSchedList"); if(!el) return;
  try{
    const r=await api("/api/sched");
    const ck=$("#irSchedClock");
    if(ck) ck.textContent = r.timeSynced ? ("RTC: "+new Date(r.now*1000).toLocaleTimeString()) : "RTC not synced (click Sync Clock)";
    const list=(r.entries||[]).map((e,i)=>({...e,_i:i})).filter(e=>(e.script||"").startsWith("IR:"));
    el.innerHTML=list.length ? list.map(e=>`<div class="media-row">
      <span class="m-tag">${e.intervalMin>0?`every ${e.intervalMin}m`:"once"}</span>
      <span class="m-name">${esc(e.script)}</span>
      <span class="muted" style="font-size:11.5px">${e.atEpoch?new Date(e.atEpoch*1000).toLocaleString():""}</span>
      <button class="small danger" onclick="irSchedDel(${e._i})">Delete</button>
    </div>`).join("") : `<div class="muted" style="font-size:12.5px">No scheduled IR macros.</div>`;
  }catch(e){}
}
async function irSchedAdd(){
  const spec=($("#irSchedSpec")?.value||"").trim();
  const intervalMin=+($("#irSchedInt")?.value||0);
  const atVal=$("#irSchedAt")?.value||"";
  const atEpoch=atVal?Math.floor(new Date(atVal).getTime()/1000):0;
  if(!spec.startsWith("IR:")) return toast("Spec must start with IR: (e.g. IR:TV:samsung:power)","err");
  if(intervalMin<=0 && atEpoch<=0) return toast("Set Repeat interval or One-Shot Date/Time","err");
  await syncDeviceClock(false);
  const r=await jpost("/api/sched",{script:spec, intervalMin, atEpoch});
  if(r.ok){ toast("Scheduled IR macro"); irSchedLoad(); }
  else toast(r.error||"Failed to schedule","err");
}
async function irSchedDel(idx){
  await fetch("/api/sched?idx="+idx,{method:"DELETE"});
  toast("Removed IR timer");
  irSchedLoad();
}

/* ================= BLE HID REMOTE + PASSIVE SCANNER ==================== */
async function bleRemRefresh(){
  const st=$("#bleRemStat"); if(!st) return;
  try{
    const s=await api("/api/ble/remote/status");
    st.innerHTML = s.connected
      ? `<span class="badge ok">Connected (${s.peers} host${s.peers>1?"s":""})</span> Ready to send wireless keys/mouse/clicker.`
      : `<span class="badge sb">Advertising as ${esc(s.deviceName||"LilyStrike-Plus")}</span> Pair from your laptop/phone/tablet Bluetooth settings.`;
  }catch(e){}
}
async function bleRemAct(action){
  try{
    const r=await jpost("/api/ble/remote/action",{action});
    if(!r.ok) toast(r.error||"No BLE host connected","err");
  }catch(e){ toast("No BLE host connected","err"); }
}
async function bleRemSendText(){
  const inp=$("#bleRemTxt"); if(!inp||!inp.value) return;
  try{
    const r=await jpost("/api/ble/remote/text",{text:inp.value});
    if(r.ok){ inp.value=""; toast("Sent over BLE"); }
    else toast(r.error||"No BLE host connected","err");
  }catch(e){ toast("No BLE host connected","err"); }
}
async function bleRemMove(dx,dy,wheel){
  try{ await jpost("/api/ble/remote/mouse",{buttons:0,dx,dy,wheel}); }catch(e){}
}

async function bleProxRefresh(){
  const st=$("#bleProxStat"), el=$("#bleProxList"); if(!st||!el) return;
  try{
    const s=await api("/api/ble/scanner/status");
    st.textContent = `${s.running?(s.continuous?"Monitoring continuously...":"Scanning..."):"Idle"} · ${(s.devices||[]).length} devices · ${s.totalPkts||0} adv packets · ${s.trackerHits||0} tracker alert(s)`;
    const devs=(s.devices||[]).slice().sort((a,b)=>(b.tracker-a.tracker)||(b.rssi-a.rssi));
    el.innerHTML=devs.length ? devs.map(d=>`<div class="media-row">
      <span class="m-tag" style="${d.tracker?'background:var(--err);color:#fff':''}">${esc(d.category||"BLE")}</span>
      <span class="m-name">${esc(d.name||d.addr)}</span>
      <span class="muted" style="font-size:11.5px">${esc(d.addr)} · <b>${d.rssi} dBm</b> (${esc(d.proximity)}) · seen ${d.seen}×</span>
    </div>`).join("") : `<div class="muted" style="font-size:12.5px">No BLE advertisements captured yet. Click Scan 6s or Continuous Monitor.</div>`;
  }catch(e){}
}
async function bleProxStart(continuous){
  const logToSd=!!$("#bleProxLogSd")?.checked;
  try{
    const r=await jpost("/api/ble/scanner/start",{duration:6, continuous, logToSd});
    if(r.ok){ toast(continuous?"Continuous BLE monitor started":"Passive BLE scan started"); bleProxRefresh(); }
    else toast(r.error||"Scanner busy","err");
  }catch(e){ toast("Scanner busy","err"); }
}
async function bleProxStop(){ await jpost("/api/ble/scanner/stop",{}); toast("BLE scanner stopped"); bleProxRefresh(); }
async function bleProxClear(){ await jpost("/api/ble/scanner/clear",{}); bleProxRefresh(); }
async function bleProxCsvDel(){
  if(!confirm("Delete /ble_scan.csv from SD?")) return;
  await fetch("/api/ble/scanner/csv",{method:"DELETE"});
  toast("CSV log wiped");
}

/* ========================= TOTP HARDWARE TOKEN ========================= */
let totpTimer=null;
function totpView(){
  $("#view").innerHTML=`<div class="setwrap">
    <div class="setcard"><h3>${icon("bolt")} Pocket TOTP Hardware Token (2FA)</h3>
      <p class="desc">Encrypted RFC 6238 TOTP authenticator stored in <code>/totp.enc</code>. Display live 6-digit codes + countdown bar on the built-in ST7735 screen or auto-type them into any PC via USB HID.</p>
      <div style="display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin-bottom:10px">
        <button class="small primary" onclick="syncDeviceClock(true).then(totpRefresh)">Sync Clock from Browser</button>
        <button class="small" onclick="totpDisplay(-1)">Clear Screen</button>
        <span id="totpClock" class="muted" style="font-size:12px"></span>
      </div>
      <div id="totpList" class="media-list"></div>
    </div>

    <div class="setcard"><h3>${icon("folder")} Add TOTP Account</h3>
      <label>Paste <code>otpauth://totp/...</code> URI (optional)<input id="totpUri" placeholder="otpauth://totp/GitHub:user?secret=JBSWY3DPEHPK3PXP&issuer=GitHub"></label>
      <div style="text-align:center;font-size:12px;color:var(--muted);margin:6px 0">— OR enter manually —</div>
      <div style="display:grid;grid-template-columns:1fr 1fr;gap:8px">
        <label>Account Name<input id="totpName" placeholder="user@example.com"></label>
        <label>Issuer<input id="totpIssuer" placeholder="GitHub / Google"></label>
      </div>
      <label>Base32 Secret Key<input id="totpSecret" placeholder="JBSWY3DPEHPK3PXP"></label>
      <button class="small primary" onclick="totpAdd()">Save Encrypted Account</button>
    </div>
  </div>`;
  syncDeviceClock(false).then(totpRefresh);
  totpTimer=setInterval(totpRefresh, 1000);
}
async function totpRefresh(){
  const el=$("#totpList"); if(!el) return;
  try{
    const r=await api("/api/totp");
    const ck=$("#totpClock");
    if(ck) ck.textContent = r.timeValid ? ("RTC synced: "+new Date(r.epoch*1000).toLocaleTimeString()) : "Clock not synced — click Sync Clock!";
    const accs=r.accounts||[];
    el.innerHTML=accs.length ? accs.map(a=>{
      const fmt=(a.code&&a.code.length===6)?(a.code.slice(0,3)+" "+a.code.slice(3)):(a.code||"------");
      const pct=a.period?Math.round((a.remaining/a.period)*100):0;
      const showing=(r.displayIdx===a.idx);
      return `<div class="media-row" style="flex-wrap:wrap">
        <div style="min-width:140px;flex:1">
          <div style="font-weight:600">${esc(a.issuer?`${a.issuer} (${a.name})`:a.name)}</div>
          <div style="font-family:monospace;font-size:22px;letter-spacing:2px;color:var(--accent)">${esc(fmt)} <span class="muted" style="font-size:12px">${a.remaining||0}s</span></div>
          <div style="height:4px;background:var(--border);border-radius:2px;overflow:hidden;margin-top:3px"><div style="height:100%;width:${pct}%;background:${a.remaining<=5?'var(--err)':'var(--accent)'};transition:width .5s"></div></div>
        </div>
        <div style="display:flex;gap:6px;flex-wrap:wrap">
          <button class="small ${showing?'primary':''}" onclick="totpDisplay(${showing?-1:a.idx})">${showing?'On Screen ✓':'Show on Screen'}</button>
          <button class="small primary" onclick="totpType(${a.idx})">Type USB</button>
          <button class="small danger" onclick="totpDel(${a.idx})">Delete</button>
        </div>
      </div>`;
    }).join("") : `<div class="muted" style="font-size:12.5px">No TOTP accounts yet. Add one below.</div>`;
  }catch(e){}
}
async function totpAdd(){
  const uri=($("#totpUri")?.value||"").trim();
  const payload = uri
    ? {uri}
    : {name:($("#totpName")?.value||"").trim(), issuer:($("#totpIssuer")?.value||"").trim(), secret:($("#totpSecret")?.value||"").trim()};
  try{
    const r=await jpost("/api/totp", payload);
    if(r.ok){
      toast("TOTP account saved");
      ["#totpUri","#totpName","#totpIssuer","#totpSecret"].forEach(s=>{ const i=$(s); if(i) i.value=""; });
      totpRefresh();
    } else toast(r.error||"Failed to add account","err");
  }catch(e){ toast("Failed to add account","err"); }
}
async function totpDisplay(idx){
  await jpost("/api/totp/display",{idx});
  toast(idx<0?"Cleared TOTP screen":"Showing live TOTP on display");
  totpRefresh();
}
async function totpType(idx){
  const r=await jpost("/api/totp/type",{idx});
  if(r.ok) toast("Typed TOTP code via USB HID");
  else toast(r.error||"Failed to type code","err");
}
async function totpDel(idx){
  if(!confirm("Delete this TOTP account?")) return;
  await fetch("/api/totp?idx="+idx,{method:"DELETE"});
  totpRefresh();
}

/* ==================== SERIAL-TO-WEBSOCKET BRIDGE ======================= */
function serialView(){
  $("#view").innerHTML=`<div class="setwrap">
    <div class="setcard"><h3>${icon("keyboard")} Serial-to-WebSocket Bridge (UART / USB-CDC)</h3>
      <p class="desc">Use LilyStrike as a pocket wireless serial monitor for Raspberry Pis, ESP32s, routers, or microcontrollers. Live stream arrives over WebSocket.</p>
      <div style="display:grid;grid-template-columns:repeat(auto-fit,minmax(120px,1fr));gap:8px;margin-bottom:8px">
        <label>Port<select id="serMode"><option value="uart">Hardware UART (Serial1)</option><option value="usb">USB-CDC (Serial)</option></select></label>
        <label>Baud<select id="serBaud"><option>9600</option><option>19200</option><option>38400</option><option>57600</option><option selected>115200</option><option>230400</option><option>460800</option><option>921600</option></select></label>
        <label>RX GPIO<input id="serRx" type="number" min="0" max="48" value="44"></label>
        <label>TX GPIO<input id="serTx" type="number" min="0" max="48" value="43"></label>
      </div>
      <div style="display:flex;gap:8px;flex-wrap:wrap;align-items:center;margin-bottom:8px">
        <button class="small primary" onclick="serStart()">Start Bridge</button>
        <button class="small danger" onclick="serStop()">Stop</button>
        <button class="small" onclick="serClear()">Clear Console</button>
        <span id="serStat" class="muted" style="font-size:12px;margin-left:auto">Idle</span>
      </div>
      <pre id="serOut" style="height:280px;overflow:auto;background:var(--bg);border:1px solid var(--border);border-radius:6px;padding:10px;font-family:monospace;font-size:12px;white-space:pre-wrap;margin:0 0 8px"></pre>
      <div style="display:flex;gap:8px;align-items:center">
        <input id="serIn" placeholder="Type command to send over serial..." style="flex:1" onkeydown="if(event.key==='Enter')serSend()">
        <label style="display:flex;align-items:center;gap:4px;font-size:12px;white-space:nowrap"><input type="checkbox" id="serNl" checked style="width:auto"> CR+LF</label>
        <button class="small primary" onclick="serSend()">Send</button>
      </div>
    </div>
  </div>`;
  serLoadStatus();
}
async function serLoadStatus(){
  try{
    const s=await api("/api/serial/status");
    const st=$("#serStat"), out=$("#serOut");
    if($("#serMode")) $("#serMode").value=s.mode||"uart";
    if($("#serBaud")) $("#serBaud").value=String(s.baud||115200);
    if($("#serRx"))   $("#serRx").value=s.rxPin??44;
    if($("#serTx"))   $("#serTx").value=s.txPin??43;
    if(st) st.textContent=s.active?`Active (${s.mode.toUpperCase()} @ ${s.baud}) · RX ${s.rxBytes}B / TX ${s.txBytes}B`:"Stopped";
    if(out && s.buffer){ out.textContent=s.buffer; out.scrollTop=out.scrollHeight; }
  }catch(e){}
}
async function serStart(){
  const r=await jpost("/api/serial/start",{
    mode:$("#serMode").value, baud:+$("#serBaud").value,
    rxPin:+$("#serRx").value, txPin:+$("#serTx").value
  });
  if(r.active){ toast("Serial bridge started"); serLoadStatus(); }
  else toast(r.error||"Failed to start","err");
}
async function serStop(){ await jpost("/api/serial/stop",{}); toast("Serial bridge stopped"); serLoadStatus(); }
async function serSend(){
  const inp=$("#serIn"); if(!inp) return;
  const r=await jpost("/api/serial/send",{data:inp.value, newline:!!$("#serNl")?.checked});
  if(r.ok) inp.value="";
  else toast(r.error||"Start bridge first","err");
}
async function serClear(){
  await jpost("/api/serial/clear",{});
  const out=$("#serOut"); if(out) out.textContent="";
}

/* ============================== ROUTER ================================ */
const NAV=[
 ["tools","BadUSB","bolt"],["files","Files","folder"],
 ["ir","IR Remote","ir"],["display","Display","display"],
 ["bluetooth","Bluetooth","ble"],["totp","TOTP Token","bolt"],
 ["serial","Serial Console","keyboard"],
 ["wifiscan","WiFi Tools","wifi"],
 ["deauth","Deauth","deauth"],
 ["control","Live Control","keyboard"],["evilap","EvilAP","antenna"],
 ["reference","Reference","book"],["status","Status","gauge"],
 ["settings","Settings","gear"],
];
function toggleMobNav(){ document.body.classList.toggle("nav-open"); }
function closeMobNav(){ document.body.classList.remove("nav-open"); }
function buildNav(){
  $("#nav").innerHTML = NAV.map(([h,label,ic])=>
    `<a href="#${h}" data-h="${h}" onclick="closeMobNav()">${icon(ic)} ${label}</a>`).join("")
    // Logout as a proper menu item (was a 12px muted link in the sidebar
    // footer nobody could find).
    + `<div style="height:1px;background:var(--border);margin:10px 10px 4px"></div>`
    + `<a href="#" id="logout" style="color:var(--err)">${icon("logout")} Logout</a>`;
}
function route(){
  clearInterval(statusTimer); clearInterval(evilTimer); clearInterval(ctrlTimer); clearInterval(irTimer); clearInterval(bleTimer); clearInterval(cloudOtaTimer); clearInterval(totpTimer); clearInterval(dispTimer);
  detachPhysKb();
  const h=(location.hash||"#tools").slice(1);
  document.querySelectorAll("#nav a").forEach(a=>a.classList.toggle("active",a.dataset.h===h));
  const navEntry=NAV.find(([id])=>id===h)||NAV[0];
  const mt=$("#mobTitle"); if(mt && navEntry) mt.textContent=navEntry[1];
  closeMobNav();
  if(h==="files")filesView();
  else if(h==="ir")irView();
  else if(h==="display")displayView();
  else if(h==="bluetooth")bluetoothView();
  else if(h==="totp")totpView();
  else if(h==="serial")serialView();
  else if(h==="wifiscan")wifiscanView();
  else if(h==="deauth")deauthView();
  else if(h==="control")controlView();
  else if(h==="evilap")evilapView();
  else if(h==="reference")refView();
  else if(h==="status")statusView();
  else if(h==="settings")settingsView();
  else toolsView();
}
window.onhashchange=route;
document.addEventListener("click", async e => {
  // logout is re-rendered by buildNav() on every view switch -> use delegation
  const t = e.target.closest && e.target.closest("#logout");
  if (!t) return;
  e.preventDefault();
  try { await jpost("/api/logout", {}); } catch {}
  location.href = "/login.html";
});

/* -------------------------------- boot --------------------------------- */
initTheme();
buildNav();
route();
checkEula();
syncThemeFromDevice();
api("/api/status").then(s=>{
  if(s.fw){ $("#brandVer").textContent="v"+s.fw; $("#footVer").textContent=FW_FOOT; }
}).catch(()=>{});
const FW_FOOT="LilyStrike — for authorized testing only";

/* ---- WebSocket live link (push) ----
   The device pushes {"e":"status","d":{...}} every 2s and {"e":"log","d":"..."}
   on every log line. Replaces most polling; REST stays as fallback. */
let ws=null, wsBackoff=1000, lastStatus=null;
function wsSetDot(up){
  const d=$("#wsDot"); if(!d)return;
  d.style.background=up?"var(--accent)":"#555";
  d.style.boxShadow=up?"var(--glow)":"none";
}
function handleStatus(s){
  lastStatus=s;
  const badge=$("#hdrState");
  if(badge){
    const st=s.scriptState==="RUNNING"?["run","Running"]:s.scriptState==="FINISHED"?["fin","Finished"]:["sb","Standby"];
    badge.className="badge "+st[0];
    badge.textContent=s.scriptState==="RUNNING"&&s.scriptName?s.scriptName:st[1];
  }
  const ram=$("#hdrRam");
  if(ram){const ps=s.psramFree>0?` (+${s.psramFree>=1048576?(s.psramFree/1048576).toFixed(1)+'MB':((s.psramFree/1024)|0)+'KB'})`:'';ram.textContent=`RAM ${(s.heap/1024).toFixed(0)}KB${ps}`;}
  const net=$("#hdrNet");
  if(net) net.textContent=s.netConnected?`STA: ${s.netSsid} (${s.netIp})`:"STA: not connected";
  if(location.hash==="#status"&&$("#statT")) applyStatus(s);
}
function wsInit(){
  try{ ws=new WebSocket(`ws://${location.host}/ws`); }catch(e){ return; }
  ws.onopen=()=>{ wsBackoff=1000; wsSetDot(true); };
  ws.onmessage=(m)=>{
    try{
      const msg=JSON.parse(m.data);
      if(msg.e==="status") handleStatus(msg.d);
      else if(msg.e==="log"){
        const lg=$("#logOut");
        if(lg){ lg.textContent+=msg.d+"\n"; lg.scrollTop=lg.scrollHeight; }
      }
      else if(msg.e==="serial" && msg.d){
        const out=$("#serOut");
        if(out){
          out.textContent+=(msg.d.data||"");
          if(out.textContent.length>16384) out.textContent=out.textContent.slice(-12288);
          out.scrollTop=out.scrollHeight;
        }
        const st=$("#serStat");
        if(st && msg.d.rxBytes!==undefined){
          st.textContent=`Active · RX ${msg.d.rxBytes}B / TX ${msg.d.txBytes}B`;
        }
      }
    }catch(e){}
  };
  ws.onclose=()=>{ wsSetDot(false); setTimeout(wsInit, wsBackoff); wsBackoff=Math.min(wsBackoff*2,15000); };
  ws.onerror=()=>{ try{ws.close();}catch(e){} };
}
document.addEventListener("DOMContentLoaded", wsInit);

// ============================================================================
// gifopt.js - Self-contained offline GIF89a decoder & 3-mode re-encoder
// Generates 3 variants on upload without external dependencies or HTTPS:
//   0: High Framerate (_fps.gif) - compact resolution, 64 colors, full FPS
//   1: Balanced       (_mid.gif) - medium resolution, 128 colors
//   2: High Quality   (_hq.gif)  - native 160x80 max, 256 colors + dithering
// ============================================================================
(function(global){
"use strict";

function lzwDecode(data, minCodeSize, pixelCount){
  const clearCode = 1 << minCodeSize;
  const eoiCode   = clearCode + 1;
  let codeSize = minCodeSize + 1;
  let nextCode = eoiCode + 1;

  const prefix = new Int32Array(4096);
  const suffix = new Uint8Array(4096);
  const stack  = new Uint8Array(4096);
  for(let i = 0; i < clearCode; i++){ prefix[i] = -1; suffix[i] = i; }

  const out = new Uint8Array(pixelCount);
  let outPos = 0, bitPos = 0, prevCode = -1, firstChar = 0;
  const totalBits = data.length * 8;

  function readCode(){
    if(bitPos + codeSize > totalBits) return eoiCode;
    let code = 0;
    for(let b = 0; b < codeSize; b++){
      const bp = bitPos + b;
      if((data[bp >> 3] >> (bp & 7)) & 1) code |= (1 << b);
    }
    bitPos += codeSize;
    return code;
  }

  while(outPos < pixelCount){
    const code = readCode();
    if(code === eoiCode) break;
    if(code === clearCode){
      codeSize = minCodeSize + 1;
      nextCode = eoiCode + 1;
      prevCode = -1;
      continue;
    }
    if(prevCode === -1){
      if(code < clearCode){
        out[outPos++] = suffix[code];
        prevCode = code;
        firstChar = code;
      }
      continue;
    }
    let inCode = code, sp = 0;
    if(code >= nextCode){
      stack[sp++] = firstChar;
      inCode = prevCode;
    }
    while(inCode >= clearCode && sp < 4096){
      stack[sp++] = suffix[inCode];
      inCode = prefix[inCode];
    }
    firstChar = suffix[inCode] || 0;
    stack[sp++] = firstChar;
    while(sp > 0 && outPos < pixelCount) out[outPos++] = stack[--sp];

    if(nextCode < 4096){
      prefix[nextCode] = prevCode;
      suffix[nextCode] = firstChar;
      nextCode++;
      if(nextCode === (1 << codeSize) && codeSize < 12) codeSize++;
    }
    prevCode = code;
  }
  return out;
}

function decodeGif(bytes){
  let p = 0;
  const u8 = () => bytes[p++];
  const u16 = () => { const v = bytes[p] | (bytes[p+1] << 8); p += 2; return v; };
  if(bytes.length < 13 || bytes[0] !== 0x47 || bytes[1] !== 0x49 || bytes[2] !== 0x46)
    throw new Error("Not a GIF file");
  p = 6;
  const width = u16(), height = u16();
  const packed = u8();
  u8(); u8(); // bgIndex, pixelAspect
  let gct = null;
  if(packed & 0x80){
    const sz = 3 * (1 << ((packed & 7) + 1));
    gct = bytes.subarray(p, p + sz);
    p += sz;
  }

  const canvas = new Uint8ClampedArray(width * height * 4);
  // Start with opaque black background
  for(let i = 3; i < canvas.length; i += 4) canvas[i] = 255;

  let disposal = 0, hasTrans = false, transIdx = -1, delayCs = 8;
  const frames = [];

  function readSubBlocks(){
    const chunks = [];
    let total = 0;
    while(p < bytes.length){
      const len = u8();
      if(!len) break;
      chunks.push(bytes.subarray(p, p + len));
      total += len;
      p += len;
    }
    const res = new Uint8Array(total);
    let off = 0;
    for(const c of chunks){ res.set(c, off); off += c.length; }
    return res;
  }

  while(p < bytes.length){
    const intro = u8();
    if(intro === 0x3B) break; // Trailer
    if(intro === 0x21){       // Extension
      const label = u8();
      if(label === 0xF9){
        const blkSz = u8();
        const gcePacked = u8();
        disposal = (gcePacked >> 2) & 7;
        hasTrans = !!(gcePacked & 1);
        delayCs  = u16();
        transIdx = u8();
        if(blkSz > 4) p += (blkSz - 4);
        u8(); // block terminator
      } else {
        readSubBlocks();
      }
      continue;
    }
    if(intro === 0x2C){       // Image Descriptor
      const left = u16(), top = u16(), fw = u16(), fh = u16();
      const imgPacked = u8();
      let ct = gct;
      if(imgPacked & 0x80){
        const sz = 3 * (1 << ((imgPacked & 7) + 1));
        ct = bytes.subarray(p, p + sz);
        p += sz;
      }
      const interlaced = !!(imgPacked & 0x40);
      const minCodeSize = u8();
      const lzwData = readSubBlocks();
      const indices = lzwDecode(lzwData, minCodeSize, fw * fh);

      let prevBackup = null;
      if(disposal === 3) prevBackup = new Uint8ClampedArray(canvas);

      const passStart = [0, 4, 2, 1], passStep = [8, 8, 4, 2];
      let srcRow = 0;
      const drawRow = (dy) => {
        const cy = top + dy;
        if(cy >= 0 && cy < height && ct){
          const rowOff = srcRow * fw;
          for(let dx = 0; dx < fw; dx++){
            const cx = left + dx;
            if(cx < 0 || cx >= width) continue;
            const idx = indices[rowOff + dx];
            if(hasTrans && idx === transIdx) continue;
            const ci = idx * 3;
            const di = (cy * width + cx) * 4;
            canvas[di]     = ct[ci];
            canvas[di + 1] = ct[ci + 1];
            canvas[di + 2] = ct[ci + 2];
            canvas[di + 3] = 255;
          }
        }
        srcRow++;
      };

      if(interlaced){
        for(let pass = 0; pass < 4; pass++)
          for(let dy = passStart[pass]; dy < fh; dy += passStep[pass]) drawRow(dy);
      } else {
        for(let dy = 0; dy < fh; dy++) drawRow(dy);
      }

      frames.push({
        rgba: new Uint8ClampedArray(canvas),
        delayMs: Math.max(20, (delayCs > 0 ? delayCs : 8) * 10)
      });

      if(disposal === 2){
        for(let dy = 0; dy < fh; dy++){
          const cy = top + dy;
          if(cy < 0 || cy >= height) continue;
          for(let dx = 0; dx < fw; dx++){
            const cx = left + dx;
            if(cx < 0 || cx >= width) continue;
            const di = (cy * width + cx) * 4;
            canvas[di] = 0; canvas[di+1] = 0; canvas[di+2] = 0; canvas[di+3] = 255;
          }
        }
      } else if(disposal === 3 && prevBackup){
        canvas.set(prevBackup);
      }
      disposal = 0; hasTrans = false; transIdx = -1; delayCs = 8;
    }
  }
  if(!frames.length) throw new Error("No frames decoded");
  return { width, height, frames };
}

// Build fast color palettes (64, 128, or 256 colors)
function buildPalette(numColors){
  const pal = new Uint8Array(numColors * 3);
  if(numColors === 64){
    // 4 x 4 x 4 RGB cube
    let k = 0;
    for(let r = 0; r < 4; r++)
      for(let g = 0; g < 4; g++)
        for(let b = 0; b < 4; b++){
          pal[k++] = Math.round(r * 255 / 3);
          pal[k++] = Math.round(g * 255 / 3);
          pal[k++] = Math.round(b * 255 / 3);
        }
    return { pal, mode: 64 };
  }
  if(numColors === 128){
    // 5 x 5 x 5 = 125 RGB cube + 3 grays
    let k = 0;
    for(let r = 0; r < 5; r++)
      for(let g = 0; g < 5; g++)
        for(let b = 0; b < 5; b++){
          pal[k++] = Math.round(r * 255 / 4);
          pal[k++] = Math.round(g * 255 / 4);
          pal[k++] = Math.round(b * 255 / 4);
        }
    const grays = [42, 128, 212];
    for(const v of grays){ pal[k++] = v; pal[k++] = v; pal[k++] = v; }
    return { pal, mode: 128 };
  }
  // 256: 6 x 6 x 6 = 216 RGB cube + 40 grayscale levels
  let k = 0;
  for(let r = 0; r < 6; r++)
    for(let g = 0; g < 6; g++)
      for(let b = 0; b < 6; b++){
        pal[k++] = Math.round(r * 255 / 5);
        pal[k++] = Math.round(g * 255 / 5);
        pal[k++] = Math.round(b * 255 / 5);
      }
  for(let i = 0; i < 40; i++){
    const v = Math.round((i + 1) * 255 / 41);
    pal[k++] = v; pal[k++] = v; pal[k++] = v;
  }
  return { pal, mode: 256 };
}

const BAYER2 = [ -12, 4, 12, -4 ];

function quantizeFrame(rgba, w, h, palInfo, dither){
  const idx = new Uint8Array(w * h);
  const mode = palInfo.mode;
  const steps = (mode === 64) ? 3 : (mode === 128 ? 4 : 5);
  const mul = steps + 1;
  for(let y = 0; y < h; y++){
    const row = y * w;
    for(let x = 0; x < w; x++){
      const p = (row + x) * 4;
      const d = dither ? BAYER2[((y & 1) << 1) | (x & 1)] : 0;
      const r = Math.max(0, Math.min(255, rgba[p]     + d));
      const g = Math.max(0, Math.min(255, rgba[p + 1] + d));
      const b = Math.max(0, Math.min(255, rgba[p + 2] + d));
      const ri = Math.round(r * steps / 255);
      const gi = Math.round(g * steps / 255);
      const bi = Math.round(b * steps / 255);
      idx[row + x] = (ri * mul + gi) * mul + bi;
    }
  }
  return idx;
}

// Fast area/bilinear downscaler (no cropping, pure JS so it works in Node & browser)
function scaleRgba(src, sw, sh, dw, dh){
  if(sw === dw && sh === dh) return src;
  const dst = new Uint8ClampedArray(dw * dh * 4);
  const xRatio = sw / dw, yRatio = sh / dh;
  for(let dy = 0; dy < dh; dy++){
    const sy0 = Math.floor(dy * yRatio);
    const sy1 = Math.min(sh, Math.max(sy0 + 1, Math.ceil((dy + 1) * yRatio)));
    for(let dx = 0; dx < dw; dx++){
      const sx0 = Math.floor(dx * xRatio);
      const sx1 = Math.min(sw, Math.max(sx0 + 1, Math.ceil((dx + 1) * xRatio)));
      let r = 0, g = 0, b = 0, cnt = 0;
      for(let sy = sy0; sy < sy1; sy++){
        const ro = sy * sw;
        for(let sx = sx0; sx < sx1; sx++){
          const si = (ro + sx) * 4;
          r += src[si]; g += src[si+1]; b += src[si+2]; cnt++;
        }
      }
      const di = (dy * dw + dx) * 4;
      dst[di]     = (r / cnt) | 0;
      dst[di + 1] = (g / cnt) | 0;
      dst[di + 2] = (b / cnt) | 0;
      dst[di + 3] = 255;
    }
  }
  return dst;
}

function lzwEncode(indices, minCodeSize){
  const clearCode = 1 << minCodeSize;
  const eoiCode   = clearCode + 1;
  let codeSize = minCodeSize + 1;
  let nextCode = eoiCode + 1;

  // Flat hash table for fast LZW dictionary (avoids GC pressure)
  const HSIZE = 8192;
  const hKey = new Int32Array(HSIZE);
  const hVal = new Int16Array(HSIZE);
  hKey.fill(-1);

  const bytes = [];
  let bitBuf = 0, bitCnt = 0;
  function emit(code){
    bitBuf |= (code << bitCnt);
    bitCnt += codeSize;
    while(bitCnt >= 8){
      bytes.push(bitBuf & 0xFF);
      bitBuf >>= 8;
      bitCnt -= 8;
    }
  }

  emit(clearCode);
  let prefix = indices[0];
  for(let i = 1; i < indices.length; i++){
    const k = indices[i];
    const key = (prefix << 8) | k;
    let h = ((prefix << 5) ^ k) & (HSIZE - 1);
    let found = -1;
    while(hKey[h] !== -1){
      if(hKey[h] === key){ found = hVal[h]; break; }
      h = (h + 1) & (HSIZE - 1);
    }
    if(found !== -1){
      prefix = found;
    } else {
      emit(prefix);
      if(nextCode < 4096){
        hKey[h] = key;
        hVal[h] = nextCode++;
        if(nextCode > (1 << codeSize) && codeSize < 12) codeSize++;
      } else {
        emit(clearCode);
        hKey.fill(-1);
        codeSize = minCodeSize + 1;
        nextCode = eoiCode + 1;
      }
      prefix = k;
    }
  }
  emit(prefix);
  emit(eoiCode);
  if(bitCnt > 0) bytes.push(bitBuf & 0xFF);
  return bytes;
}

function encodeGif(w, h, palInfo, frames){
  const colorBits = (palInfo.mode === 64) ? 6 : (palInfo.mode === 128 ? 7 : 8);
  const out = [];
  const push16 = (v) => { out.push(v & 0xFF, (v >> 8) & 0xFF); };

  // Header: GIF89a
  out.push(0x47,0x49,0x46,0x38,0x39,0x61);
  // Logical Screen Descriptor
  push16(w); push16(h);
  out.push(0x80 | ((colorBits - 1) << 4) | (colorBits - 1), 0, 0);
  // Global Color Table
  for(let i = 0; i < palInfo.pal.length; i++) out.push(palInfo.pal[i]);
  // NETSCAPE2.0 infinite loop extension
  out.push(0x21, 0xFF, 11,
    0x4E,0x45,0x54,0x53,0x43,0x41,0x50,0x45,0x32,0x2E,0x30,
    3, 1, 0, 0, 0);

  for(const fr of frames){
    const delayCs = Math.max(2, Math.min(600, Math.round(fr.delayMs / 10)));
    // Graphic Control Extension
    out.push(0x21, 0xF9, 4, 0);
    push16(delayCs);
    out.push(0, 0);
    // Image Descriptor
    out.push(0x2C);
    push16(0); push16(0); push16(w); push16(h);
    out.push(0);
    // LZW Image Data
    out.push(colorBits);
    const lzw = lzwEncode(fr.indices, colorBits);
    for(let off = 0; off < lzw.length; off += 255){
      const chunk = Math.min(255, lzw.length - off);
      out.push(chunk);
      for(let j = 0; j < chunk; j++) out.push(lzw[off + j]);
    }
    out.push(0); // block terminator
  }
  out.push(0x3B); // Trailer
  return new Uint8Array(out);
}

// Frame thinning with accurate delay preservation so playback speed never drifts
function selectFrames(frames, minIntervalMs, maxFrames){
  if(frames.length <= 1) return frames;
  const out = [];
  let acc = 0;
  for(let i = 0; i < frames.length; i++){
    acc += frames[i].delayMs;
    if(!out.length || acc >= minIntervalMs || i === frames.length - 1){
      if(out.length) out[out.length - 1].delayMs = Math.max(20, acc);
      out.push({ rgba: frames[i].rgba, delayMs: frames[i].delayMs });
      acc = 0;
    }
  }
  // If still above maxFrames, thin evenly
  if(out.length > maxFrames){
    const step = out.length / maxFrames;
    const thinned = [];
    for(let i = 0; i < maxFrames; i++){
      const s = Math.floor(i * step);
      const e = Math.min(out.length, Math.floor((i + 1) * step));
      let d = 0;
      for(let k = s; k < e; k++) d += out[k].delayMs;
      thinned.push({ rgba: out[s].rgba, delayMs: Math.max(20, d) });
    }
    return thinned;
  }
  return out;
}

function buildGifVariantsFromBytes(bytes, origName){
  const dec = decodeGif(bytes);
  const base = origName.replace(/\.gif$/i, "").replace(/_(fps|mid|hq)$/i, "");
  const landscape = dec.width >= dec.height;

  const presets = [
    { id: "fps", label: "High Framerate", suffix: "_fps.gif",
      maxW: landscape ? 80 : 40,   maxH: landscape ? 40 : 80,
      colors: 64,  dither: false, minInterval: 20, maxFrames: 180 },
    { id: "mid", label: "Balanced",       suffix: "_mid.gif",
      maxW: landscape ? 120 : 60,  maxH: landscape ? 60 : 120,
      colors: 128, dither: true,  minInterval: 35, maxFrames: 120 },
    { id: "hq",  label: "High Quality",   suffix: "_hq.gif",
      maxW: landscape ? 160 : 80,  maxH: landscape ? 80 : 160,
      colors: 256, dither: true,  minInterval: 60, maxFrames: 80  },
  ];

  return presets.map(pr => {
    const sc = Math.min(1, pr.maxW / dec.width, pr.maxH / dec.height);
    const dw = Math.max(1, Math.round(dec.width * sc));
    const dh = Math.max(1, Math.round(dec.height * sc));
    const palInfo = buildPalette(pr.colors);
    const picked = selectFrames(dec.frames, pr.minInterval, pr.maxFrames);
    const encFrames = picked.map(fr => ({
      indices: quantizeFrame(scaleRgba(fr.rgba, dec.width, dec.height, dw, dh), dw, dh, palInfo, pr.dither),
      delayMs: fr.delayMs
    }));
    const gifBytes = encodeGif(dw, dh, palInfo, encFrames);
    return {
      id: pr.id,
      label: pr.label,
      name: base + pr.suffix,
      width: dw,
      height: dh,
      frameCount: encFrames.length,
      bytes: gifBytes
    };
  });
}

async function encodeGifModes(file){
  const buf = await file.arrayBuffer();
  const variants = buildGifVariantsFromBytes(new Uint8Array(buf), file.name);
  return variants.map(v => ({
    id: v.id,
    label: v.label,
    name: v.name,
    width: v.width,
    height: v.height,
    frameCount: v.frameCount,
    blob: new Blob([v.bytes], { type: "image/gif" })
  }));
}

global.GifOpt = { decodeGif, buildGifVariantsFromBytes, encodeGifModes };
})(typeof window !== "undefined" ? window : globalThis);

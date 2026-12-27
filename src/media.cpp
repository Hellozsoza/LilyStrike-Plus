// ============================================================================
// media.cpp - PNG, JPG, and animated GIF decoder + renderer for ST7735
// ============================================================================
#include "media.h"
#include "hw.h"
#include "config.h"
#include <SD_MMC.h>
#include <LittleFS.h>
#include <PNGdec.h>
#include <JPEGDEC.h>
#ifdef INTELSHORT
#undef INTELSHORT
#endif
#ifdef INTELLONG
#undef INTELLONG
#endif
#include <AnimatedGIF.h>
#include <esp_heap_caps.h>
#include <new>

extern void sdLock();
extern void sdUnlock();

namespace media {

static String s_currentPath;
static String s_lastError;
static volatile bool s_gifStop = false;
static volatile bool s_gifRunning = false;
static TaskHandle_t s_gifTask = nullptr;

// Helper: use fast internal DRAM first (keeping 32 KB headroom for WiFi/BLE/DMA),
// and overflow cleanly into PSRAM when DRAM is not enough.
static void* mediaAlloc(size_t bytes) {
    static constexpr size_t DRAM_RESERVE = 32 * 1024;
    void* p = nullptr;
    size_t freeDram = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (freeDram > bytes + DRAM_RESERVE) {
        p = heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
#if defined(BOARD_HAS_PSRAM)
    if (!p && psramFound()) {
        p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
#endif
    if (!p) p = malloc(bytes);
    return p;
}

static size_t maxMediaBytes() {
#if defined(BOARD_HAS_PSRAM)
    if (psramFound()) return 2 * 1024 * 1024;   // 2 MB max on 8MB PSRAM
#endif
    return 120 * 1024;                           // 120 KB max without PSRAM
}

bool isImageFile(const String& name) {
    String lo = name;
    lo.toLowerCase();
    return lo.endsWith(".png") || lo.endsWith(".jpg") ||
           lo.endsWith(".jpeg") || lo.endsWith(".gif");
}

void init() {
    if (hw::sdMount()) {
        sdLock();
        if (!SD_MMC.exists("/media")) SD_MMC.mkdir("/media");
        sdUnlock();
    }
    if (LittleFS.begin(false)) {
        if (!LittleFS.exists("/media")) LittleFS.mkdir("/media");
    }
}

void stop() {
    if (s_gifRunning || s_gifTask) {
        s_gifStop = true;
        uint32_t t0 = millis();
        while (s_gifRunning && millis() - t0 < 1500) {
            delay(10);
        }
    }
    s_gifStop = false;
}

void clearCurrent() {
    stop();
    s_currentPath = "";
}

bool isPlaying()     { return s_gifRunning; }
String currentPath() { return s_currentPath; }
String lastError()   { return s_lastError; }

// Read file from SD_MMC or LittleFS (prefix "lfs:" forces LittleFS).
static uint8_t* loadFileBytes(const String& path, size_t& outLen) {
    outLen = 0;
    bool useLfs = path.startsWith("lfs:");
    String fsPath = useLfs ? path.substring(4) : path;
    if (!fsPath.startsWith("/")) fsPath = "/media/" + fsPath;

    File f;
    bool lockedSd = false;
    if (useLfs) {
        f = LittleFS.open(fsPath, FILE_READ);
    } else if (hw::sdMount()) {
        sdLock();
        lockedSd = true;
        f = SD_MMC.open(fsPath, FILE_READ);
        if (!f && LittleFS.exists(fsPath)) {
            sdUnlock();
            lockedSd = false;
            f = LittleFS.open(fsPath, FILE_READ);
        }
    } else {
        f = LittleFS.open(fsPath, FILE_READ);
    }

    if (!f || f.isDirectory()) {
        if (f) f.close();
        if (lockedSd) sdUnlock();
        s_lastError = "File not found: " + path;
        return nullptr;
    }

    size_t sz = f.size();
    size_t limit = maxMediaBytes();
    if (sz == 0 || sz > limit) {
        f.close();
        if (lockedSd) sdUnlock();
        s_lastError = (sz == 0) ? "Empty file" : ("File too large (max " + String(limit / 1024) + " KB)");
        return nullptr;
    }

    uint8_t* buf = (uint8_t*)mediaAlloc(sz);
    if (!buf) {
        f.close();
        if (lockedSd) sdUnlock();
        s_lastError = "Out of memory (" + String(sz) + " B)";
        return nullptr;
    }

    size_t got = f.read(buf, sz);
    f.close();
    if (lockedSd) sdUnlock();
    if (got != sz) {
        free(buf);
        s_lastError = "Short read";
        return nullptr;
    }
    outLen = sz;
    return buf;
}

// Compute aspect-ratio-preserving centered destination rectangle inside scrW x scrH.
struct FitRect {
    int dstX, dstY, dstW, dstH;
    int srcW, srcH;
};

static FitRect computeFit(int srcW, int srcH, int scrW, int scrH) {
    FitRect r{0, 0, scrW, scrH, srcW, srcH};
    if (srcW <= 0 || srcH <= 0) return r;
    if ((int64_t)srcW * scrH > (int64_t)scrW * srcH) {
        // Image is wider than screen -> fit width
        r.dstW = scrW;
        r.dstH = max(1, (int)((int64_t)srcH * scrW / srcW));
    } else {
        // Image is taller than screen -> fit height
        r.dstH = scrH;
        r.dstW = max(1, (int)((int64_t)srcW * scrH / srcH));
    }
    r.dstX = (scrW - r.dstW) / 2;
    r.dstY = (scrH - r.dstH) / 2;
    return r;
}

// Scale an entire RGB565 source canvas into the screen framebuffer and draw it.
static void blitScaledToScreen(const uint16_t* src, int srcW, int srcH,
                               uint16_t* fb, int scrW, int scrH) {
    memset(fb, 0, (size_t)scrW * scrH * sizeof(uint16_t));
    FitRect fit = computeFit(srcW, srcH, scrW, scrH);
    for (int dy = 0; dy < fit.dstH; dy++) {
        int sy = (int)((int64_t)dy * srcH / fit.dstH);
        if (sy >= srcH) sy = srcH - 1;
        const uint16_t* sRow = src + (size_t)sy * srcW;
        uint16_t* dRow = fb + (size_t)(fit.dstY + dy) * scrW + fit.dstX;
        for (int dx = 0; dx < fit.dstW; dx++) {
            int sx = (int)((int64_t)dx * srcW / fit.dstW);
            if (sx >= srcW) sx = srcW - 1;
            dRow[dx] = sRow[sx];
        }
    }
    if (hw::tft) {
        hw::tftLock();
        hw::tft->drawRGBBitmap(0, 0, fb, scrW, scrH);
        hw::tftUnlock();
    }
}

// ============================================================================
// PNG Decoder (PNGdec)
// ============================================================================
struct PngCtx {
    PNG*      png;
    uint16_t* fb;
    uint16_t* lineBuf;
    int       scrW, scrH;
    FitRect   fit;
    int       nextDstY;
};

static int pngDrawCb(PNGDRAW* pDraw) {
    auto* ctx = (PngCtx*)pDraw->pUser;
    if (!ctx || !ctx->fb || !ctx->lineBuf) return 0;
    int sy = pDraw->y;
    // Map this source row to all destination rows whose nearest source row is sy
    bool decoded = false;
    for (int dy = 0; dy < ctx->fit.dstH; dy++) {
        int mappedSy = (int)((int64_t)dy * ctx->fit.srcH / ctx->fit.dstH);
        if (mappedSy == sy) {
            if (!decoded) {
                ctx->png->getLineAsRGB565(pDraw, ctx->lineBuf, PNG_RGB565_LITTLE_ENDIAN, 0x00000000);
                decoded = true;
            }
            uint16_t* dRow = ctx->fb + (size_t)(ctx->fit.dstY + dy) * ctx->scrW + ctx->fit.dstX;
            for (int dx = 0; dx < ctx->fit.dstW; dx++) {
                int sx = (int)((int64_t)dx * ctx->fit.srcW / ctx->fit.dstW);
                if (sx >= pDraw->iWidth) sx = pDraw->iWidth - 1;
                dRow[dx] = ctx->lineBuf[sx];
            }
        }
    }
    return 1;
}

static bool decodeAndShowPng(uint8_t* data, size_t len) {
    PNG* png = new PNG();
    if (!png) { s_lastError = "PNG alloc failed"; return false; }

    int rc = png->openRAM(data, (int)len, pngDrawCb);
    if (rc != PNG_SUCCESS) {
        delete png;
        s_lastError = "PNG open failed (" + String(rc) + ")";
        return false;
    }

    int srcW = png->getWidth();
    int srcH = png->getHeight();
    if (srcW <= 0 || srcH <= 0 || srcW > 4096 || srcH > 4096) {
        png->close();
        delete png;
        s_lastError = "Unsupported PNG dimensions";
        return false;
    }

    int scrW = hw::screenWidth();
    int scrH = hw::screenHeight();
    uint16_t* fb = (uint16_t*)mediaAlloc((size_t)scrW * scrH * sizeof(uint16_t));
    uint16_t* lineBuf = (uint16_t*)mediaAlloc((size_t)srcW * sizeof(uint16_t));
    if (!fb || !lineBuf) {
        if (fb) free(fb);
        if (lineBuf) free(lineBuf);
        png->close();
        delete png;
        s_lastError = "Out of memory for PNG buffer";
        return false;
    }

    memset(fb, 0, (size_t)scrW * scrH * sizeof(uint16_t));
    PngCtx ctx{png, fb, lineBuf, scrW, scrH, computeFit(srcW, srcH, scrW, scrH), 0};
    rc = png->decode(&ctx, 0);
    png->close();
    delete png;
    free(lineBuf);

    if (rc != PNG_SUCCESS) {
        free(fb);
        s_lastError = "PNG decode failed (" + String(rc) + ")";
        return false;
    }

    if (hw::tft) {
        hw::tftLock();
        hw::tft->drawRGBBitmap(0, 0, fb, scrW, scrH);
        hw::tftUnlock();
    }
    free(fb);
    return true;
}

// ============================================================================
// JPEG Decoder (JPEGDEC)
// ============================================================================
struct JpegCtx {
    uint16_t* fb;
    int       scrW, scrH;
    FitRect   fit;
};

static int jpegDrawCb(JPEGDRAW* pDraw) {
    auto* ctx = (JpegCtx*)pDraw->pUser;
    if (!ctx || !ctx->fb) return 0;
    const FitRect& f = ctx->fit;
    int bx0 = pDraw->x, by0 = pDraw->y;
    int bx1 = bx0 + pDraw->iWidth;
    int by1 = by0 + pDraw->iHeight;

    // Destination Y range that overlaps this MCU block
    int dyStart = max(0, (int)((int64_t)by0 * f.dstH / f.srcH) - 1);
    int dyEnd   = min(f.dstH, (int)((int64_t)by1 * f.dstH / f.srcH) + 2);
    int dxStart = max(0, (int)((int64_t)bx0 * f.dstW / f.srcW) - 1);
    int dxEnd   = min(f.dstW, (int)((int64_t)bx1 * f.dstW / f.srcW) + 2);

    for (int dy = dyStart; dy < dyEnd; dy++) {
        int sy = (int)((int64_t)dy * f.srcH / f.dstH);
        if (sy < by0 || sy >= by1) continue;
        int ly = sy - by0;
        const uint16_t* sRow = pDraw->pPixels + (size_t)ly * pDraw->iWidth;
        uint16_t* dRow = ctx->fb + (size_t)(f.dstY + dy) * ctx->scrW + f.dstX;
        for (int dx = dxStart; dx < dxEnd; dx++) {
            int sx = (int)((int64_t)dx * f.srcW / f.dstW);
            if (sx < bx0 || sx >= bx1) continue;
            dRow[dx] = sRow[sx - bx0];
        }
    }
    return 1;
}

static bool decodeAndShowJpg(uint8_t* data, size_t len) {
    JPEGDEC* jpeg = new JPEGDEC();
    if (!jpeg) { s_lastError = "JPEG alloc failed"; return false; }

    if (!jpeg->openRAM(data, (int)len, jpegDrawCb)) {
        delete jpeg;
        s_lastError = "JPEG open failed";
        return false;
    }

    int origW = jpeg->getWidth();
    int origH = jpeg->getHeight();
    int scrW = hw::screenWidth();
    int scrH = hw::screenHeight();

    int scaleOpt = 0;
    int div = 1;
    if      (origW >= scrW * 8 && origH >= scrH * 8) { scaleOpt = JPEG_SCALE_EIGHTH;  div = 8; }
    else if (origW >= scrW * 4 && origH >= scrH * 4) { scaleOpt = JPEG_SCALE_QUARTER; div = 4; }
    else if (origW >= scrW * 2 && origH >= scrH * 2) { scaleOpt = JPEG_SCALE_HALF;    div = 2; }

    int decW = max(1, (origW + div - 1) / div);
    int decH = max(1, (origH + div - 1) / div);

    uint16_t* fb = (uint16_t*)mediaAlloc((size_t)scrW * scrH * sizeof(uint16_t));
    if (!fb) {
        jpeg->close();
        delete jpeg;
        s_lastError = "Out of memory for JPEG buffer";
        return false;
    }
    memset(fb, 0, (size_t)scrW * scrH * sizeof(uint16_t));

    JpegCtx ctx{fb, scrW, scrH, computeFit(decW, decH, scrW, scrH)};
    jpeg->setPixelType(RGB565_LITTLE_ENDIAN);
    jpeg->setUserPointer(&ctx);
    int ok = jpeg->decode(0, 0, scaleOpt);
    jpeg->close();
    delete jpeg;

    if (!ok) {
        free(fb);
        s_lastError = "JPEG decode failed";
        return false;
    }

    if (hw::tft) {
        hw::tftLock();
        hw::tft->drawRGBBitmap(0, 0, fb, scrW, scrH);
        hw::tftUnlock();
    }
    free(fb);
    return true;
}

// ============================================================================
// Animated & Static GIF Decoder (AnimatedGIF)
// ============================================================================
struct GifTaskCtx {
    AnimatedGIF* gif;
    uint8_t*     fileData;
    size_t       fileLen;
    uint16_t*    canvas;
    uint16_t*    fb;
    int          canvasW, canvasH;
    int          scrW, scrH;
    uint16_t     bgColor;
    int          firstDelayMs;
    bool         frameReady;
};

static GifTaskCtx* s_activeGif = nullptr;

static void gifFreeCtx(GifTaskCtx* ctx) {
    if (!ctx) return;
    if (ctx->gif) {
        ctx->gif->close();
        ctx->gif->~AnimatedGIF();
        free(ctx->gif);
        ctx->gif = nullptr;
    }
    if (ctx->canvas)   { free(ctx->canvas);   ctx->canvas = nullptr; }
    if (ctx->fb)       { free(ctx->fb);       ctx->fb = nullptr; }
    if (ctx->fileData) { free(ctx->fileData); ctx->fileData = nullptr; }
    delete ctx;
}

static void gifDrawCb(GIFDRAW* pDraw) {
    GifTaskCtx* ctx = s_activeGif;
    if (!ctx || !ctx->canvas) return;

    uint16_t* pal = pDraw->pPalette;
    int y = pDraw->iY + pDraw->y;
    if (y < 0 || y >= ctx->canvasH) return;

    // On first scanline of a frame, record background color
    if (pDraw->y == 0) {
        ctx->bgColor = pal ? pal[pDraw->ucBackground] : 0x0000;
    }

    uint16_t* dst = ctx->canvas + (size_t)y * ctx->canvasW + pDraw->iX;
    uint8_t* s = pDraw->pPixels;
    int w = pDraw->iWidth;
    if (pDraw->iX + w > ctx->canvasW) w = ctx->canvasW - pDraw->iX;
    if (w <= 0) return;

    // Handle disposal method 2 (restore to background) for transparent pixels
    if (pDraw->ucDisposalMethod == 2) {
        for (int x = 0; x < w; x++) {
            if (pDraw->ucHasTransparency && s[x] == pDraw->ucTransparent) {
                dst[x] = ctx->bgColor;
            } else {
                dst[x] = pal[s[x]];
            }
        }
    } else if (pDraw->ucHasTransparency) {
        uint8_t trans = pDraw->ucTransparent;
        for (int x = 0; x < w; x++) {
            uint8_t idx = s[x];
            if (idx != trans) dst[x] = pal[idx];
        }
    } else {
        for (int x = 0; x < w; x++) {
            dst[x] = pal[s[x]];
        }
    }

    ctx->frameReady = true;
}

static void gifTaskFn(void* pv) {
    auto* ctx = (GifTaskCtx*)pv;
    size_t canvasBytes = (size_t)ctx->canvasW * ctx->canvasH * sizeof(uint16_t);
    int delayMs = ctx->firstDelayMs;

    while (!s_gifStop) {
        if (delayMs < 20) delayMs = 20;
        if (delayMs > 5000) delayMs = 5000;
        uint32_t endAt = millis() + (uint32_t)delayMs;

        int nextDelay = 0;
        ctx->frameReady = false;
        int r = ctx->gif->playFrame(false, &nextDelay, nullptr);
        if (ctx->frameReady && !s_gifStop) {
            blitScaledToScreen(ctx->canvas, ctx->canvasW, ctx->canvasH,
                               ctx->fb, ctx->scrW, ctx->scrH);
        }

        while (!s_gifStop && (int32_t)(endAt - millis()) > 0) {
            uint32_t rem = endAt - millis();
            delay(rem > 5 ? 5 : rem);
        }
        if (s_gifStop) break;

        if (r == 0) {
            ctx->gif->reset();
            memset(ctx->canvas, 0, canvasBytes);
            delayMs = 20;
            continue;
        }
        if (r < 0) {
            logLine("media: GIF decode error " + String(ctx->gif->getLastError()));
            break;
        }
        delayMs = nextDelay;
    }

    s_activeGif = nullptr;
    gifFreeCtx(ctx);
    s_gifRunning = false;
    s_gifTask = nullptr;
    vTaskDelete(nullptr);
}

static bool startGif(uint8_t* data, size_t len) {
    auto* ctx = new GifTaskCtx{};
    if (!ctx) { free(data); s_lastError = "GIF ctx alloc failed"; return false; }
    ctx->fileData = data;
    ctx->fileLen  = len;
    ctx->scrW     = hw::screenWidth();
    ctx->scrH     = hw::screenHeight();

    // Allocate AnimatedGIF (~25 KB) in PSRAM so it never starves internal DRAM
    void* gifMem = mediaAlloc(sizeof(AnimatedGIF));
    if (!gifMem) {
        gifFreeCtx(ctx);
        s_lastError = "GIF decoder alloc failed";
        return false;
    }
    ctx->gif = new (gifMem) AnimatedGIF();
    ctx->gif->begin(GIF_PALETTE_RGB565_LE);

    if (!ctx->gif->open(ctx->fileData, (int)ctx->fileLen, gifDrawCb)) {
        int err = ctx->gif->getLastError();
        gifFreeCtx(ctx);
        s_lastError = "GIF open failed (err " + String(err) + ")";
        return false;
    }

    ctx->canvasW = ctx->gif->getCanvasWidth();
    ctx->canvasH = ctx->gif->getCanvasHeight();
    if (ctx->canvasW <= 0 || ctx->canvasH <= 0 || ctx->canvasW > 2048 || ctx->canvasH > 2048) {
        gifFreeCtx(ctx);
        s_lastError = "Unsupported GIF dimensions (" + String(ctx->canvasW) + "x" + String(ctx->canvasH) + ")";
        return false;
    }

    size_t canvasBytes = (size_t)ctx->canvasW * ctx->canvasH * sizeof(uint16_t);
    ctx->canvas = (uint16_t*)mediaAlloc(canvasBytes);
    ctx->fb     = (uint16_t*)mediaAlloc((size_t)ctx->scrW * ctx->scrH * sizeof(uint16_t));
    if (!ctx->canvas || !ctx->fb) {
        gifFreeCtx(ctx);
        s_lastError = "Out of memory for GIF canvas (" + String(ctx->canvasW) + "x" + String(ctx->canvasH) + ")";
        return false;
    }
    memset(ctx->canvas, 0, canvasBytes);

    // Decode and display Frame 0 synchronously so errors surface immediately
    s_activeGif = ctx;
    int delayMs = 0;
    ctx->frameReady = false;
    int r = ctx->gif->playFrame(false, &delayMs, nullptr);
    if (ctx->frameReady) {
        blitScaledToScreen(ctx->canvas, ctx->canvasW, ctx->canvasH,
                           ctx->fb, ctx->scrW, ctx->scrH);
    } else {
        int err = ctx->gif->getLastError();
        s_activeGif = nullptr;
        gifFreeCtx(ctx);
        s_lastError = "GIF frame 0 failed (r=" + String(r) + ", err=" + String(err) + ")";
        return false;
    }

    // Single-frame (static) GIF: already displayed, no background task needed
    if (r == 0) {
        s_activeGif = nullptr;
        gifFreeCtx(ctx);
        return true;
    }

    ctx->firstDelayMs = delayMs;
    s_gifStop = false;
    s_gifRunning = true;
    BaseType_t ok = xTaskCreatePinnedToCore(gifTaskFn, "gifplay", 12288, ctx, 1, &s_gifTask, 1);
    if (ok != pdPASS) {
        s_gifRunning = false;
        s_gifTask = nullptr;
        s_activeGif = nullptr;
        gifFreeCtx(ctx);
        s_lastError = "Failed to start GIF playback task";
        return false;
    }
    return true;
}

// ============================================================================
// Public API
// ============================================================================
bool showFile(const String& path) {
    s_lastError = "";
    stop();

    size_t len = 0;
    uint8_t* data = loadFileBytes(path, len);
    if (!data || len < 6) {
        if (data) free(data);
        if (!s_lastError.length()) s_lastError = "Invalid image file";
        logLine("media: " + s_lastError);
        return false;
    }

    // Detect format by magic bytes first, then extension
    bool isPng = (data[0] == 0x89 && data[1] == 'P' && data[2] == 'N' && data[3] == 'G');
    bool isJpg = (data[0] == 0xFF && data[1] == 0xD8);
    bool isGif = (data[0] == 'G'  && data[1] == 'I' && data[2] == 'F' && data[3] == '8');

    if (!isPng && !isJpg && !isGif) {
        free(data);
        s_lastError = "Unsupported format (need PNG, JPG, or GIF)";
        logLine("media: " + s_lastError);
        return false;
    }

    hw::screenOn();
    bool ok = false;
    if (isGif) {
        // Ownership of `data` transfers to the GIF task
        ok = startGif(data, len);
    } else if (isPng) {
        ok = decodeAndShowPng(data, len);
        free(data);
    } else if (isJpg) {
        ok = decodeAndShowJpg(data, len);
        free(data);
    }

    if (ok) {
        s_currentPath = path;
        logLine("media: displaying " + path);
    } else {
        logLine("media: failed " + path + " (" + s_lastError + ")");
    }
    return ok;
}

void onRotationChanged() {
    if (s_currentPath.length()) {
        String p = s_currentPath;
        showFile(p);
    }
}

static String escJson(const String& s) {
    String o = s;
    o.replace("\\", "\\\\");
    o.replace("\"", "\\\"");
    return o;
}

static void appendDirMedia(fs::FS& fsObj, const char* dirPath, const char* prefix, String& items, bool& first) {
    File dir = fsObj.open(dirPath);
    if (!dir || !dir.isDirectory()) { if (dir) dir.close(); return; }
    File f;
    while ((f = dir.openNextFile())) {
        if (!f.isDirectory()) {
            String nm = f.name();
            int sl = nm.lastIndexOf('/');
            if (sl >= 0) nm = nm.substring(sl + 1);
            if (isImageFile(nm)) {
                if (!first) items += ",";
                first = false;
                String fullPath = String(prefix) + "/media/" + nm;
                items += "{\"name\":\"" + escJson(nm) +
                         "\",\"path\":\"" + escJson(fullPath) +
                         "\",\"size\":" + String((uint32_t)f.size()) +
                         ",\"storage\":\"" + (strlen(prefix) ? "flash" : "sd") + "\"}";
            }
        }
        f.close();
    }
    dir.close();
}

String listJson() {
    String items = "[";
    bool first = true;
    if (hw::sdMount()) {
        sdLock();
        if (!SD_MMC.exists("/media")) SD_MMC.mkdir("/media");
        appendDirMedia(SD_MMC, "/media", "", items, first);
        sdUnlock();
    }
    if (LittleFS.exists("/media")) {
        appendDirMedia(LittleFS, "/media", "lfs:", items, first);
    }
    items += "]";

    String out = "{\"files\":" + items +
        ",\"current\":\"" + escJson(s_currentPath) + "\"" +
        ",\"playing\":" + String(s_gifRunning ? "true" : "false") +
        ",\"screenOn\":" + String(hw::screenIsOn() ? "true" : "false") +
        ",\"rotation\":" + String(hw::screenRotation()) +
        ",\"width\":" + String(hw::screenWidth()) +
        ",\"height\":" + String(hw::screenHeight()) +
        ",\"brightness\":" + String(cfg.screenBrightness) +
        ",\"psram\":" + String(
#if defined(BOARD_HAS_PSRAM)
            psramFound() ? "true" : "false"
#else
            "false"
#endif
        ) + "}";
    return out;
}

bool removeFile(const String& path) {
    if (s_currentPath == path) clearCurrent();
    bool useLfs = path.startsWith("lfs:");
    String fsPath = useLfs ? path.substring(4) : path;
    if (useLfs) {
        return LittleFS.remove(fsPath);
    }
    if (hw::sdMount()) {
        sdLock();
        bool ok = SD_MMC.remove(fsPath);
        sdUnlock();
        if (ok) return true;
    }
    return LittleFS.remove(fsPath);
}

String targetPathForUpload(const String& rawName, bool& useLittleFS) {
    String nm = rawName;
    int sl = nm.lastIndexOf('/');
    if (sl >= 0) nm = nm.substring(sl + 1);
    sl = nm.lastIndexOf('\\');
    if (sl >= 0) nm = nm.substring(sl + 1);
    nm.replace("..", "");
    nm.trim();
    if (!nm.length()) nm = "image.png";

    if (hw::sdMount()) {
        useLittleFS = false;
        sdLock();
        if (!SD_MMC.exists("/media")) SD_MMC.mkdir("/media");
        sdUnlock();
        return "/media/" + nm;
    }
    useLittleFS = true;
    if (!LittleFS.exists("/media")) LittleFS.mkdir("/media");
    return "/media/" + nm;
}

} // namespace media

"""PlatformIO pre-build script: raise AnimatedGIF MAX_WIDTH from 480 to 2048
so standard web/Giphy/Tenor GIFs (498px, 640px, 800px, etc.) decode on ESP32-S3
using PSRAM instead of failing with GIF_TOO_WIDE.
"""
import os

Import("env")  # noqa: F821

libdeps = env.subst("$PROJECT_LIBDEPS_DIR")
pioenv = env.subst("$PIOENV")
hdr = os.path.join(libdeps, pioenv, "AnimatedGIF", "src", "AnimatedGIF.h")

if os.path.isfile(hdr):
    with open(hdr, "r", encoding="utf-8") as f:
        txt = f.read()
    old = "#define MAX_WIDTH 480"
    new = "#define MAX_WIDTH 2048"
    if old in txt:
        txt = txt.replace(old, new, 1)
        with open(hdr, "w", encoding="utf-8") as f:
            f.write(txt)
        print("[patch_animatedgif] Raised AnimatedGIF MAX_WIDTH to 2048")

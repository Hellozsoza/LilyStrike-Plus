#!/usr/bin/env python3
"""Single source of truth for Web UI build_id.txt and flasher/manifest.json.

Used by both local builds and .github/workflows/build-ota.yml so appSha256
(esp_app_desc_t.app_elf_sha256), webuiHash, and version always match what the
running ESP32-S3 firmware checks in cloud_ota.cpp.
"""
import argparse
import datetime
import hashlib
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
WWW_DIR = ROOT / "data" / "www"
BUILD_ID_FILE = WWW_DIR / "build_id.txt"
VERSION_H = ROOT / "include" / "version.h"
FLASHER_DIR = ROOT / "flasher"
MANIFEST_PATH = FLASHER_DIR / "manifest.json"
ESP_APP_DESC_MAGIC = b"\x32\x54\xcd\xab"  # 0xABCD5432 little-endian


def compute_webui_hash() -> str:
    h = hashlib.sha256()
    for p in sorted(WWW_DIR.rglob("*")):
        if p.is_file() and p.name != "build_id.txt":
            h.update(p.relative_to(WWW_DIR).as_posix().encode("utf-8"))
            h.update(p.read_bytes())
    return h.hexdigest()[:16]


def read_fw_version() -> str:
    text = VERSION_H.read_text(encoding="utf-8")
    m = re.search(r'#define\s+FW_VERSION\s+"([^"]+)"', text)
    if not m:
        raise RuntimeError(f"FW_VERSION not found in {VERSION_H}")
    return m.group(1)


def extract_app_elf_sha256(fw_bin: pathlib.Path) -> str:
    data = fw_bin.read_bytes()
    idx = data.find(ESP_APP_DESC_MAGIC)
    if idx < 0 or idx + 176 > len(data):
        raise RuntimeError(f"esp_app_desc_t magic not found in {fw_bin}")
    # esp_app_desc_t: app_elf_sha256 is 32 bytes at offset +144 from magic
    return data[idx + 144 : idx + 176].hex()


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--webui-hash", action="store_true", help="Regenerate data/www/build_id.txt")
    ap.add_argument("--manifest", action="store_true", help="Update flasher/manifest.json")
    args = ap.parse_args()

    if not args.webui_hash and not args.manifest:
        args.webui_hash = True
        args.manifest = True

    if args.webui_hash:
        bid = compute_webui_hash()
        BUILD_ID_FILE.write_text(bid + "\n", encoding="utf-8")
        print("webuiHash:", bid)

    if args.manifest:
        fw_path = FLASHER_DIR / "firmware.bin"
        app_sha = extract_app_elf_sha256(fw_path)
        webui_hash = BUILD_ID_FILE.read_text(encoding="utf-8").strip() if BUILD_ID_FILE.exists() else compute_webui_hash()
        version = read_fw_version()

        m = json.loads(MANIFEST_PATH.read_text(encoding="utf-8"))
        m["version"] = version
        m["appSha256"] = app_sha
        m["webuiHash"] = webui_hash
        m["builtAt"] = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
        for b in m.get("builds", []):
            for part in b.get("parts", []):
                fp = FLASHER_DIR / part["path"]
                if fp.exists():
                    part["sha256"] = hashlib.sha256(fp.read_bytes()).hexdigest()
        MANIFEST_PATH.write_text(json.dumps(m, indent=2) + "\n", encoding="utf-8")
        print(f"manifest updated: version={version} appSha256={app_sha[:16]} webuiHash={webui_hash}")

    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Post-build: assemble the ramdisk cpio from the TWRP/ramdisk base + rebuilt modules.

Base:  src/non-closeSourceTargets/twrp_ramdisk_base_2t77.zst  (2t77 ramdisk, 3922
       newc entries, sha256 c516846b...).
Overrides (rebuilt from source by build.sh, in $TARGETS/modules):
       leds-mtk.ko      -> lib/modules/leds-mtk.ko      (2t79 / 2t80 source state)
       mediatek-drm.ko  -> lib/modules/mediatek-drm.ko  (2t76 alpha for 2t79,
                                                         2t76 alpha + 2t80 trace for 2t80)
All other entries (TWRP binaries, the rest of the 174 modules, config files,
modules.load/modules.options, firmware, ...) are copied byte-for-byte from the
base ramdisk.

Output: $TARGETS/ramdisk.cpio  (build.sh then runs `zstd -19` on it).
"""
import hashlib
import os
import subprocess
from pathlib import Path

BASE_ZST_SHA256 = "c516846b4ac9975146d19115bb53c28f5b3de0322f13f365c7a80b0a734d7b25"
BASE_CPIO_SHA256 = "30af0a2b44bd96addbaa1064a9803f606cc63267d23b9cd9886c1c6635f120ef"
OVERRIDES = {
    "leds-mtk.ko": "lib/modules/leds-mtk.ko",
    "mediatek-drm.ko": "lib/modules/mediatek-drm.ko",
    # out-of-tree modules (source under src/out-of-tree; built by build.sh)
    "ares_battery_psy.ko": "lib/modules/ares_battery_psy.ko",
    "ares_primary_chg.ko": "lib/modules/ares_primary_chg.ko",
    "ares_pwrkey.ko": "lib/modules/ares_pwrkey.ko",
    "aw2028_led.ko": "lib/modules/aw2028_led.ko",
    "fpc1022.ko": "lib/modules/fpc1022.ko",
    "km2_mcstub.ko": "lib/modules/km2_mcstub.ko",
    "mi_gamekey.ko": "lib/modules/mi_gamekey.ko",
    "panel-k10-42-02-0a-dsc-cmd.ko": "lib/modules/panel-k10-42-02-0a-dsc-cmd.ko",
    "r_android_timer.ko": "lib/modules/r_android_timer.ko",
    "r_kglog.ko": "lib/modules/r_kglog.ko",
    # restored 2t80-version sources for 3 in-tree modules (source drifted in tree)
    "aee_hangdet.ko": "lib/modules/aee_hangdet.ko",
    "mtk_irtx_pwm.ko": "lib/modules/mtk_irtx_pwm.ko",
    "mt6360-core.ko": "lib/modules/mt6360-core.ko",
}


def align(x, a=4):
    return (x + a - 1) // a * a


def entries(raw):
    pos = 0
    while pos + 110 <= len(raw):
        assert raw[pos:pos + 6] == b"070701", f"bad newc magic at {pos}"
        fs = [int(raw[i:i + 8], 16) for i in range(pos + 6, pos + 110, 8)]
        start = align(pos + 110 + fs[11], 4)
        end = align(start + fs[6], 4)
        name = raw[pos + 110:pos + 110 + fs[11]]
        assert name.endswith(b"\0") and end <= len(raw) and fs[12] == 0
        yield name[:-1].decode(), fs, pos, start, end
        if name == b"TRAILER!!!\0":
            return
        pos = end
    raise SystemExit("missing newc trailer")


def sha(b):
    return hashlib.sha256(b).hexdigest()


def main():
    repo = Path(__file__).resolve().parents[2]
    targets = Path(os.environ.get("TARGETS", repo / "src" / "targets"))
    base_zst = repo / "src" / "non-closeSourceTargets" / "twrp_ramdisk_base_2t77.zst"
    assert sha(base_zst.read_bytes()) == BASE_ZST_SHA256, "base ramdisk hash mismatch"
    r = subprocess.run(["zstd", "-d", "-c", str(base_zst)], capture_output=True)
    if r.returncode != 0:
        raise SystemExit("zstd decompress failed: " + r.stderr.decode(errors="ignore")[-500:])
    raw = r.stdout
    assert sha(raw) == BASE_CPIO_SHA256, "base cpio hash mismatch"

    payload = {}
    for ko, entry in OVERRIDES.items():
        p = targets / "modules" / ko
        assert p.is_file(), f"missing built module: {p}"
        payload[entry] = p.read_bytes()

    ent = list(entries(raw))
    seen = set()
    out = bytearray()
    for name, fs, pos, start, end in ent:
        if name == "TRAILER!!!":
            assert seen == set(payload), f"override not found: {set(payload) - seen}"
            out += raw[pos:]
            break
        if name in payload:
            data = payload[name]
            seen.add(name)
            hdr = raw[pos:pos + 54] + f"{len(data):08x}".encode() + raw[pos + 62:start]
            out += hdr + data + b"\0" * (align(len(data), 4) - len(data))
        else:
            out += raw[pos:end]
    dst = targets / "ramdisk.cpio"
    dst.write_bytes(bytes(out))
    print(f"[post-build] ramdisk.cpio: {len(ent)} entries, {len(out)} B, sha256={sha(out)}")
    print(f"[post-build] overridden entries: {sorted(seen)}")


if __name__ == "__main__":
    main()

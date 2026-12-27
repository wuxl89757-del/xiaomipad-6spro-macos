#!/usr/bin/env python3
"""Emit the CI-only NT36532E firmware header from the pinned public sheng blob."""
import argparse
import hashlib
from pathlib import Path

FIRMWARE_SIZE = 245760
FIRMWARE_SHA256 = "750508bb4d75472d35ce5852ec8470d66afa6bf4a4274c136b3759034260ef59"


def verify_bytes(data):
    if len(data) != FIRMWARE_SIZE or hashlib.sha256(data).hexdigest() != FIRMWARE_SHA256:
        raise ValueError("NT36532E firmware size/SHA256 differs from the pinned public source")
    return data


def verify_firmware(path):
    return verify_bytes(Path(path).read_bytes())


def render(data):
    verify_bytes(data)
    lines = ["/* Generated from the pinned public sheng firmware; do not commit. */",
             "#ifndef SHENG_TOUCH_FIRMWARE_H", "#define SHENG_TOUCH_FIRMWARE_H",
             f"#define SHENG_TOUCH_FIRMWARE_SIZE {FIRMWARE_SIZE}U",
             f'#define SHENG_TOUCH_FIRMWARE_SHA256 "{FIRMWARE_SHA256}"',
             f"static const unsigned char mShengTouchFirmware[{FIRMWARE_SIZE}] = {{"]
    lines += ["  " + ",".join(f"0x{x:02x}" for x in data[i:i+16]) + "," for i in range(0, len(data), 16)]
    return "\n".join(lines + ["};", "#endif", ""])


def generate(firmware, output):
    text = render(verify_firmware(firmware))
    output = Path(output)
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(text, encoding="ascii", newline="\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--firmware", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    generate(args.firmware, args.output)
    print(f"Verified NT36532E firmware: {FIRMWARE_SIZE} bytes, SHA256 {FIRMWARE_SHA256}")

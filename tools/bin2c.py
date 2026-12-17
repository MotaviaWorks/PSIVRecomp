#!/usr/bin/env python3
"""Turn a compiled shader blob into a small C header."""

from __future__ import annotations

import argparse
from pathlib import Path
import re


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("symbol")
    args = parser.parse_args()

    if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", args.symbol):
        parser.error("symbol must be a valid C identifier")

    data = args.input.read_bytes()
    if not data:
        parser.error("input shader is empty")

    lines = []
    for start in range(0, len(data), 12):
        chunk = data[start : start + 12]
        lines.append("    " + ", ".join(f"0x{byte:02X}" for byte in chunk) + ",")

    args.output.parent.mkdir(parents=True, exist_ok=True)
    output_text = (
        "/* Generated from the compiled CRT-GDV-Mini shader. Do not edit. */\n"
        f"static const unsigned char {args.symbol}[] = {{\n"
        + "\n".join(lines)
        + "\n};\n"
    )
    args.output.write_bytes(output_text.encode("ascii"))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

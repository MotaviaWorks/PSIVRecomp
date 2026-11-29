"""Which cartridge the tools work on: the USA one (the default), the Japanese one, or an edition.

    python tools/emit.py                      the USA cartridge
    PSIV_VERSION=jp python tools/emit.py      the Japanese cartridge
    PSIV_VERSION=rt python tools/emit.py      an edition (a fan translation's own build: its listing from its source)

The disassembly is one source for both (its `revision` switch: 0 Japanese, 1 English). Each cartridge has its own
ROM, listing, analysis and generated code, and the port carries both programs: it runs the one that matches the
ROM it is given. The Japanese program's functions are named J_xxxxxx, so the two link side by side.
"""
import os
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

VERSIONS = {
    "us": dict(name="Phantasy Star IV (USA)", revision=1, rom="rom/psiv.bin", disasm="build/disasm",
               analysis="analysis", gen="build/gen", prefix="F",
               sha1="bc7ff6d6a8408f38562bc610f24645cad6c42629"),
    "jp": dict(name="Phantasy Star: Sennenki no Owari ni (Japan)", revision=0, rom="rom/psiv-jp.bin",
               disasm="build/disasm-jp", analysis="analysis/jp", gen="build/gen-jp", prefix="J",
               sha1="9d330d5e395b7caae11fae92f71d259b8391904b"),
    # An edition: a fan translation built from its own copy of the disassembly, assembled with our asl from its source
    # and byte-identical to the ROM its patch makes from the USA one. Its listing comes from that build: build/disasm-rt.
    # (None is set up here: the name and the ROM's hash are the edition's own, to be filled in with its maker's yes.)
    "rt": dict(name="an edition", revision=None, rom="rom/psiv-rt.bin",
               disasm="build/disasm-rt", analysis="analysis/rt", gen="build/gen-rt", prefix="R",
               sha1=""),
}

NAME = os.environ.get("PSIV_VERSION", "us").strip().lower() or "us"
if NAME not in VERSIONS:
    raise SystemExit(f"PSIV_VERSION={NAME}: not one of {', '.join(VERSIONS)}")
V = VERSIONS[NAME]

ROM = ROOT / V["rom"]                       # the verified raw ROM (tools/prepare_rom.py)
DISASM_OUT = ROOT / V["disasm"]             # the listing and the assembled binary (tools/build_disasm.py)
LST = DISASM_OUT / "ps4.lst"
ANALYSIS = ROOT / V["analysis"]             # functions and indirect targets (tools/resolve.py)
GEN = ROOT / V["gen"]                       # the C (tools/emit.py)
PREFIX = V["prefix"]                        # the generated functions' names: F_xxxxxx, J_xxxxxx
TABLE = f"psiv_functions_{NAME}"            # the generated address -> function table

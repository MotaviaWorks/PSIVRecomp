"""The gate hook of tools/emit.py, without a ROM or a listing:
python3 -m unittest discover -s tools -p "test_*.py" -v
"""
import sys
import types
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
# program reads the ROM and the listing when made; emit's gate checks only ask it for labels and functions
sys.modules.setdefault("program", types.SimpleNamespace(Program=None, DIRECT_EA=()))
import emit  # noqa: E402

UPDATE_SOUND = 0x200          # FakeProgram puts UpdateSound second, at 0x200
INSIDE = 0x210


class Insn:
    def __init__(self, text):
        self.text_, self.mnem = text, text.split("\t")[0]

    def text(self):
        return self.text_


class Flow:
    kind, fall = "ret", None            # each instruction ends its block: no jumps to follow


class FakeProgram:
    """labels at made-up addresses, each with the instruction its hook expects"""

    def __init__(self, targets=None):
        self.rom = bytes(0x2000)
        self.labels, self.insns = {"fieldobj_dotilecollision": 0x2000}, {}   # (named in an expected instruction)
        a = 0x100
        for label, off, expect, _ in emit.HOOKS + emit.IMM_OVERRIDES:
            base = self.labels.setdefault(label.lower(), a)
            self.insns[base + off] = expect.replace("{FieldObj_DoTileCollision}", "$2000")
            a += 0x100

    def functions(self, entries):
        return set(entries)

    def insn(self, a):
        return Insn(self.insns.get(a, "nop"))

    def flow(self, i):
        return Flow()


def recompiler(hooks=None, entries=(UPDATE_SOUND,)):
    """emit.Recompiler() over the fake program, its functions starting at entries"""
    listing = {"functions": [{"entry": "$%X" % e} for e in entries]}
    sites = {"sites": [], "trap2_sites": []}
    with mock.patch.object(emit, "Program", FakeProgram), \
            mock.patch.object(emit.json, "loads", side_effect=[listing, sites]), \
            mock.patch.object(Path, "read_text", return_value=""):
        if hooks is not None:
            with mock.patch.object(emit, "HOOKS", hooks):
                return emit.Recompiler()
        return emit.Recompiler()


def generate(r, entry, body):
    fn = types.SimpleNamespace(entry=entry, name="UpdateSound", body=set(body))
    g = emit.FuncGen.__new__(emit.FuncGen)       # (its __init__ solves the flags' liveness)
    g.R, g.P, g.fn = r, r.P, fn
    g.body, g.labels = fn.body, set()
    g.emit = lambda i: ["nop_();"]
    return g.run()


class GateHook(unittest.TestCase):
    def test_gate_at_function_entry(self):
        r = recompiler()
        self.assertEqual(r.hooks[UPDATE_SOUND], "psiv_sound_tick")
        lines = generate(r, UPDATE_SOUND, [UPDATE_SOUND, INSIDE])
        self.assertIn("    if (!psiv_sound_tick()) RTS();", lines)
        self.assertNotIn("    psiv_sound_tick();", lines)

    def test_plain_hook_is_a_call(self):
        r = recompiler()
        wait = [a for a, cfn in r.hooks.items() if cfn == "psiv_wait_vblank"]
        self.assertEqual(len(wait), 1)
        self.assertIn("    psiv_wait_vblank();", generate(r, wait[0], wait))

    def test_gate_at_nonzero_offset(self):
        hooks = [("UpdateSound", 2, "lea\t($FF5000).l, a6", "psiv_sound_tick")]
        with self.assertRaises(SystemExit) as e:
            recompiler(hooks)
        self.assertIn("offset 0", str(e.exception))

    def test_gate_not_at_a_function_entry(self):
        with self.assertRaises(SystemExit) as e:
            recompiler(entries=(0x100,))             # functions start elsewhere: UpdateSound is not an entry
        self.assertIn("function's entry", str(e.exception))

    def test_gate_inside_another_function(self):
        # UpdateSound's entry is a function, but another function's body holds it too
        r = recompiler()
        with self.assertRaises(emit.EmitError) as e:
            generate(r, 0x0F00, [0x0F00, UPDATE_SOUND])
        self.assertIn("inside this function", str(e.exception))


if __name__ == "__main__":
    unittest.main()

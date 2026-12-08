#!/usr/bin/env python3
"""Check the host-side register constants against the shared protocol header.

The demo (tools/onewire_demo.py), the web dashboard
(tools/bridge-viz/js/regmap.js) and the RP2040 tester duplicate constants or
values from protocol/at32f421_regs.h; this script fails when a copy drifts or
when the tester compares a register byte against a literal magic value.
"""

import importlib.util
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PROTOCOL = ROOT / "protocol" / "at32f421_regs.h"
DEMO = ROOT / "tools" / "onewire_demo.py"
REGMAP_JS = ROOT / "tools" / "bridge-viz" / "js" / "regmap.js"
TESTER_DIR = ROOT / "tools" / "rp2040-tester" / "src"
MAGIC_COMPARE = re.compile(r"(==|!=)\s*0x5[aA]u?\b")


def defines(path):
    text = path.read_text(encoding="utf-8")
    pattern = re.compile(
        r"^\s*#\s*define\s+([A-Z][A-Z0-9_]*)\s+"
        r"(0x[0-9A-Fa-f]+|[0-9]+)[uUlL]*\b",
        re.MULTILINE,
    )
    return {name: int(value, 0) for name, value in pattern.findall(text)}


def js_block(text, name):
    match = re.search(r"export const %s = [\[{]\s*(.*?)\s*[\]}];" % name,
                      text, re.S)
    if match is None:
        raise SystemExit("%s: '%s' block not found" % (REGMAP_JS, name))
    return match.group(1)


def regmap_js_constants(path):
    text = path.read_text(encoding="utf-8")
    constants = {}

    block = js_block(text, "REG")
    for name, value in re.findall(
        r"([A-Z0-9_]+):\s*(0x[0-9A-Fa-f]+|[0-9]+)", block
    ):
        constants["REG_" + name] = int(value, 0)

    bits = re.compile(r"\{\s*mask:\s*(0x[0-9A-Fa-f]+|[0-9]+),\s*name:\s*'([A-Z0-9_]+)'\s*\}")
    for prefix, table in (("FLAG_", "FLAG_BITS"), ("HEALTH_", "HEALTH_BITS")):
        for value, name in bits.findall(js_block(text, table)):
            constants[prefix + name] = int(value, 0)

    for name, value in re.findall(
        r"([A-Z0-9_]+):\s*(0x[0-9A-Fa-f]+|[0-9]+)", js_block(text, "FAMILY")
    ):
        constants["OW_FAMILY_" + name] = int(value, 0)

    magic = re.search(r"export const MAGIC_BYTE\s*=\s*(0x[0-9A-Fa-f]+|[0-9]+)",
                      text)
    if magic is None:
        raise SystemExit("%s: MAGIC_BYTE not found" % REGMAP_JS)
    constants["REG_MAGIC_VALUE"] = int(magic.group(1), 0)

    return constants


def check(label, constants, expected):
    errors = []
    names = sorted(constants)
    for name in names:
        if name not in expected:
            errors.append("%s: %s missing from the protocol header" % (label, name))
        elif constants[name] != expected[name]:
            errors.append(
                "%s: %s=%s, firmware=%s"
                % (label, name, constants[name], expected[name])
            )
    return names, errors


def check_tester_magic():
    """The RP2040 tester must compare REG_MAGIC against REG_MAGIC_VALUE."""
    errors = []
    for path in sorted(TESTER_DIR.glob("*.c")):
        for num, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            if MAGIC_COMPARE.search(line):
                errors.append("%s:%d compares against a literal magic byte"
                              % (path.relative_to(ROOT), num))
    return errors


def main():
    spec = importlib.util.spec_from_file_location("onewire_demo", DEMO)
    demo = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(demo)

    expected = defines(PROTOCOL)
    demo_constants = {
        name: getattr(demo, name)
        for name in dir(demo)
        if name.startswith(("REG_", "FLAG_"))
    }
    demo_constants.update(
        {"OW_FAMILY_%s" % name: value for value, name in demo.FAMILY.items()}
    )
    demo_constants["I2C_ADDR7"] = demo.ADDR7
    demo_constants["REG_MAGIC_VALUE"] = demo.MAGIC_BYTE

    all_errors = []
    total = 0
    for label, constants in (
        ("demo", demo_constants),
        ("bridge-viz", regmap_js_constants(REGMAP_JS)),
    ):
        names, errors = check(label, constants, expected)
        total += len(names)
        all_errors.extend(errors)

    all_errors.extend(check_tester_magic())

    if all_errors:
        print("\n".join(all_errors), file=sys.stderr)
        return 1
    print("register map constants: %d match" % total)
    return 0


if __name__ == "__main__":
    sys.exit(main())

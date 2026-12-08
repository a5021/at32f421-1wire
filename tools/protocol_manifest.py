#!/usr/bin/env python3
"""Generate the canonical AT32F421 protocol manifest from the firmware headers.

The manifest is the machine-readable contract between the firmware and its
consumers.  It is generated from the C sources, checked in, and verified for
freshness by the firmware CI.  Consumers (the Linux driver, HIL and web tools)
validate their own mirrors against it instead of re-parsing firmware internals.

Usage:
    python3 tools/protocol_manifest.py            # write the manifest
    python3 tools/protocol_manifest.py --check    # fail if it is stale
"""

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "src"
APP = ROOT / "app"
DEFAULT_OUT = ROOT / "protocol" / "at32f421_manifest.json"

# Headers whose numeric defines belong to the wire contract.  REG_/MB_/FLAG_/
# HEALTH_/CMD_/EVENT_/FAULT_/OW_ cover the register map, mailbox, status bits,
# commands, event log and device families.  DEV_MAX, BRIDGE_MAP_VERSION and
# I2C_ADDR7 are the few structural constants without a group prefix.
CONSTANT_PREFIXES = (
    "REG_",
    "MB_",
    "FLAG_",
    "HEALTH_",
    "CMD_",
    "EVENT_",
    "FAULT_",
    "OW_",
)
CONSTANT_NAMES = ("BRIDGE_MAP_VERSION", "DEV_MAX", "I2C_ADDR7")

DEFINE_RE = re.compile(r"^\s*#\s*define\s+([A-Za-z_]\w*)\s+(.+)$")
ENUM_RE = re.compile(r"typedef\s+enum\s*\{(.*?)\}\s*ow_status_t\s*;", re.S)
PATH_BEFORE_SEMICOLON_RE = re.compile(r"\breturn\b(.*?);", re.S)


def _strip_comments(text):
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//.*$", "", text, flags=re.M)
    return text


def raw_defines(path):
    """Return name -> unevaluated expression for every numeric-looking define."""
    out = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        match = DEFINE_RE.match(line)
        if not match:
            continue
        expr = _strip_comments(match.group(2)).strip()
        if expr:
            out[match.group(1)] = expr
    return out


def resolve_defines(defs):
    """Evaluate numeric defines, following references to other defines."""
    resolved = {}

    def value(name, stack=()):
        if name in resolved:
            return resolved[name]
        if name in stack:
            raise ValueError("recursive define: %s" % name)
        if name not in defs:
            raise KeyError(name)
        expr = defs[name]
        expr = re.sub(r"\b(0[xX][0-9a-fA-F]+|\d+)[uUlL]+\b", r"\1", expr)

        def repl(match):
            ident = match.group(0)
            if ident in defs:
                return str(value(ident, stack + (name,)))
            return ident

        expr = re.sub(r"\b[A-Za-z_]\w*\b", repl, expr)
        result = int(eval(expr, {"__builtins__": {}}, {}))
        resolved[name] = result
        return result

    return value


def parse_enum(text):
    """Parse the ow_status_t enum, including implicit values."""
    match = ENUM_RE.search(text)
    if not match:
        raise ValueError("ow_status_t enum not found")
    out = {}
    value = -1
    for item in _strip_comments(match.group(1)).split(","):
        item = item.strip()
        if not item:
            continue
        if "=" in item:
            name, literal = (part.strip() for part in item.split("=", 1))
            value = int(literal, 0)
        else:
            name = item
            value += 1
        out[name] = value
    return out


def map_crc_skip(constants, header):
    """Evaluate map_crc_skip() for all 256 bytes and return merged ranges."""
    text = header.read_text(encoding="utf-8")
    match = PATH_BEFORE_SEMICOLON_RE.search(text)
    if not match:
        raise ValueError("map_crc_skip() body not found")
    expr = match.group(1)
    expr = expr.replace("&&", " and ").replace("||", " or ")
    expr = re.sub(r"(?<![=!<>])!(?!=)", " not ", expr)
    expr = re.sub(
        r"\b[A-Za-z_]\w*\b",
        lambda m: str(constants[m.group(0)]) if m.group(0) in constants
        else m.group(0),
        expr,
    )
    expr = re.sub(r"\b(0[xX][0-9a-fA-F]+|\d+)[uUlL]+\b", r"\1", expr)
    expr = " ".join(expr.split())

    skip = [bool(eval(expr, {"__builtins__": {}}, {"i": i})) for i in range(256)]
    ranges = []
    start = None
    for i, skipped in enumerate(skip):
        if skipped and start is None:
            start = i
        elif not skipped and start is not None:
            ranges.append([start, i - 1])
            start = None
    if start is not None:
        ranges.append([start, 255])
    return ranges


def build_manifest():
    headers = [
        SRC / "manager.h",
        SRC / "onewire.h",
        SRC / "ow_families.h",
        APP / "i2c_hw.h",
    ]
    defs = {}
    for header in headers:
        defs.update(raw_defines(header))

    evaluate = resolve_defines(defs)
    constants = {}
    for name in defs:
        if name.startswith(CONSTANT_PREFIXES) or name in CONSTANT_NAMES:
            constants[name] = evaluate(name)

    constants.update(parse_enum((SRC / "onewire.h").read_text(encoding="utf-8")))

    return {
        "schema": 1,
        "protocol_version": constants["BRIDGE_MAP_VERSION"],
        "map_crc_skip": map_crc_skip(constants, SRC / "map_crc_skip.h"),
        "constants": dict(sorted(constants.items())),
    }


def render(manifest):
    return json.dumps(manifest, indent=2, sort_keys=True) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true",
                        help="exit non-zero if the checked-in manifest is stale")
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT)
    args = parser.parse_args()

    text = render(build_manifest())
    if args.check:
        if not args.out.exists():
            print("missing manifest: %s" % args.out, file=sys.stderr)
            return 1
        if args.out.read_text(encoding="utf-8") != text:
            print("manifest is stale: %s" % args.out, file=sys.stderr)
            print("run: python3 tools/protocol_manifest.py", file=sys.stderr)
            return 1
        print("protocol manifest is up to date")
        return 0

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(text, encoding="utf-8")
    print("wrote %s" % args.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())

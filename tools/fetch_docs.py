#!/usr/bin/env python3
"""Fetch the Artery AT32F421 manuals into docs/datasheets/.

The PDFs are not stored in the repository. Run this once per checkout, or use
`make fetch-docs`. Existing files are kept unless --force is given.
"""

import argparse
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEST = ROOT / "docs" / "datasheets"

DOCS = {
    "DS_AT32F421_V2.03_EN.pdf":
        "https://arterychip.com/download/DS/DS_AT32F421_V2.03_EN.pdf",
    "RM_AT32F421_EN_V2.04.pdf":
        "https://arterychip.com/download/RM/RM_AT32F421_EN_V2.04.pdf",
    "RM_AT32F421_CH_V2.05.pdf":
        "https://arterychip.com/download/RM/RM_AT32F421_CH_V2.05.pdf",
}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--force", action="store_true",
                        help="download even when the file already exists")
    args = parser.parse_args()

    DEST.mkdir(parents=True, exist_ok=True)
    for name, url in DOCS.items():
        target = DEST / name
        if target.exists() and not args.force:
            print("keep   %s" % target.relative_to(ROOT))
            continue
        print("fetch  %s" % name)
        try:
            with urllib.request.urlopen(url, timeout=120) as response:
                data = response.read()
        except Exception as exc:  # noqa: BLE001 - report and continue
            print("error  %s: %s" % (name, exc), file=sys.stderr)
            return 1
        target.write_bytes(data)
        print("wrote  %s (%d bytes)" % (target.relative_to(ROOT), len(data)))
    return 0


if __name__ == "__main__":
    sys.exit(main())

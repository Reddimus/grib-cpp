#!/usr/bin/env python3
"""Patch ecCodes 2.50.0 Template.cc so failed template lookups release `as`."""

from __future__ import annotations

import pathlib
import sys


def patch_template_cc(eccodes_src_dir: pathlib.Path) -> None:
    target = eccodes_src_dir / "src" / "eccodes" / "action" / "Template.cc"
    if not target.is_file():
        sys.exit(f"patch_eccodes: missing expected file: {target}")

    original = target.read_text(encoding="utf-8")

    # 1. Destroy & delete allocated section accessor `as` when template file lookup fails.
    old_not_found = (
        '                grib_context_log(p->h->context, GRIB_LOG_ERROR,\n'
        '                                 "Unable to find template %s from %s ", name_, fname);\n'
        '                return GRIB_FILE_NOT_FOUND;\n'
    )
    new_not_found = (
        '                grib_context_log(p->h->context, GRIB_LOG_ERROR,\n'
        '                                 "Unable to find template %s from %s ", name_, fname);\n'
        '                as->destroy(p->h->context);\n'
        '                delete as;\n'
        '                return GRIB_FILE_NOT_FOUND;\n'
    )

    # 2. Destroy & delete allocated section accessor `as` if `get_empty_template` fails.
    old_empty = (
        '            la = get_empty_template(p->h->context, &ret);\n'
        '            if (ret)\n'
        '                return ret;\n'
    )
    new_empty = (
        '            la = get_empty_template(p->h->context, &ret);\n'
        '            if (ret) {\n'
        '                as->destroy(p->h->context);\n'
        '                delete as;\n'
        '                return ret;\n'
        '            }\n'
    )

    updated = original
    for idx, (old, new) in enumerate(((old_not_found, new_not_found), (old_empty, new_empty)), 1):
        if new in updated:
            continue
        if old not in updated:
            sys.exit(f"patch_eccodes: pattern #{idx} not found in {target}")
        updated = updated.replace(old, new, 1)

    if updated != original:
        target.write_text(updated, encoding="utf-8")


def main() -> int:
    if len(sys.argv) != 2:
        sys.exit(f"Usage: {sys.argv[0]} <eccodes-source-dir>")
    patch_template_cc(pathlib.Path(sys.argv[1]))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

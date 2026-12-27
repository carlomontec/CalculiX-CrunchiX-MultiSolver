#!/usr/bin/env python3
"""
Regression test of the JSON export (ccx -j) against the .dat file of the same run.

A bar of C3D8 elements under tension, bending and shear in two steps. Every
*NODE PRINT / *EL PRINT set in the JSON file must contain the same nodes and
elements, in the same order and with the same values, as the .dat file. This
covers sets defined with GENERATE, which CalculiX stores as (first, last,
-increment), the meaning of the stress components, and the total time.

Usage: python test_NewLib/test_json_export.py --ccx build/CalculiX
"""

import argparse
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

NX = 6  # elements along the bar
# order of the stresses in the .dat file (see printout.f)
DAT_STRESS = ["sxx", "syy", "szz", "sxy", "sxz", "syz"]


def deck():
    nodes, elements = [], []
    for i in range(NX + 1):
        for j, (y, z) in enumerate(((0, 0), (1, 0), (1, 1), (0, 1))):
            nodes.append(f"{4 * i + j + 1},{i},{y},{z}")
    for i in range(NX):
        a = 4 * i
        elements.append(f"{i + 1}," + ",".join(str(a + k) for k in (1, 5, 6, 2, 4, 8, 7, 3)))
    last = 4 * NX
    step = ["*NODE PRINT,NSET=NRANGE,TOTALS=YES", "U,RF", "*NODE PRINT,NSET=NMIXED", "U",
            "*NODE PRINT,NSET=NLIST", "U", "*EL PRINT,ELSET=ERANGE,GLOBAL=YES", "S",
            "*EL PRINT,ELSET=ELIST,GLOBAL=YES", "S", "*END STEP"]
    return "\n".join(
        ["*NODE,NSET=NALL"] + nodes + ["*ELEMENT,TYPE=C3D8,ELSET=EALL"] + elements
        + ["*NSET,NSET=NRANGE,GENERATE", f"1,{last + 4},1",
           "*NSET,NSET=NMIXED,GENERATE", "2,10,4", "13,13,1", "20,28,2",
           "*NSET,NSET=NLIST", "3,7,12",
           "*ELSET,ELSET=ERANGE,GENERATE", f"1,{NX},1",
           "*ELSET,ELSET=ELIST", "2,5",
           "*MATERIAL,NAME=M", "*ELASTIC", "210000.,0.3",
           "*SOLID SECTION,ELSET=EALL,MATERIAL=M", "*BOUNDARY", "1,1,3", "2,1,3", "3,1,3", "4,1,3",
           "*STEP", "*STATIC", "1.,1.", "*CLOAD", f"{last + 1},1,10.", f"{last + 2},2,3.", f"{last + 3},3,-7."]
        + step + ["*STEP", "*STATIC", "1.,1.", "*CLOAD", f"{last + 1},1,20."] + step) + "\n"


def read_dat(path):
    """Blocks of the .dat file: (kind, set, time) -> [(number, values)], and totals."""
    blocks, rows = [], None
    for line in path.read_text().splitlines():
        head = re.match(r"\s*(total force|displacements|forces|stresses).*for set (\S+) and time\s+(\S+)", line)
        if head:
            kind, name, time = head.groups()
            rows = []
            blocks.append((kind, name, float(time), rows))
            continue
        fields = line.split()
        if rows is None or not fields:
            continue
        try:
            if blocks[-1][0] == "total force":
                rows.append((0, [float(f) for f in fields]))
            elif blocks[-1][0] == "stresses":
                if int(fields[1]) == 1:  # the JSON file has the first integration point
                    rows.append((int(fields[0]), [float(f) for f in fields[2:8]]))
            else:
                rows.append((int(fields[0]), [float(f) for f in fields[1:4]]))
        except ValueError:
            rows = None
    return blocks


def close(a, b, scale):
    return len(a) == len(b) and all(abs(x - y) <= 2e-6 * scale for x, y in zip(a, b))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--ccx", required=True, type=Path, help="CalculiX executable")
    ccx = parser.parse_args().ccx.resolve()
    errors = []
    with tempfile.TemporaryDirectory(prefix="ccx-json-") as folder:
        folder = Path(folder)
        (folder / "bar.inp").write_text(deck())
        run = subprocess.run([str(ccx), "-j", "bar"], cwd=folder, capture_output=True, text=True, timeout=300)
        if run.returncode or "Job finished" not in run.stdout:
            print(run.stdout[-2000:])
            return "ccx failed"
        data = json.loads((folder / "bar.json").read_text())
        dat = read_dat(folder / "bar.dat")

    times = [inc["total_time"] for step in data["steps"] for inc in step["increments"]]
    if times != [1.0, 2.0]:
        errors.append(f"total_time {times}, expected [1.0, 2.0]")

    checked = 0
    for kind, name, time, rows in dat:
        field = {"displacements": "U", "forces": "RF", "total force": "RF", "stresses": "S"}[kind]
        increment = data["steps"][int(round(time)) - 1]["increments"][-1]
        group = increment["element_sets" if field == "S" else "node_sets"]
        block = next((b for b in group.values() if b["field"] == field and b["set"].startswith(name)
                      and len(b["set"]) <= len(name) + 1), None)
        label = f"step {int(round(time))}, set {name}, {kind}"
        if block is None:
            errors.append(f"{label}: missing")
            continue
        checked += 1
        if kind == "total force":
            scale = max(abs(v) for row in block["values"] for v in row)
            if not close(block["total"], rows[0][1], scale):
                errors.append(f"{label}: {block['total']}, .dat {rows[0][1]}")
            continue
        if field == "S":
            numbers = [v["element"] for v in block["values"]]
            order = [block["components"].index(c) if c in block["components"] else None for c in DAT_STRESS]
            if None in order:
                errors.append(f"{label}: components {block['components']}, .dat {DAT_STRESS}")
                continue
            values = [[v["s"][k] for k in order] for v in block["values"]]
        else:
            numbers, values = block["nodes"], block["values"]
        if numbers != [n for n, _ in rows] or len(values) != len(rows):
            errors.append(f"{label}: numbers {numbers}, .dat {[n for n, _ in rows]}")
            continue
        scale = max(abs(v) for _, row in rows for v in row) or 1.0
        wrong = [n for n, v, (_, r) in zip(numbers, values, rows) if not close(v, r, scale)]
        if wrong:
            errors.append(f"{label}: values differ from the .dat file for {wrong}")

    if checked < 14:
        errors.append(f"only {checked} blocks compared")
    for error in errors:
        print("FAIL", error)
    if not errors:
        print(f"PASS JSON export agrees with the .dat file ({checked} blocks)")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())

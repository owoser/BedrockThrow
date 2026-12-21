# SPDX-License-Identifier: GPL-3.0-only
"""Check the stepped shell on its exact cut planes, without sampling pixels."""
from collections import deque
from pathlib import Path
import itertools
import json

path = Path(__file__).resolve().parents[1] / "assets/blockbench/m67_frag/m67_frag.bbmodel"
source = json.loads(path.read_text(encoding="utf8"))
body = [e for e in source["elements"] if e["name"] == "body"]
assert body and all(abs(angle) < 1e-8 for c in body for angle in c.get("rotation", []))
axes = []
for i in range(3):
    cuts = sorted({round(c[edge][i], 5) for c in body for edge in ("from", "to")})
    axes.append([cuts[0] - 1, *cuts, cuts[-1] + 1])
cells = {}
for cube in body:
    ranges = [range(axis.index(round(cube["from"][i], 5)), axis.index(round(cube["to"][i], 5)))
              for i, axis in enumerate(axes)]
    for point in itertools.product(*ranges):
        assert point not in cells, ("overlap", point)
        cells[point] = cube

# Work in Blockbench axes. A missing exterior face must fail even for a thin ledge.
directions = [("east","west"),("up","down"),("south","north")]
queue = deque([(0, 0, 0)])
outside = set(queue)
while queue:
    point = queue.popleft()
    for dim, names in enumerate(directions):
        for step, face in zip((-1,1), names):
            neighbor = list(point)
            neighbor[dim] += step
            if not 0 <= neighbor[dim] < len(axes[dim])-1:
                continue
            neighbor = tuple(neighbor)
            if neighbor in cells:
                # The topmost boundary is checked too, independently of the cap.
                assert cells[neighbor]["faces"][face].get("texture") is not None, (neighbor,face)
            elif neighbor not in outside:
                outside.add(neighbor)
                queue.append(neighbor)
total = len(axes[0])-1
for axis in axes[1:]:
    total *= len(axis)-1
assert total > len(cells) + len(outside), "expected an enclosed cavity"
print("PASS: disjoint shell pieces, enclosed cavity and no missing exterior faces")

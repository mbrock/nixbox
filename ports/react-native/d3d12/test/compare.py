# compare.py REFERENCE CANDIDATE FRAME... : per-frame pixel differences
# between two directories of frame-<n>.ppm files. Fails when a frame differs
# by more than rasterizer and 8-bit blending rounding explain.
import sys


def read_ppm(path):
    with open(path, "rb") as file:
        data = file.read()
    fields, position = [], 0
    while len(fields) < 4:
        while data[position:position + 1].isspace():
            position += 1
        start = position
        while not data[position:position + 1].isspace():
            position += 1
        fields.append(data[start:position])
    assert fields[0] == b"P6" and fields[3] == b"255", path
    return int(fields[1]), int(fields[2]), data[position + 1:]


reference, candidate, frames = sys.argv[1], sys.argv[2], sys.argv[3:]
failed = False
for frame in frames:
    width, height, expected = read_ppm(f"{reference}/frame-{frame}.ppm")
    size = read_ppm(f"{candidate}/frame-{frame}.ppm")
    assert size[:2] == (width, height), frame
    actual = size[2]
    pixels = width * height
    total = worst = 0
    over = {2: 0, 8: 0, 32: 0}
    for index in range(pixels):
        difference = max(abs(expected[index * 3 + c] - actual[index * 3 + c]) for c in range(3))
        total += difference
        worst = max(worst, difference)
        for limit in over:
            if difference > limit:
                over[limit] += 1
    share = {limit: 100.0 * count / pixels for limit, count in over.items()}
    # Edge pixels may land on either side of a triangle under different fill
    # conventions; everything else must agree to within rounding.
    ok = total / pixels < 0.5 and share[8] < 0.5 and share[32] < 0.2
    failed |= not ok
    print(f"frame {frame}: mean {total / pixels:.3f}, max {worst}, "
          f">2: {share[2]:.3f}%, >8: {share[8]:.3f}%, >32: {share[32]:.3f}% "
          f"{'ok' if ok else 'FAIL'}")
sys.exit(1 if failed else 0)

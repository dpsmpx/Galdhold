#!/usr/bin/env python3
"""
Насколько разошлись два мира: каталоги `worldhash --dump` двух платформ.

  python3 tools/worldhash/compare.py КАТ_А КАТ_Б

По каждому чанку, где воксели разные, — сколько блоков разошлось
(сравнение поблочное, порядок вокселей не важен). Код возврата 1 —
разошлось хоть что-то.
"""
import os
import struct
import sys

def load(path):
    with open(path, "rb") as f:
        data = f.read()
    return struct.unpack("<%dH" % (len(data) // 2), data)


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    a, b = sys.argv[1], sys.argv[2]
    names = sorted(n for n in os.listdir(a) if n.endswith(".vox"))
    differ = 0
    for n in names:
        other = os.path.join(b, n)
        if not os.path.exists(other):
            differ += 1
            print("  %-40s нет во втором каталоге" % n)
            continue
        va, vb = load(os.path.join(a, n)), load(other)
        diff = sum(1 for x, y in zip(va, vb) if x != y) + abs(len(va) - len(vb))
        if diff:
            differ += 1
            print("  %-40s блоков разных %5d из %d (%.2f%%)"
                  % (n, diff, len(va), 100.0 * diff / len(va)))
    print("чанков разных: %d из %d" % (differ, len(names)))
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())

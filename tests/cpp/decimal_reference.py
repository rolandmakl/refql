"""Cross-check the C++20 kernel against Python's arbitrary-precision rationals."""
from fractions import Fraction
import math
import random
import subprocess
import sys

rng = random.Random(32)
limit = 2**63


def coefficient():
    return rng.choice([-limit, limit - 1, 0, -1, 1, rng.randrange(-limit, limit),
                       rng.randrange(-10**9, 10**9), 10**rng.randrange(19)])


def reference(op, a, sa, b, sb, scale, mode):
    x, y = Fraction(a, 10**sa), Fraction(b, 10**sb)
    if op == 3 and not y:
        return "error"
    v = (x+y, x-y, x*y, x/y if y else 0, x)[op] * 10**scale
    if mode == 0 and v.denominator != 1:
        return "error"
    away = math.floor(abs(v) + Fraction(1, 2)) * (-1 if v < 0 else 1)
    n = (int(v), int(v), math.floor(v), math.ceil(v), away, round(v))[mode]
    return str(n) if -limit <= n < limit else "error"


cases = []
for i in range(50000):
    op = i % 5
    sa, sb = rng.randrange(19), rng.randrange(19)
    target = max(sa, sb) if op < 2 else rng.randrange(19)
    cases.append((op, coefficient(), sa, coefficient(), sb, target, rng.randrange(6)))
data = "".join(" ".join(map(str, case)) + "\n" for case in cases)
out = subprocess.check_output([sys.argv[1], "--reference"], input=data, text=True).splitlines()
if len(out) != len(cases):
    raise ValueError("incorrect result count")
for case, value in zip(cases, out):
    expected = reference(*case)
    if value != expected:
        raise ValueError((case, value, expected))
print(len(cases), "exact rational comparisons passed")

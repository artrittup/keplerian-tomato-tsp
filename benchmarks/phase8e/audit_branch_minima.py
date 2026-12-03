"""Audit Lambert branch absence with 80-digit minima and independent endpoint closure."""

import argparse
from pathlib import Path
import re

import mpmath as mp


MU = 4904869500000
SLOTS_PER_DIRECTION = 41


def doubles(text):
    return tuple(mp.mpf(float(value)) for value in text.split())


def norm(vector):
    return mp.sqrt(mp.fsum(value**2 for value in vector))


def subtract(a, b):
    return tuple(x - y for x, y in zip(a, b))


def bisect(function, lo, hi):
    if not function(lo) <= 0 <= function(hi):
        raise ValueError("Root has no sign-changing bracket")
    for _ in range(265):
        mid = (lo + hi) / 2
        if function(mid) < 0:
            lo = mid
        else:
            hi = mid
    return (lo + hi) / 2


def minimum_time(r1, r2, direction, revolutions):
    chord = norm(subtract(r1, r2))
    s = (norm(r1) + norm(r2) + chord) / 2
    lam = mp.sqrt(1 - chord / s)
    if (r1[0]*r2[1] - r1[1]*r2[0] < 0) != bool(direction):
        lam = -lam

    def time_and_slope(x):
        u = 1 - x*x
        y = mp.sqrt(1 - lam*lam*u)
        psi = mp.acos(x*y + lam*u)
        time = ((psi + revolutions*mp.pi)/mp.sqrt(u) - x + lam*y)/u
        return time, (3*time*x - 2 + 2*lam**3*x/y)/u

    x = bisect(lambda x: time_and_slope(x)[1], mp.mpf(0), 1-mp.mpf("1e-30"))
    # Initial Halley step in the reference's revolution-bound calculation.
    t0 = mp.acos(lam) + lam*mp.sqrt(1-lam*lam) + revolutions*mp.pi
    curvature = 3*t0 + 2*lam**3/mp.sqrt(1-lam*lam)
    first_halley = 2*curvature / (curvature**2 - 16)
    return time_and_slope(x)[0] / mp.sqrt(2*MU/s**3), first_halley


def stumpff(z):
    if z > 0:
        a = mp.sqrt(z)
        return (1-mp.cos(a))/z, (a-mp.sin(a))/a**3
    if z < 0:
        a = mp.sqrt(-z)
        return (mp.cosh(a)-1)/(-z), (mp.sinh(a)-a)/a**3
    return mp.mpf(1)/2, mp.mpf(1)/6


def closure(r1, r2, v1, v2, seconds):
    root_mu = mp.sqrt(MU)
    radius = norm(r1)
    alpha = 2/radius - norm(v1)**2/MU
    sigma = mp.fsum(a*b for a,b in zip(r1,v1))/root_mu

    def residual(chi):
        c, s = stumpff(alpha*chi**2)
        return sigma*chi**2*c + (1-alpha*radius)*chi**3*s + radius*chi - root_mu*seconds

    hi = max(mp.mpf(1), root_mu*seconds/radius)
    for _ in range(120):
        if residual(hi) >= 0:
            break
        hi *= 2
    chi = bisect(residual, mp.mpf(0), hi)
    c, s = stumpff(alpha*chi**2)
    f = 1-chi**2*c/radius
    g = seconds-chi**3*s/root_mu
    arrival = tuple(f*a + g*b for a,b in zip(r1,v1))
    r = norm(arrival)
    df = root_mu*(alpha*chi**3*s-chi)/(r*radius)
    dg = 1-chi**2*c/r
    velocity = tuple(df*a + dg*b for a,b in zip(r1,v1))
    return norm(subtract(arrival,r2)), norm(subtract(velocity,v2))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("inputs", type=Path)
    parser.add_argument("comparison", type=Path)
    args = parser.parse_args()
    rows = args.inputs.read_text(encoding="ascii").splitlines()[1:]
    report = args.comparison.read_bytes()
    report = report.decode("utf-16" if report.startswith((bytes.fromhex("fffe"), bytes.fromhex("feff"))) else "utf-8")
    pattern = r"^branch_mismatch row=(\d+) slot=(\d+) cpu=(\d+) gpu=(\d+) cpu_launch=(.*?) cpu_arrival=(.*?) gpu_launch="
    cases = re.findall(pattern, report, re.MULTILINE)
    if not cases:
        raise ValueError("No mismatched branches in comparison output")

    mp.mp.dps = 80
    passed = True
    for row, slot, cpu, gpu, v1, v2 in cases:
        direction, branch = divmod(int(slot), SLOTS_PER_DIRECTION)
        values = doubles(rows[int(row)].split(maxsplit=1)[1])
        seconds, r1, r2 = values[0], values[1:4], values[4:7]
        if gpu != "0" or branch == 0:
            raise ValueError(f"Row {row} slot {slot} requires a different audit")
        minimum, first_guess = minimum_time(r1, r2, direction, (branch+1)//2)
        gap = minimum - seconds
        passed &= gap > 0
        print(f"row={row} slot={slot} cpu={cpu} gap_seconds={mp.nstr(gap,12)} "
              f"pykep_first_halley_x={mp.nstr(first_guess,12)}", end="")
        if cpu == "1":
            position, velocity = closure(r1, r2, doubles(v1), doubles(v2), seconds)
            print(f" closure_m={mp.nstr(position,12)} closure_mps={mp.nstr(velocity,12)}", end="")
        print()
    return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())

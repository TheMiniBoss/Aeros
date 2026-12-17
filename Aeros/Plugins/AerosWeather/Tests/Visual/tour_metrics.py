"""Compare single-funnel AerosTour runs with -AerosTraceAnchors and profilegpu."""
import math
import re
import sys
from pathlib import Path


ANCHOR = re.compile(
    r"attach tornado id=(\d+) t=([\d.]+) foot=([-\d.]+),([-\d.]+) "
    r"top=([-\d.]+),([-\d.]+) rho=([-\d.]+)"
)
GPU = re.compile(r"([\d.]+) ms\s+┃\s+AerosClouds\s+┃")


def report(path):
    gpu, density, changes, acceleration, separation = [], [], [], [], []
    previous = speed = last_dt = None
    ended = False
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if "Log file closed" in line:
            ended = True
        timing = GPU.search(line)
        if timing:
            gpu.append(float(timing[1]))
        if "Aeros tour: camera at" in line:
            previous = speed = None
        match = ANCHOR.search(line)
        if not match:
            continue
        parent, t, x, y, u, v, rho = map(float, match.groups())
        density.append(rho)
        separation.append(math.hypot(u-x, v-y) / 100)
        if previous:
            old_parent, old_t, old_x, old_y = previous
            dt = t - old_t
            # Time is rounded to 0.1 ms. Skip duplicate samples and hitches.
            if old_parent == parent and 0 < dt <= 0.08:
                new_speed = math.hypot(x-old_x, y-old_y) / (100 * dt)
                if speed is not None:
                    changes.append(abs(new_speed - speed))
                    acceleration.append(2 * changes[-1] / (dt + last_dt))
                speed, last_dt = new_speed, dt
            else:
                speed = None
        previous = parent, t, x, y

    print(path.name, "GPU ms in tour order", gpu)
    if not ended or not changes or not gpu:
        raise ValueError(f"{path}: incomplete tour or missing single-funnel trace")
    print(f"  samples {len(density)}, min density {min(density):.3f}, "
          f"max horizontal lean {max(separation):.1f} m")
    for name, values in (("speed change (m/s)", changes),
                         ("absolute tangential acceleration (m/s^2)", acceleration)):
        values.sort()
        print(f"  {name} p95 {values[int(len(values)*0.95)]:.2f}, max {values[-1]:.2f}")
    if min(density) < 0.38:
        raise ValueError(f"{path}: rendered funnel below attachment threshold")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit("Usage: tour_metrics.py <tour.log> [other.log ...]")
    for filename in sys.argv[1:]:
        report(Path(filename))

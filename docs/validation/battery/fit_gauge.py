"""Recreate the marked gauge knots using NumPy and ten verified discharge runs."""
import numpy as np
from check_runs import check

if __name__ == "__main__":
    _, minute, mv, duration = np.array(check(), dtype=float).T
    # Fit the interior of a continuous piecewise linear curve. Fix both ends
    # using the approximate raw cutoff on this unit and its saved full mark.
    knots = [3255, 3400, 3550, 3650, 3730, 3800, 3840, 3880, 3900, 3930,
             3950, 3980, 4016]
    basis = np.array([np.interp(mv, knots, row) for row in np.eye(len(knots))]).T
    weight = np.sqrt(duration)
    target = 100 * (1 - minute / 300)
    fit, _, rank, _ = np.linalg.lstsq(basis[:, 1:-1] * weight[:, None],
                                     (target - 100*basis[:, -1]) * weight, rcond=None)
    assert rank == len(knots) - 2
    bp = np.r_[0, np.rint(fit*10)*10, 10000].astype(int)
    assert (np.diff(bp) > 0).all()
    print(", ".join(f"{{{v},{b}}}" for v, b in zip(knots, bp)))

"""Build the art set's palette: the game colours the sprites use, at most 192 of them."""
import numpy as np

LIMIT = 192


def build_palette(used, game_palette):
    """used: set of game palette indices. Returns (palette list of (r,g,b), remap 256 -> set index, 255 stays)."""
    used = sorted(i for i in used if i != 255)
    remap = {255: 255}
    if len(used) <= LIMIT:
        pal = [game_palette[i] for i in used]
        for n, i in enumerate(used):
            remap[i] = n
        return pal, remap
    # Too many: merge the closest pairs, weighted by nothing (the art is small).
    cols = {i: np.array(game_palette[i], dtype=float) for i in used}
    groups = {i: [i] for i in used}
    while len(groups) > LIMIT:
        keys = list(groups)
        best, bd = None, 1e18
        for a in range(len(keys)):
            for b in range(a + 1, len(keys)):
                d = float(((cols[keys[a]] - cols[keys[b]]) ** 2).sum())
                if d < bd:
                    best, bd = (keys[a], keys[b]), d
        a, b = best
        groups[a] += groups.pop(b)
    pal = []
    for n, (k, members) in enumerate(sorted(groups.items())):
        pal.append(game_palette[k])
        for m in members:
            remap[m] = n
    return pal, remap

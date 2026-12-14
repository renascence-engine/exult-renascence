"""Pixel-art scalers for the hi-res overlay art.

Scale2x and Scale3x are the AdvanceMAME algorithms (GPL-2.0-or-later), the same family as the engine's
imagewin/scale_2x.h. They never blend: a scaled sprite holds exactly the source's palette indices, so
the art keeps its Ultima colours and needs no re-quantising. 4x is Scale2x applied twice.
"""
import numpy as np

T = 255


def _pad(a):
    return np.pad(a, 1, mode="edge")


def scale2x(a):
    p = _pad(a)
    b, d, e, f, h = p[:-2, 1:-1], p[1:-1, :-2], p[1:-1, 1:-1], p[1:-1, 2:], p[2:, 1:-1]
    same = (b != h) & (d != f)
    e0 = np.where(same & (d == b), d, e)
    e1 = np.where(same & (b == f), f, e)
    e2 = np.where(same & (d == h), d, e)
    e3 = np.where(same & (h == f), f, e)
    out = np.empty((a.shape[0] * 2, a.shape[1] * 2), dtype=a.dtype)
    out[0::2, 0::2], out[0::2, 1::2], out[1::2, 0::2], out[1::2, 1::2] = e0, e1, e2, e3
    return out


def scale3x(a):
    p = _pad(a)
    A, B, C = p[:-2, :-2], p[:-2, 1:-1], p[:-2, 2:]
    D, E, F = p[1:-1, :-2], p[1:-1, 1:-1], p[1:-1, 2:]
    G, H, I = p[2:, :-2], p[2:, 1:-1], p[2:, 2:]
    ok = (B != H) & (D != F)
    e0 = np.where(ok & (D == B), D, E)
    e1 = np.where(ok & (((D == B) & (E != C)) | ((B == F) & (E != A))), B, E)
    e2 = np.where(ok & (B == F), F, E)
    e3 = np.where(ok & (((D == B) & (E != G)) | ((D == H) & (E != A))), D, E)
    e4 = E
    e5 = np.where(ok & (((B == F) & (E != I)) | ((H == F) & (E != C))), F, E)
    e6 = np.where(ok & (D == H), D, E)
    e7 = np.where(ok & (((D == H) & (E != I)) | ((H == F) & (E != G))), H, E)
    e8 = np.where(ok & (H == F), F, E)
    out = np.empty((a.shape[0] * 3, a.shape[1] * 3), dtype=a.dtype)
    for i, e in enumerate((e0, e1, e2, e3, e4, e5, e6, e7, e8)):
        out[i // 3::3, i % 3::3] = e
    return out


def upscale(a, scale):
    a = np.asarray(a, dtype=np.uint8)
    if scale == 2:
        return scale2x(a)
    if scale == 3:
        return scale3x(a)
    if scale == 4:
        return scale2x(scale2x(a))
    raise ValueError("scale must be 2, 3 or 4")

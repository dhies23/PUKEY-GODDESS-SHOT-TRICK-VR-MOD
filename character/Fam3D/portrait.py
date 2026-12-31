"""Shared STAND1 colour ramps and landmark fit for PMX / Blender, before axis conversion."""
import numpy as np
from PIL import Image


def fit(xyz, rest, brow, iris=False):
    # The same rest-space mask is used for every shape. Closed rims must meet.
    x, y, z = rest.T
    mask = (np.clip((np.abs(x) - .06) / .095, 0, 1) *
            np.clip((-.20 - z) / .10, 0, 1) *
            np.clip((.49 - np.abs(y - 11.015)) / .23, 0, 1))
    xyz[:, 1] += (xyz[:, 1] - 11.015) * (.16 * mask)
    if iris:
        xyz[:, 0] += (xyz[:, 0] - np.sign(x) * .345) * .13
        xyz[:, 1] += (xyz[:, 1] - 11.015) * .066
    if brow.any():
        # The reference draws the eyebrows across the fringe. Follow its depth.
        w = np.clip((np.abs(x[brow]) - .19) / .34, 0, 1)
        xyz[brow, 2] = -.965 + .280 * w
        centre = 11.467 - .066 * ((np.abs(x[brow])-.346)/.19)**2
        xyz[brow, 1] += .014 + .46 * (y[brow]-centre)
    return xyz


def streak(p):
    # Map the entire lock continuously so the thin streak tapers across UV seams.
    return np.column_stack((1048 + p[:,0]*1000, 3420 + (1.68-p[:,2])*2000))


def paint(pic):
    # Work in the original artist's UV islands. Leave the protected ink, mouth,
    # glove and clothing swatches outside those islands in their original places.
    p = np.array(pic)
    face = p[2324:3196, 1204:2076, :3]
    y, x = np.indices(face.shape[:2])
    u = np.abs(x + .5 - 436)
    tone = face[:, :, 0].astype(float)
    skin = tone > 68
    white = skin & (u > 195) & (y < 220)
    ramp = np.clip((tone - 207) * .52, -24, 7)
    face[skin] = np.array([224, 151, 153]) + ramp[skin, None]
    face[white] = (197, 184, 184)
    face[~skin] = (7, 3, 7)
    # Interrupted, tapering arcs follow the mouth UV seam on both lip rows.
    lip = (u > 6) & (u < 35) & (np.abs(y - (617 - 7 * (u / 33) ** 2)) < 3.7)
    face[lip] = (29, 8, 14)
    lower = 544 - 12 * ((u-114)/40)**2
    face[(u > 81) & (u < 149) & (np.abs(y - lower) < 2.85)] = (21, 6, 13)
    # Unequal highlights and two satellite dots on the rose eye; no glossy
    # highlight on the charcoal eye apart from its slightly tilted cross.
    for cx in (383, 737):
        tile = p[3540:3950, cx-170:cx+170, :3]
        y, x = np.indices(tile.shape[:2])
        x = (x - 170) / 156
        y = (y - 204) / 193
        tile[:] = (5, 3, 6)
        inside = (x/.79)**2 + (y/.825)**2 < 1
        if cx == 383:
            tile[inside] = (37, 37, 37)
            tile[((np.abs(x+.055*y)<.090) & (np.abs(y)<.69)) |
                 ((np.abs(y+.055*x)<.064) & (np.abs(x)<.55))] = (230,230,230)
        else:
            tile[inside] = (240,87,124)
            for xx, yy, rx, ry, col in (
                (.06,-.57,.46,.19,(252,250,246)),(.04,.565,.46,.205,(255,216,225)),
                (.10,.047,.135,.16,(194,44,87)),(.10,.01,.072,.11,(255,223,229)),
                (-.43,.33,.060,.046,(255,211,225)),(-.32,.435,.076,.050,(254,190,207))):
                tile[inside & (((x-xx)/rx)**2 + ((y-yy)/ry)**2 < 1)] = col
    p[3996:4012,1004:1020,:3] = (209,92,103)
    # The astonished eye in STANDBY 07 carries a ring rather than a cross.
    # Use an unused island between the old eye and the right glove.
    y, x = np.indices((410,340))
    r = np.hypot((x-170)/156, (y-204)/193)
    ring = p[3340:3750,1813:2153,:3]
    ring[:] = (5,3,6)
    ring[r < .84] = (37,37,37)
    ring[(np.abs(r-.48)<.038) | (r<.115)] = (231,230,230)
    p[3340:3750,1813:2153,3] = 255
    y, x = np.indices((300,96))
    t = np.clip((y-27)/242,0,1)
    band = np.abs(x - 51 - 11*np.sin(3.5*t) + 5*t)
    half = 9.6 * np.sin(np.pi*t)**.7
    lock = p[3420:3720,1000:1096,:3]
    lock[:] = (205,119,138)
    lock[np.abs(y-195-.26*x)<5] = (232,152,169)
    lock[(band < half+1.25) & (half > .1)] = (41,15,26)
    lock[band < half] = (205,204,210)
    # Shift the two hair islands off violet while preserving painted occlusion.
    hair = p[1108:2216, :2216, :3]
    rose = (hair[:,:,0] > 65) & (hair[:,:,0] > hair[:,:,1])
    hair[rose] = np.clip(hair[rose] * [1.14, 1.19, .93] + [1, 4, 2], 0, 255)
    return Image.fromarray(p)

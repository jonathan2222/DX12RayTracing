"""Draws finished renders with ink, without starting Blender: python draw.py march town"""
import sys, os, numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hatch
# Smoke columns: u, v of the foot, width, lean, height, darkness.
FAR = dict(columns=[(.30, .50, .10, -.10, .55, .30), (.86, .46, .13, .16, .60, .26), (.55, .50, .05, .08, .35, .5)], horizon=.52)
SHOTS = {
    "march": dict(median=.36, sky=FAR, hud=False), "shoulder": dict(median=.33, sky=FAR, hud=False), "pov": dict(median=.33, sky=FAR, hud=False),
    "trench": dict(median=.16, fog=(7, 32, .84), sky=dict(columns=[(.56, .42, .10, .10, .6, .4)], horizon=.42), hud=False),
    "town": dict(median=.21, fog=(9, 60, .70), sky=dict(columns=[(.40, .45, .07, -.05, .6, .3)], horizon=.40)),
    "tank": dict(median=.38, sky=dict(columns=[(.62, .50, .14, .12, .62, .22), (.05, .45, .10, .05, .5, .3), (.88, .52, .06, .1, .4, .4)], horizon=.50), blasts=[(.73, .53, .17, 24)]),
    "ruin": dict(median=.16, fog=(9, 42, .84), sky=dict(columns=[(.62, .5, .08, .1, .5, .5)], horizon=.52)),
    "combat": dict(median=.34, sky=dict(columns=[(.35, .52, .07, .06, .5, .45)], horizon=.52), blasts=[(.80, .60, .56, 9)]),
    "after": dict(median=.36, sky=dict(columns=[(.75, .42, .10, .1, .5, .3)], horizon=.42), hud=False),
}
PAINT = {"study": dict(exposure=2.4), "question": dict(exposure=2.5), "shelf": dict(exposure=1.8), "book": dict(exposure=1.2, vignette=.5)}
if __name__ == "__main__":
    for n in sys.argv[1:]:
        up = lambda: np.load(os.path.join(hatch.TMP, n+"_cam.npy")) @ np.array([0, 0, 1.])
        if n == "pages": hatch.pages()
        elif n == "steps":                                          # The same picture with more and more ink.
            up = lambda: np.load(os.path.join(hatch.TMP, "shoulder_cam.npy")) @ np.array([0, 0, 1.])
            for k in (0, 1, 2, 5): hatch.draw("shoulder", up(), **{**SHOTS["shoulder"], "layers": k, "wash_on": k == 5, "crop": (.28, .26, .44, .44), "out": os.path.join(hatch.OUT, "step%d.jpg" % k)})
        elif n in PAINT: hatch.paint(n, up(), **PAINT[n])
        else: hatch.draw(n, up(), **SHOTS[n])

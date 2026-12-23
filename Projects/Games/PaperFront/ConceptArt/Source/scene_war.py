"""The drawn world: the plate in the book, the camera move into it, and the places the player fights in."""
import sys, os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from kit import *
NP = lambda *a: np.array(a, float)
def mats():
    return dict(mud=mat("mud", (.26, .23, .20), .8, noise=.4, scale=3, bump=.8), wood=mat("wood", (.20, .17, .13), .9, noise=.5, scale=7, stretch=(1, 1, .12), bump=.7), plank=mat("plank", (.27, .23, .18), .9, noise=.5, scale=6, stretch=(.15, 1, 1), bump=.7), stone=mat("stone", (.36, .33, .30), .95, noise=.4, scale=2.2, bump=.7),
        rock=mat("rock", (.30, .27, .24), .9, noise=.4, scale=3, bump=.5), iron=mat("iron", (.07, .07, .07), .6, .4), steel=mat("steel", (.24, .23, .21), .7, .2, noise=.35, scale=3, bump=.3), bag=mat("bag", (.36, .32, .26), 1, noise=.3, scale=9, bump=.4), blood=mat("blood", (.4, .02, .02), .4, index=99),
        water=mat("water", (.55, .55, .55), .06, spec=1), glow=mat("glow", (1, .9, .7), 1, emit=5), cloth=mat("cloth", (.4, .4, .4), 1))
def boxes(c, size, rot, m, index, jitter=0, seed=0):
    """Many boxes in one mesh: centres, sizes and rotation angles, all [n, 3]."""
    c, size, rot = np.asarray(c, float), np.asarray(size, float), np.asarray(rot, float); n = len(c); g = np.random.default_rng(seed)
    v = np.array([(i, j, k) for i in (-.5, .5) for j in (-.5, .5) for k in (-.5, .5)])[None].repeat(n, 0)*size[:, None]
    if jitter: v += g.normal(0, jitter, v.shape)*size[:, None]
    for a, (p, q) in ((0, (1, 2)), (1, (2, 0)), (2, (0, 1))):
        co, si = np.cos(rot[:, a])[:, None], np.sin(rot[:, a])[:, None]; x, y = v[..., p].copy(), v[..., q].copy(); v[..., p] = x*co-y*si; v[..., q] = x*si+y*co
    v = (v+c[:, None]).reshape(-1, 3); F = np.array([(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)])
    f = (F[None]+np.arange(n)[:, None, None]*8).reshape(-1, 4); return mesh("boxes", v.tolist(), f.tolist(), m, index)
def rubble(fn, x0, x1, y0, y1, n, m, seed=1, size=(.05, .32), clear=None, planks=.12, near=1.6):
    """Broken stone and timber over the ground. clear(x, y) is True where it must stay open."""
    g = np.random.default_rng(seed); y = y0+(y1-y0)*g.random(n)**near; x = g.uniform(x0, x1, n)*np.clip((y+4)/12, .4, 1.6)
    if clear is not None: k = ~clear(x, y); x, y = x[k], y[k]
    n = len(x); s = size[0]+(size[1]-size[0])*g.random(n)**2.6; pl = g.random(n) < planks; sz = np.stack([s*g.uniform(.8, 1.8, n), s*g.uniform(.6, 1.2, n), s*g.uniform(.35, .8, n)], 1); sz[pl] = np.stack([g.uniform(.5, 1.7, n), g.uniform(.07, .16, n), g.uniform(.03, .06, n)], 1)[pl]
    z = fn(x, y)+sz[:, 2]*.25; rot = np.stack([g.normal(0, .35, n), g.normal(0, .35, n), g.uniform(0, 6.28, n)], 1)
    for i, k in enumerate((~pl, pl)):
        if k.any(): boxes(np.stack([x, y, z], 1)[k], sz[k], rot[k], m["plank"] if i else m["rock"], 5+i, 0 if i else .13, seed)
def wall(a, b, top, m, holes=(), index=20, thick=.42, bs=(.52, .30), seed=0, z0=-.2):
    """Masonry from a to b, with a broken top edge top(s) and holes (s0, s1, z0, z1, arched)."""
    a, b = NP(*a), NP(*b); L = np.linalg.norm(b-a); d = (b-a)/L; yaw = math.atan2(d[1], d[0]); g = np.random.default_rng(seed); C, S_, R = [], [], []
    for r in range(int(16/bs[1])):
        zc = z0+(r+.5)*bs[1]
        for q in range(int(L/bs[0])+2):
            s = (q+(r % 2)*.5)*bs[0]
            if s > L or zc > top(s)+g.normal(0, .12): continue
            if any(h[0] < s < h[1] and h[2] < zc < h[3]-(((s-(h[0]+h[1])/2)/((h[1]-h[0])/2))**2*(h[1]-h[0])*.55 if h[4] else 0) for h in holes): continue
            o = g.normal(0, .015); C.append((a[0]+d[0]*s-d[1]*o, a[1]+d[1]*s+d[0]*o, zc)); S_.append((bs[0]-.02, thick, bs[1]-.02)); R.append((0, 0, yaw))
    if C: return boxes(C, S_, R, m["stone"], index, .012, seed)
def jag(h, seed, amp=1.2, f=.6): return lambda s: h+amp*2*float(noise2(NP(s+seed*13.7), NP(seed*3.1), f, seed, 4)[0])
def skyline(m, y, seed, n=9, x0=-45, x1=45, h=(3, 9)):
    """Ruined houses far away, as broken outlines."""
    g = random.Random(seed)
    for i in range(n):
        x = x0+(x1-x0)*(i+g.random()*.8)/n; w = g.uniform(3, 8); H = g.uniform(*h); ho = [(k*1.6+.5, k*1.6+1.2, f+.9, f+2.2, False) for k in range(int(w/1.6)) for f in (0, 2.9, 5.8) if g.random() < .8]
        wall((x, y+g.uniform(-4, 4)), (x+w, y+g.uniform(-4, 4)), jag(H, seed+i, 2.4, .5), m, ho, 200+i, bs=(.34, .2), seed=i)
def splatter(at, U, V, r, m, seed=0, fn=None, drip=0, n=70, on=None):
    """Blood thrown on a wall or on the ground: a ragged heart, spikes, drops, and runs down the wall."""
    g = np.random.default_rng(seed); at, U, V = NP(*at), NP(*U), NP(*V); N = np.cross(U, V); vs, fs = [], []
    def blob(cx, cy, rad):
        b = len(vs); q = len(rad); pts = [(cx, cy)]+[(cx+rad[i]*f*math.cos(i/q*6.2832), cy+rad[i]*f*math.sin(i/q*6.2832)) for f in (.5, 1) for i in range(q)]
        if on and not all(on(at+U*x+V*y) for x, y in pts): return      # A drop that would miss the wall.
        for x, y in pts:
            p = at+U*x+V*y
            if fn: p[2] = fn(NP(p[0]), NP(p[1]))[0]+.035
            vs.append(tuple(p+(N*.012*g.random() if not fn else 0)))
        fs.extend([(b, b+1+i, b+1+(i+1) % q) for i in range(q)]+[(b+1+i, b+1+q+i, b+1+q+(i+1) % q, b+1+(i+1) % q) for i in range(q)])
    blob(0, 0, r*(.30+.22*np.abs(noise2(np.cos(np.arange(120)/120*6.2832)*2+seed, np.sin(np.arange(120)/120*6.2832)*2, 1, 2, 4))*4+.40*g.random(120)**9)*(1+.35*np.sin(np.arange(120)/120*6.2832+seed)))
    for i in range(n): a, d = g.uniform(0, 6.28), r*(.35+g.exponential(.42)); blob(math.cos(a)*d, math.sin(a)*d, r*g.uniform(.012, .11)*(1.2-min(d/r, 1.1)*.8)*(.7+.6*g.random(12)))
    for i in range(drip): x = g.uniform(-.38, .38)*r; L = r*g.uniform(.5, 1.7); w = r*g.uniform(.015, .04); b = len(vs); [vs.append(tuple(at+U*(x+s)+V*y+N*.014)) for s, y in ((-w, 0), (w, 0), (w*.6, -L), (-w*.6, -L))]; fs.append((b, b+1, b+2, b+3))
    return mesh("splatter", vs, fs, m["blood"], 98)
def posts(fn, pts, m, seed=0, h=(.8, 1.9)):
    g = random.Random(seed)
    for i, (x, y) in enumerate(pts): z = float(fn(NP(x), NP(y))[0]); H = g.uniform(*h); box((.13, .13, H+.6), (x, y, z+H/2-.25), m["wood"], (g.gauss(0, .16), g.gauss(0, .16), g.random()*3), .015, 30+i % 6)
def airship(at, L, m, yaw=0):
    r = link(bpy.data.objects.new("airship", None)); r.location = at; r.rotation_euler = (0, math.radians(-9), yaw); n = 24
    lathe([(L*.105*max(0, 1-abs(2*i/n-1)**2.6)**.75+.001, L*(i/n-.5)) for i in range(n+1)], (0, 0, 0), m["steel"], 14, (0, math.pi/2, 0), 80, r)
    for a in range(4): box((L*.12, L*.10, L*.008), (-L*.43, math.cos(a*1.571)*L*.07, math.sin(a*1.571)*L*.07), m["iron"], (a*1.571, 0, 0), 0, 81, parent=r)
    for x in (-.12, .16): box((L*.09, L*.03, L*.025), (x*L, 0, -L*.118), m["iron"], (0, 0, 0), L*.006, 82, parent=r)
def tank(at, yaw, m, tilt=(0, 0)):
    """British heavy tank: two tall track frames, a hull and a gun on each side."""
    r = link(bpy.data.objects.new("tank", None)); r.location = at; r.rotation_euler = (tilt[0], tilt[1], yaw); P = [(-3.95, 1.05), (-3.6, .35), (-2.6, .05), (1.6, .0), (2.9, .45), (4.0, 1.45), (4.05, 1.95), (3.4, 2.35), (1.8, 2.5), (-2.4, 2.05), (-3.7, 1.55)]
    for s in (-1, 1):
        for w, k, mm, idx in ((.26, .93, "steel", 60), (.29, .62, "steel", 61)):
            Q = [(x*k, 1.2+(z-1.2)*k) for x, z in P]; n = len(Q); v = [(x, s*1.55+o, z) for o in (-w, w) for x, z in Q]; mesh("frame", v, [tuple(range(n))[::-1], tuple(range(n, 2*n))]+[(i, (i+1) % n, n+(i+1) % n, n+i) for i in range(n)], m[mm], idx).parent = r
        C, R = [], []
        for (x0, z0), (x1, z1) in zip(P, P[1:]+P[:1]):       # Track plates around the frame.
            L = math.hypot(x1-x0, z1-z0); q = max(1, int(L/.26))
            for i in range(q): u = (i+.5)/q; C.append((x0+(x1-x0)*u, s*1.55, z0+(z1-z0)*u)); R.append((0, -math.atan2(z1-z0, x1-x0), 0))
        boxes(C, [(.22, .62, .10)]*len(C), R, m["iron"], 62).parent = r
        box((1.9, .85, 1.0), (.1, s*2.1, 1.25), m["steel"], (0, 0, 0), .06, 63, parent=r); lathe([(.36, 0), (.36, .9)], (.75, s*2.35, .85), m["steel"], 18, index=64, parent=r); tube([[(.9, s*2.4, 1.3), (2.5, s*2.62, 1.32)]], m["iron"], .075, 65).parent = r
        for x in np.arange(-2.6, 2.7, .42): ball(.03, (float(x), s*1.86, 1.75), m["iron"], 66, sub=1, parent=r)
    box((5.6, 2.6, 1.5), (-.3, 0, 1.45), m["steel"], (0, 0, 0), .05, 67, parent=r); box((1.3, 1.9, .62), (1.75, 0, 2.5), m["steel"], (0, 0, 0), .05, 68, parent=r); box((.03, .5, .10), (2.41, -.45, 2.62), m["iron"], index=69, parent=r); box((.03, .5, .10), (2.41, .45, 2.62), m["iron"], index=69, parent=r); box((1.0, 1.2, .35), (-1.0, 0, 2.35), m["steel"], (0, 0, 0), .04, 68, parent=r)
def barrel(at, m, r=.29, h=.85):
    lathe([(0, h)]+[(r*(.86+.14*math.sin(math.pi*i/10)), h*(1-i/10)) for i in range(11)], at, m["wood"], 20, index=40)
    for q in (.10, .32, .68, .90): lathe([(r*(.875+.14*math.sin(math.pi*q)), h*q-.025), (r*(.875+.14*math.sin(math.pi*q)), h*q+.025)], at, m["iron"], 20, index=41)
def crate(at, s, m, yaw=0):
    r = link(bpy.data.objects.new("crate", None)); r.location = at; r.rotation_euler = (0, 0, yaw); x, y, z = s; box((x-.05, y-.05, z-.02), (0, 0, z/2), m["plank"], index=42, parent=r)
    for i in (-1, 1):
        for j in (-1, 1): box((.09, .09, z), (i*(x/2-.03), j*(y/2-.03), z/2), m["wood"], bevel=.008, index=43, parent=r)
        for k in (.05, z-.05): box((x, .05, .10), (0, i*y/2, k), m["wood"], bevel=.006, index=43, parent=r); box((.05, y, .10), (i*x/2, 0, k), m["wood"], bevel=.006, index=43, parent=r)
    box((x+.04, y+.04, .04), (0, 0, z+.02), m["plank"], bevel=.006, index=44, parent=r)
def lantern(at, m):
    for z, a, b in ((0, .075, .085), (.05, .085, .05), (.24, .05, .075), (.29, .075, .03)): lathe([(a, z), (b, z+.045)], (at[0], at[1], at[2]), m["iron"], 18, index=46)
    lathe([(.05, .09), (.062, .15), (.045, .25)], at, m["glow"], 18, index=47); tube([[(at[0]+math.cos(a)*.085, at[1]+math.sin(a)*.085, at[2]+z) for z in (.02, .15, .32)] for a in (.3, 1.87, 3.44, 5.0)], m["iron"], .005, 48); tube([[(at[0]+.09*math.cos(t), at[1], at[2]+.33+.12*math.sin(t)) for t in np.linspace(0, 3.14, 12)]], m["iron"], .005, 48); light("POINT", (at[0], at[1], at[2]+.17), 9, size=.05)
def wheel(at, r, m, rot):
    o = link(bpy.data.objects.new("wheel", None)); o.location = at; o.rotation_euler = rot
    tube([[(r*math.cos(a), r*math.sin(a), 0) for a in np.linspace(0, 6.283, 41)]], m["wood"], .045, 50).parent = o; lathe([(.10, -.12), (.12, 0), (.10, .12)], (0, 0, 0), m["wood"], 16, index=51, parent=o)
    tube([[(.1*math.cos(a), .1*math.sin(a), 0), (r*math.cos(a), r*math.sin(a), 0)] for a in np.arange(12)*.5236], m["wood"], .025, 52).parent = o
ARMS = {"Head": lambda l, c: l == 3, "Uniform": lambda l, c: abs(c[:, 0]) > .24}
def fps(z0, target, lens=25, yaw=0, roll=0, h=1.64):
    """The player's eyes, hands and rifle at (0, 0)."""
    def p(rig): turn(rig, "spine_03", z=-22); aim(rig, (-.20, -.30, 1.375), (.115, -1, .115), (-.05, 0, 1))
    eye = Vector((0, 0, z0+h)); person(eye+Vector((.03, .12, -1.59)), math.pi, "Idle_PortArms", 1, pose=p, helmet=False, gear=False, keep=ARMS, index=10); camera(eye, target, lens, roll=roll)
def suns(back=(-5, 9, 6), e=3.4, fill=.35): light("SUN", back, e, size=3, target=(0, 0, 0)); light("SUN", (3, -6, 6), fill, size=20, target=(0, 0, 0))
def man(x, y, z, yaw=math.pi, frame=9, index=100, **k): return person((x, y, z), yaw, frame=frame, index=index, rifle=k.pop("rifle", True), **k)
CR = [(3.8, 6, 1.7, .7), (-4.4, 9, 2.2, .8), (6, 14, 2.6, .9), (-7, 18, 3, .9), (9, 25, 3, .9), (-11, 30, 4, 1), (3, 34, 3, .8)]
def field(m, seed=1, path=.9, amp=1.0, rise=.5):
    """No man's land: a trodden way between banks of earth and wreckage."""
    def H(x, y): d = np.abs(x-.5*np.sin(y*.12)); k = np.clip((d-path)/2.2, 0, 1); return (noise2(x, y, .3, seed)*1.1*amp+craters(x, y, CR)*amp+rise*np.exp(-((d-3.6)/1.8)**2)*np.clip(1.5-y/30, 0, 1))*k+noise2(x, y, 1.4, seed+4)*.22*(.35+k)
    ground(H, -50, 50, -3, 90, 420, 380, m["mud"], 1, near=2.0); return H
def zat(H, x, y): return float(H(NP(x), NP(y))[0])

def plate(shot):
    reset(); m = mats(); world((.8, .8, .82), .45); H = field(m, 1); way = lambda x, y: (np.abs(x-.5*np.sin(y*.12)) < .5) & (y < 14) | (y < 1.2)
    rubble(H, -14, 14, -1, 45, 6500, m, 3, clear=way)
    for i, (x, y, h) in enumerate([(-5.2, 9, 5.2), (-8.4, 15, 6), (-3.8, 21, 5), (-13, 24, 7), (7.5, 24, 6), (3.6, 30, 5), (14, 28, 6)]): tree((x, y, zat(H, x, y)), h, m["wood"], 90+i, seed=i*7+3, r=.15)
    wire((3.0, 3.8, 0), (9, 10.5, 0), m["iron"], m["wood"], 40, 3, fn=H, posts=5, h=1.5); posts(H, [(2.7, 4.6), (3.5, 7.8), (4.8, 6.0), (-3.2, 5.4), (-3.9, 7.6), (-2.7, 10), (6, 12), (-6.5, 12)], m, 2)
    skyline(m, 46, 5, 8, -42, 6); skyline(m, 40, 8, 4, 7, 30, (6, 12)); airship((11, 62, 15.5), 15, m, .15)
    for i, (x, y, f) in enumerate([(-3.1, 11.5, 4), (2.6, 9.5, 20), (.4, 23, 12)]): man(x, y, zat(H, x, y), math.pi+.1*(i-1), f, 100+i*6)
    z = zat(H, 0, 3.0)
    if shot != "pov": man(0, 3.0, z, math.pi, 9, 10)
    suns()
    if shot == "march": camera((.08, -.55, z+1.35), (.02, 6, z+1.12), 31)
    if shot == "shoulder": camera((.05, 1.55, z+1.58), (.05, 6, z+1.50), 27)
    if shot == "pov": splatter((-1.3, 3.2, 0), (1, 0, 0), (0, 1, 0), .55, m, 2, fn=H); splatter((.7, 5.5, 0), (1, 0, 0), (0, 1, 0), .6, m, 5, fn=H); fps(zat(H, 0, 0), (0.05, 6, zat(H, 0, 0)+1.42))
    render(shot)
def trench():
    reset(); m = mats(); world((.8, .8, .82), .42); W = 1.35; cx = lambda y: .8*np.sin(np.asarray(y, float)*.12)*np.clip((np.asarray(y, float)-4)/6, 0, 1)
    def H(x, y): d = np.abs(x-cx(y)); k = np.clip((d-W-.05)/.3, 0, 1); return k*(2.2+noise2(x, y, 1.2, 3)*.4)+noise2(x, y, 1.8, 6)*.16*(1-k)
    ground(H, -7, 7, -2, 30, 280, 340, m["mud"], 1); rubble(H, -1.3, 1.3, .8, 22, 700, m, 5, (.03, .14), planks=.10); g = random.Random(4)
    for sd in (-1, 1):
        for i in range(30):
            y = -1.8+i*1.02; x = float(cx(y))+sd*W; a = math.pi/2-math.atan(float(cx(y+.1)-cx(y))/.1); H_ = 2.75+g.uniform(-.2, .7)
            box((.15, .15, H_), (x-sd*.07, y, H_/2-.1), m["wood"], (g.gauss(0, .03), sd*g.gauss(.05, .04), g.random()), .02, 6+i % 3)
            for k in range(11): box((1.10, .045, .205), (x+sd*(.06+g.gauss(0, .012)), y+.5, .12+k*.225), m["plank"], (sd*.03+g.gauss(0, .02), g.gauss(0, .018), a), .008, 10+(k*3+i) % 7)
            for k in range(3): sandbag((x+sd*(.16+.08*k), y+(k % 2)*.35, 2.62+k*.18), (0, 0, a), m["bag"], 20+(i+k) % 5); sandbag((x+sd*(.2+.05*k), y+.52+(k % 2)*.2, 2.62+k*.18), (0, 0, a), m["bag"], 20+(i+k+2) % 5)
    barrel((-.98, 3.5, .02), m); crate((-.92, 4.5, .02), (.72, .8, .82), m, .06); crate((1.0, 8.5, 0), (.6, .7, .6), m, .1); box((.12, .12, 2.9), (-1.12, 2.1, 1.35), m["wood"], (0, -.12, 0), .015, 30); lantern((1.06, 3.05, 1.72), m); tube([[(1.30, 3.05, 2.13), (1.02, 3.05, 2.17)]], m["iron"], .012, 48)
    box((.05, .05, 3), (float(cx(12))+.9, 12, 3.4), m["wood"], (0, .05, 0), 0, 31); mesh("flag", [(1.75, 12, 4.7), (2.35, 12.1, 4.5), (2.25, 12, 4.15), (1.72, 12, 4.25)], [(0, 1, 2, 3)], m["cloth"], 32)
    for x, y, r in ((-.15, 4.6, .42), (.25, 6.8, .5), (-.3, 2.9, .25)): o = splatter((x, y, 0), (1, 0, 0), (0, .8, 0), r, dict(blood=m["water"]), int(y*3), fn=lambda a, b: H(a, b)*0+.05, n=4); o.pass_index = 33
    splatter((-.35, 3.6, 0), (1, 0, 0), (0, 1, 0), .62, m, 4, fn=H, n=110); splatter((.3, 5.3, 0), (1, 0, 0), (0, 1, 0), .5, m, 8, fn=H); splatter((-1.27, 1.75, .95), (0, 1, 0), (0, 0, 1), .55, m, 3, drip=6)
    man(float(cx(9.5)), 9.5, 0, math.pi, 9, 100); skyline(m, 48, 3, 4, -10, 12, (8, 13)); fps(0, (.12, 6, 1.52), 23); suns((-1.5, 7, 9), 3.2, .25); render("trench")
def town():
    reset(); m = mats(); world((.8, .8, .82), .5)
    def H(x, y): d = np.abs(x+.3); return .95*np.clip((d-1.5)/2.2, 0, 1)**1.3*(1+noise2(x, y, .5, 7)*1.2)+noise2(x, y, 1.5, 4)*.2
    ground(H, -16, 16, -3, 60, 260, 340, m["mud"], 1, near=1.6); rubble(H, -6, 6, .8, 34, 6500, m, 6, (.05, .5), clear=lambda x, y: (np.abs(x+.2) < .8) & (y < 9))
    W = lambda n, z=1.2, f=(0, 3.1), s=2.4, a=False: [(i*s+.8, i*s+1.9, q+z, q+z+1.55, a) for i in range(n) for q in f]
    wall((-5.2, 2.5), (-5.2, 8.5), jag(4.1, 3, .9), m, [(1.4, 2.7, -1, 2.9, False), (4.2, 5.1, 1.6, 2.8, False)], 20, seed=1); wall((-5.2, 8.5), (-9, 8.5), jag(4.4, 4, .8), m, [], 21, seed=2); wall((-4.6, 10.5), (-4.6, 17), jag(5.6, 5, 1.0), m, W(3), 22, seed=3); wall((-4.6, 10.5), (-9, 10.5), jag(5.4, 6), m, [], 23, seed=4); wall((-4.2, 19), (-4.4, 28), jag(6, 7, 1.4), m, W(4), 24, seed=5)
    wall((4.3, 1.5), (4.3, 11.5), jag(8.2, 8, 1.0), m, [(1.2, 2.4, 2.0, 3.7, False), (4.0, 5.5, -1, 3.0, True), (7.2, 8.4, 2.0, 3.7, False), (1.2, 2.4, 5.2, 6.8, False), (4.2, 5.4, 5.2, 6.8, False), (7.2, 8.4, 5.2, 6.8, False)], 25, seed=6); wall((4.3, 11.5), (9, 11.5), jag(8, 9), m, [], 26, seed=7); wall((4.8, 13.5), (4.8, 21), jag(6.2, 10, 1.6), m, W(3), 27, seed=8); wall((4.8, 13.5), (8.5, 13.5), jag(6, 11, 1.5), m, W(1), 28, seed=9); wall((4.4, 23), (4.4, 31), jag(7, 12, 1.4), m, W(3), 29, seed=10)
    y = 36                                                  # The church at the end of the street.
    wall((-5.6, y), (5.2, y), lambda s: 7.2+3.8*max(0, 1-abs(s-5.4)/5.4)+.3*math.sin(s*9), m, [(4.2, 6.6, -1, 4.0, True), (1.2, 2.3, 2.2, 5.4, True), (8.5, 9.6, 2.2, 5.4, True)], 30, seed=11)
    for x0, x1, top in ((-2.0, 1.6, 13.5),): 
        for a, b in (((x0, y-.5), (x1, y-.5)), ((x0, y-.5), (x0, y+3)), ((x1, y-.5), (x1, y+3))): wall(a, b, jag(top, 3, .25), m, [(.7, 1.5, 9.3, 12.2, True), (2.1, 2.9, 9.3, 12.2, True), (1.0, 2.7, 5.4, 7.7, True), (.6, 3.0, -1, 3.9, True)] if a[1] == b[1] else [(1, 2, 9.3, 12.2, True)], 31, seed=12)
        for x in (x0, x1): mesh("spire", [(x-.5, y-1, top-.2), (x+.5, y-1, top-.2), (x+.5, y, top-.2), (x-.5, y, top-.2), (x, y-.5, top+3.0)], [(0, 1, 4), (1, 2, 4), (2, 3, 4), (3, 0, 4)], m["stone"], 32)
        mesh("spire", [(x0+.6, y, top-.3), (x1-.6, y, top-.3), (x1-.6, y+2.5, top-.3), (x0+.6, y+2.5, top-.3), (-.35, y+1, top+3.6)], [(0, 1, 4), (1, 2, 4), (2, 3, 4)], m["stone"], 33)
    for x in (-5.6, 5.2): wall((x-.5, y-.4), (x+.5, y-.4), lambda s: 9.2, m, [], 34, bs=(.4, .3), seed=13); mesh("spire", [(x-.5, y-.9, 9.1), (x+.5, y-.9, 9.1), (x+.5, y, 9.1), (x-.5, y, 9.1), (x, y-.4, 11.2)], [(0, 1, 4), (1, 2, 4), (2, 3, 4), (3, 0, 4)], m["stone"], 32)
    wheel((-2.55, 4.6, .95), .78, m, (1.25, .1, .75)); g = random.Random(2)
    for i in range(16): box((g.uniform(1.8, 3.6), .2, .13), (-3.7+g.uniform(-.5, .6), 3.0+g.uniform(-.8, 1.1), .75+i*.05), m["plank"], (g.gauss(0, .15), g.gauss(-.05, .16), g.gauss(.5, .35)), .012, 44+i % 4)
    box((1.6, .55, .42), (2.35, 5.4, 1.0), m["stone"], (.1, -.28, .5), .03, 48); splatter((4.06, 6.0, 2.55), (0, -1, 0), (0, 0, 1), 1.15, m, 5, drip=9, n=130); splatter((1.5, 4.4, 0), (1, 0, 0), (0, 1, 0), .6, m, 6, fn=H); splatter((-.7, 3.0, 0), (1, 0, 0), (0, 1, 0), .5, m, 9, fn=H)
    man(-.75, 11.5, zat(H, -.75, 11.5), math.pi, 9, 100); fps(zat(H, 0, 0), (-.05, 6, zat(H, 0, 0)+1.72), 23); suns((-3, 8, 9), 3.2, .3); render("town")
def tankshot():
    reset(); m = mats(); world((.8, .8, .82), .5); H = field(m, 12, 1.3, .7, .35); rubble(H, -14, 14, 1.0, 45, 6000, m, 8, (.04, .28), planks=.2)
    tank((-2.6, 12.5, zat(H, -2.6, 12.5)-.32), -.62, m, (0, -.015)); wire((-2.6, 3.6, 0), (-7, 6.5, 0), m["iron"], m["wood"], 40, 4, fn=H, h=1.6); posts(H, [(-3.3, 4.2), (2.2, 12), (5.2, 9.5), (6.3, 11.5), (-6.2, 6)], m, 5, (.6, 1.2))
    for i, (x, y, h) in enumerate([(2.8, 22, 4.5), (7.6, 20, 5), (-12, 26, 6), (13, 30, 6)]): tree((x, y, zat(H, x, y)), h, m["wood"], 90+i, seed=i*11+2, r=.13)
    man(4.9, 8.3, zat(H, 4.9, 8.3), math.pi+.25, 9, 100); skyline(m, 48, 9, 9, -30, 34, (2, 6)); splatter((1.9, 5.0, 0), (1, 0, 0), (0, 1, 0), .8, m, 7, fn=H); splatter((.5, 3.6, 0), (1, 0, 0), (0, 1, 0), .4, m, 3, fn=H)
    fps(zat(H, 0, 0), (.0, 6, zat(H, 0, 0)+1.52), 25); suns(); render("tank")
def ruin():
    reset(); m = mats(); world((.8, .8, .82), .30)
    def H(x, y): d = np.abs(x); return .7*np.clip((d-1.2)/2.4, 0, 1)*(1+noise2(x, y, .6, 9))+noise2(x, y, 1.6, 4)*.2-.012*np.maximum(y-9, 0)
    ground(H, -30, 30, -3, 70, 300, 340, m["mud"], 1, near=1.8); rubble(H, -5, 5, 1.0, 26, 5000, m, 4, (.05, .5), clear=lambda x, y: (np.abs(x) < .6) & (y < 8), planks=.2)
    wall((-3.7, 0), (-3.7, 6.6), jag(5, 1, .3), m, [(2.6, 4.6, 1.5, 3.1, False)], 20, .5, seed=1); wall((-3.7, 6.6), (3.9, 6.6), lambda s: 5 if s < 1.9 or s > 6.3 else 4.2, m, [(2.0+.25*math.sin(i*2.1), 5.6+.3*math.cos(i*1.7), i*.3-.4, i*.3-.1, False) for i in range(13)]+[(.55, 1.5, 1.5, 3.0, False)], 21, .55, seed=2); wall((3.9, 0), (3.9, 6.6), jag(4.6, 4, .8), m, [(3.0, 4.6, 1.4, 3.2, False), (5.4, 6.3, 2.2, 3.6, False)], 22, .5, seed=3)
    g = random.Random(5)
    for i in range(5): box((8.2, .2, .26), (.1, 1.0+i*1.25, 3.75+g.gauss(0, .08)), m["wood"], (g.gauss(0, .05), g.gauss(0, .06), g.gauss(0, .06)), .02, 40+i) if i != 2 else box((5.4, .2, .26), (1.9, 3.4, 2.7), m["wood"], (.1, -.52, .15), .02, 42)
    for i in range(26):
        if g.random() < .62: box((.22, 3.0, .045), (-3.4+i*.29, 1.5+g.uniform(-.7, 1.3), 3.93), m["plank"], (g.gauss(0, .05), g.gauss(0, .04), g.gauss(0, .04)), .005, 50+i % 4)
    box((5.6, .24, .30), (2.7, 3.2, 1.15), m["wood"], (.1, -.42, .5), .02, 45); box((4.2, .22, .26), (2.5, 5.6, 1.9), m["wood"], (0, .95, .1), .02, 46); box((3.2, .2, .22), (-2.7, 4.8, .9), m["wood"], (0, .35, -.4), .02, 47)
    splatter((-2.62, 6.30, .92), (1, 0, 0), (0, 0, 1), .62, m, 4, drip=7, n=140, on=lambda p: p[0] < -1.8 and (p[2] < 1.47 or p[0] < -3.2)); splatter((-.9, 3.3, 0), (1, 0, 0), (0, 1, 0), .6, m, 6, fn=H); splatter((.8, 4.6, 0), (1, 0, 0), (0, 1, 0), .5, m, 2, fn=H)
    man(-.35, 10.2, zat(H, -.35, 10.2), math.pi, 9, 100); skyline(m, 34, 4, 7, -22, 22, (3, 8)); fps(zat(H, 0, 0), (0, 6, zat(H, 0, 0)+1.66), 22); suns((-3, 9, 7), 3.2, .12); render("ruin")
def combat():
    reset(); m = mats(); world((.8, .8, .82), .5); H = field(m, 21, .8, 1.1, .7); rubble(H, -13, 13, 1.0, 40, 6500, m, 9, (.04, .34), planks=.2)
    posts(H, [(2.9, 9.5), (4.2, 12), (5.4, 8.2), (1.6, 14), (-4.6, 9)], m, 8); z = zat(H, -2.2, 4.2); box((.2, .2, 3.1), (-2.2, 4.2, z+1.1), m["wood"], (.1, .22, .4), .02, 36); wire((-3.4, 7, 0), (-10, 10, 0), m["iron"], m["wood"], 40, 6, fn=H, h=1.4)
    wall((-9, 11), (-5.6, 12), jag(3.6, 5, 1.8), m, [(1.0, 1.9, 1.2, 2.6, False)], 20, seed=1); skyline(m, 44, 13, 9, -34, 30, (3, 7)); hl = stahlhelm(mat("helm", (.16, .17, .16), .6, .2)); gm = {"Uniform": mat("german", (.20, .21, .20), .95, noise=.2, scale=14, bump=.2)}
    def charge(rig): turn(rig, "spine_01", x=14); aim(rig, (-.13, -.36, 1.12), (.12, -1, .10))
    for i, (x, y, f) in enumerate([(-.75, 9.5, 12), (1.5, 15, 3)]): person((x, y, zat(H, x, y)-.03), .05, "Walk_PortArms", f, pose=charge, helmet=False, gear=False, mats=gm, attach=[hl], index=110+i*6)
    splatter((-.9, 4.2, 0), (1, 0, 0), (0, 1, 0), .6, m, 7, fn=H); splatter((.65, 5.2, 0), (1, 0, 0), (0, 1, 0), .5, m, 3, fn=H); fps(zat(H, 0, 0), (.05, 6, zat(H, 0, 0)+1.50), 25, roll=-1.5); suns(); render("combat")
def after():
    reset(); m = mats(); world((.8, .8, .82), .5); H = field(m, 31, .5, .8, .3); rubble(H, -12, 12, .2, 40, 6000, m, 10, (.03, .22), clear=lambda x, y: np.hypot(x-.15, y-1.7) < .8, planks=.12); src = _load(); lab = rest_groups(src); rx, ry = 0, 2.1; g = zat(H, rx, ry)
    fr = lambda f, u: Matrix((f, u, f.cross(u))).transposed().to_4x4(); f = Vector((.10, .04, -1)).normalized(); u = Vector((-.6, -.8, 0)); u = (u-f*u.dot(f)).normalized(); me = src["Rifle"].data.copy(); me.transform(Matrix.Translation((rx, ry, g+.62)) @ fr(f, u) @ fr(RIFLE_FWD, RIFLE_UP).inverted() @ Matrix.Translation(-RIFLE_AT))
    import bmesh
    h = src["Gear"].data.copy(); bm = bmesh.new(); bm.from_mesh(h); bm.verts.ensure_lookup_table(); bmesh.ops.delete(bm, geom=[v for v, l in zip(bm.verts, lab["Gear"]) if l != 1 or v.co.z < 1.655], context="VERTS"); bm.to_mesh(h); bm.free(); h.transform(Matrix.Translation((rx-.035, ry-.01, g+1.00)) @ Euler((.16, .22, .5)).to_matrix().to_4x4() @ Matrix.Translation((0, 0, -1.72)))
    for i, (px, py) in enumerate([(rx, ry), (-1.9, 6), (1.8, 8), (-2.6, 12), (3.4, 15), (.6, 19)]):
        T = Matrix.Translation((px, py, zat(H, px, py))) @ Euler((.05*i, -.07*i, i*1.7)).to_matrix().to_4x4() @ Matrix.Translation((-rx, -ry, -g))
        for d, idx in ((me, 10), (h, 14)): k = d.copy(); k.transform(T); o = link(bpy.data.objects.new("grave", k), idx+i*3); s = o.modifiers.new("s", "SOLIDIFY"); s.thickness = .004*(d is h)
    splatter((rx+.18, ry-.28, 0), (1, 0, 0), (0, 1, 0), .42, m, 3, fn=H, n=120); posts(H, [(-3, 5), (3.6, 6), (2.4, 11)], m, 3); wire((-9, 8, 0), (9, 9.5, 0), m["iron"], m["wood"], 40, 3, fn=H, coils=False)
    for i, (x, y, hh) in enumerate([(-4.4, 10, 5), (5, 13, 6), (-9, 18, 6), (9, 20, 6)]): tree((x, y, zat(H, x, y)), hh, m["wood"], 90+i, seed=i*9+4, r=.15)
    skyline(m, 46, 6, 8, -34, 34, (3, 8)); camera((.42, -.15, g+.98), (.10, 2.4, g+.66), 28); suns(); render("after")
from kit import _load
if __name__ == "__main__":
    s = sys.argv[-1]; {"trench": trench, "town": town, "tank": tankshot, "ruin": ruin, "combat": combat, "after": after}.get(s, lambda: plate(s))()

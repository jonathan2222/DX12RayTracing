"""Turns the render passes of a scene into a pen drawing. Runs inside Blender's Python."""
import os, subprocess, numpy as np
import OpenImageIO as oiio

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(os.path.dirname(HERE), "Images")
TMP = os.environ["CONCEPT_TMP"]          # Passes and the compiled Hatch.exe live here, outside the repository.
PAPER = np.array([0.94, 0.852, 0.792]); INK = np.array([0.05, 0.042, 0.04])
BLOOD = np.array([0.52, 0.03, 0.03]); BLOOD_DARK = np.array([0.20, 0.0, 0.0])

def load(path):
    f = oiio.ImageInput.open(path); planes = {}; k = 0
    while f.seek_subimage(k, 0):
        s = f.spec(); a = f.read_image(k, 0, 0, s.nchannels, "float").reshape(s.height, s.width, -1); k += 1
        for i, n in enumerate(s.channelnames): planes[".".join(n.split(".")[-2:])] = a[..., i]
    f.close()
    return lambda key, chans: np.dstack([planes[key + "." + c] if key + "." + c in planes else planes[key + ".V"] for c in chans])

def save(path, rgb, quality=93):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    a = (np.clip(rgb, 0, 1) * 255 + .5).astype(np.uint8)
    s = oiio.ImageSpec(a.shape[1], a.shape[0], a.shape[2], "uint8"); s.attribute("Compression", "jpeg:%d" % quality)
    o = oiio.ImageOutput.create(path); o.open(path, s); o.write_image(np.ascontiguousarray(a)); o.close()

def blur(a, r, n=2):
    for _ in range(n):
        for ax in (0, 1):
            p = np.pad(a, [(r + 1, r) if i == ax else (0, 0) for i in range(a.ndim)], mode="edge")
            c = np.cumsum(p, axis=ax, dtype=np.float64); m = a.shape[ax]
            a = ((np.take(c, range(2*r+1, 2*r+1+m), ax) - np.take(c, range(0, m), ax)) / (2*r+1)).astype(np.float32)
    return a

def vnoise(h, w, cell, seed):
    r = np.random.default_rng(seed); gh, gw = int(h/cell)+3, int(w/cell)+3; g = r.random((gh, gw)).astype(np.float32)
    y = np.arange(h)/cell; x = np.arange(w)/cell; iy = y.astype(int); ix = x.astype(int)
    fy = (y-iy)[:, None]; fx = (x-ix)[None]; fy = fy*fy*(3-2*fy); fx = fx*fx*(3-2*fx)
    a = g[iy][:, ix]; b = g[iy][:, ix+1]; c = g[iy+1][:, ix]; d = g[iy+1][:, ix+1]
    return ((a*(1-fx)+b*fx)*(1-fy) + (c*(1-fx)+d*fx)*fy).astype(np.float32)

def fbm(h, w, cell, seed, o=4):
    return sum(vnoise(h, w, max(cell/2**i, 1), seed+i)*.5**i for i in range(o)) / sum(.5**i for i in range(o))

def paper(h, w, seed=3):
    g = np.random.default_rng(seed).normal(0, 1, (h, w)).astype(np.float32)
    fibre = blur(g, 1, 1)*.012 + blur(g, 3, 1)*.02 + (fbm(h, w, 420, seed+9)-.5)*.045
    return PAPER[None, None] * (1 + fibre)[..., None]

def smooth(a, lo, hi): k = np.clip((a-lo)/(hi-lo), 0, 1); return k*k*(3-2*k)

def warped(h, w, cell, seed):
    """Billowing noise for clouds and smoke."""
    a, b = fbm(h, w, cell*1.3, seed+50, 4)-.5, fbm(h, w, cell*1.3, seed+60, 4)-.5; n = fbm(h, w, cell, seed, 6)
    y, x = np.mgrid[0:h, 0:w]; k = cell*.9
    return n[np.clip(y+a*k, 0, h-1).astype(int), np.clip(x+b*k, 0, w-1).astype(int)]

def smoky_sky(u, v, columns=(), horizon=.5, seed=12, dark=.34):
    """Pale sky, heavy clouds, and columns of smoke: (u, v of the foot, width, lean, height, darkness)."""
    h, w = u.shape; n = warped(h, w, w*.17, seed); t = .93-.62*smooth(n+.30*(horizon-v), .50, .72)*(1-smooth(v, horizon-.22, horizon))
    for i, (cu, cv, wd, lean, H, d) in enumerate(columns):
        q = warped(h, w, w*.07, seed+100+i*7)-.5; s = (cv-v)/H; mid = cu+lean*np.maximum(s, 0)+q*.10; r = wd*(.35+1.5*np.maximum(s, 0)**.8)
        k = smooth(1-np.abs(u-mid)/r+q*2.2, .05, .55)*smooth(s, -.02, .05)*(1-smooth(s+q, .75, 1.15)); shade = d+.55*smooth(q, .02, .30)+.12*(u-mid)/r
        t = t*(1-k)+np.clip(shade, .05, .9)*k
    return np.clip(t, .05, .95)

def hatch_ink(name, t, n, z, ids, ew, ax, spacing, width, wobble, outline, layers, seed):
    h, w = t.shape; raw = os.path.join(TMP, name + ".raw"); res = os.path.join(TMP, name + "_ink.raw")
    with open(raw, "wb") as f:
        np.array([w, h, layers, seed], np.int32).tofile(f); np.array([spacing, width, wobble, outline], np.float32).tofile(f)
        for p in (t, n[..., 0], n[..., 1], n[..., 2], z, ids, ew, ax[..., 0], ax[..., 1], ax[..., 2]): np.ascontiguousarray(p, np.float32).tofile(f)
    subprocess.run([os.path.join(TMP, "Hatch.exe"), raw, res], check=True)
    ink = np.fromfile(res, np.float32).reshape(h*2, w*2).reshape(h, 2, w, 2).mean((1, 3)); os.remove(raw); os.remove(res); return ink

def passes(name, cam_up):
    get = load(os.path.join(TMP, name + ".exr")); rgb = get("Combined", "RGB"); n = get("Normal", "XYZ"); z = get("Depth", "Z")[..., 0]
    oid = np.round(get("Object Index", "X")[..., 0]); mid = np.round(get("Material Index", "X")[..., 0]); R = np.load(os.path.join(TMP, name + "_cam.npy"))
    n = n @ R.T.astype(np.float32); n /= np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1e-5); h, w = z.shape
    ax = np.empty((h, w, 3), np.float32); a = np.asarray(cam_up, np.float32); ang = (.38+.28*np.sin(oid*2.399+mid*1.3)).astype(np.float32); c, s = np.cos(ang), np.sin(ang)
    ax[..., 0] = a[0]*c-a[1]*s; ax[..., 1] = a[0]*s+a[1]*c; ax[..., 2] = a[2]; flat = n @ a > .8; ax[flat] = (0, .12, 1)
    return rgb, n, z, oid, mid, ax

def draw(name, cam_up, median=.36, fog=(10, 70, .86), sky=None, spacing=4.2, width=1.6, wobble=1.0, outline=1.0, layers=5, blasts=(), hud=True, near_dark=0, bright=1.0, seed=7, out=None, crop=None, wash_on=True):
    """median: brightness of the middle of the picture. fog: (start, end, tone). sky: arguments for smoky_sky. blasts: (u, v, radius, distance) of shell bursts."""
    rgb, n, z, oid, mid, ax = passes(name, cam_up); h, w = z.shape; v, u = np.mgrid[0:h, 0:w].astype(np.float32); u /= w; v /= h; isky = z > 1e5; k0 = w/1920
    lum = rgb @ np.array([.3, .59, .11], np.float32); blood = (mid == 99).astype(np.float32); lo, hi = np.percentile(lum[~isky], [1, 99]); t = np.clip((lum-lo)/(hi-lo), 0, 1)**.7; zz = np.where(isky, 1e4, z); ew = np.ones_like(t)
    k = np.clip((zz-fog[0])/(fog[1]-fog[0]), 0, 1)**.75; haze = fog[2]*(.80+.40*warped(h, w, w*.15, 3)); k = np.where((oid >= 80) & (oid <= 82), k*.6, k); want = median*1.55
    S = smoky_sky(u, v, **(sky or {})); land = lambda g: np.where(isky, S, (t**g*bright)*(1-k)+k*np.minimum(haze, .92))
    a, b = .3, 5.0                                                  # Find the contrast that gives the wanted middle brightness.
    for _ in range(12):
        g = (a+b)/2
        if np.median(land(g)[::4, ::4]) > want: a = g
        else: b = g
    t = land(g); ew = 1-.85*k; mud = fbm(h, w, 260*k0, 91, 5); t = np.where(isky, t, t*(.80+.40*mud))
    ids = oid*200+mid+isky*1e5; gy, gx = np.gradient(blur(S, max(1, int(5*k0)), 2)); q = 46/k0**.0*w/960
    sn = np.dstack([-gx*q, gy*q, np.ones_like(t)]); sn /= np.linalg.norm(sn, axis=-1, keepdims=True); n[isky] = sn[isky]; ax[isky] = (.35, 1, 0)
    for i, (bu, bv, br, bz) in enumerate(blasts):                   # Earth thrown up in rays from one point, and clods in the air.
        dx, dy = (u-bu)*w/h, v-bv; r = np.hypot(dx, dy); th = np.arctan2(-dy, dx); up = np.clip(np.sin(th), 0, 1)
        rays = np.interp((th+np.pi)/(2*np.pi)*170, np.arange(171), np.random.default_rng(i+3).random(171)); rays2 = np.interp((th+np.pi)/(2*np.pi)*46, np.arange(47), np.random.default_rng(i+9).random(47))
        reach = br*(.28+.75*up**.8)*(.55+.45*rays2+.30*(rays-.5)); nn = warped(h, w, w*.05, 40+i); m = smooth(1-r/np.maximum(reach, 1e-4)+(nn-.5)*1.3, .0, .30)*(v < bv+.02)*(zz > bz)
        dust = smooth(1-r/(br*1.15)+(nn-.5)*1.6, .05, .8)*(v < bv+.02)*(zz > bz); t = t*(1-dust*.45)+.42*dust*.45*1.3
        t = t*(1-m)+np.clip(.06+.62*smooth(nn, .48, .72)+.18*rays, 0, .8)*m; ew *= 1-m; ids = np.where(m > .5, 9e4+i, ids); c = m > .3
        dn = np.dstack([-np.sin(th), np.cos(th), np.full_like(t, .15)]); n[c] = dn[c]; ax[c] = (0, 0, 1); g_ = np.random.default_rng(i+20)
        for _ in range(130):
            a_ = g_.uniform(.12, 3.02); d = br*g_.uniform(.5, 1.25)*(.45+.55*np.sin(a_)); cx, cy = (bu*w/h+np.cos(a_)*d)*h, (bv-np.sin(a_)*d)*h; s_ = g_.uniform(1.5, 8)*k0*(1.3-d/br*.6); R_ = int(s_*2+2)
            y0, x0 = int(cy)-R_, int(cx)-R_
            if y0 < 0 or x0 < 0 or y0+2*R_ >= h or x0+2*R_ >= w: continue
            yy, xx = np.mgrid[-R_:R_, -R_:R_]; aa = a_+g_.normal(0, .5); p, o_ = xx*np.cos(aa)-yy*np.sin(aa), xx*np.sin(aa)+yy*np.cos(aa); f = (np.abs(p)/1.6+np.abs(o_)+p*.2 < s_) & (zz[y0:y0+2*R_, x0:x0+2*R_] > bz)
            t[y0:y0+2*R_, x0:x0+2*R_][f] = .05; ids[y0:y0+2*R_, x0:x0+2*R_][f] = 9.5e4
    if near_dark: t = t*(1-near_dark*np.clip(1-zz/1.6, 0, 1))        # The hands and the rifle, close to the eye.
    corner = np.clip(((u-.5)**2+(v-.5)**2)*2-.12, 0, 1); t = t*(1-.42*corner); t = np.where(blood > 0, np.minimum(t, .6), t)
    ink = hatch_ink(name, t, n, zz, ids, ew, ax, spacing*max(k0, .6), width*max(k0, .6), wobble, outline, layers, seed)
    grain = np.random.default_rng(5).normal(0, 1, (h, w)).astype(np.float32); pap = paper(h, w); soft = blur(t, max(1, int(2*k0)), 1)
    wash = np.clip(.085+.915*soft**.85*(1+.35*(fbm(h, w, 40*k0+2, 40)-.5)), 0, 1); wash = wash*(1+blur(grain, 1, 1)*.14)          # Ink wash in the shadows, under the strokes.
    if not wash_on: wash = np.ones_like(wash)
    img = pap*wash[..., None]+INK*(1-wash[..., None]); a = np.clip(ink*(1+blur(grain, 1, 1)*.25), 0, 1)[..., None]*.86; col = INK
    if blood.any():
        e = np.clip(blur(blood, 1, 1)*1.6-.3+(fbm(h, w, 10*k0+2, 77)-.5)*.5, 0, 1)[..., None]; img = img*(1-e*.94)+BLOOD*(.45+.75*soft[..., None])*(1.15-.45*fbm(h, w, 30, 78)[..., None])*e*.94; col = INK*(1-e)+BLOOD_DARK*e
    img = img*(1-a)+col*a; L = img @ np.array([.3, .59, .11]); print(name, "median", round(float(np.median(L)), 2), "p10/p90", np.round(np.percentile(L, [10, 90]), 2), flush=True)
    if hud and os.path.exists(os.path.join(TMP, "hud.png")): img = put_hud(img)
    if crop: x, y, a, b = crop; img = img[int(y*h):int((y+b)*h), int(x*w):int((x+a)*w)]
    save(out or os.path.join(OUT, name + ".jpg"), img, 90); return img

def put_hud(img):
    """Health and ammunition, over a soft dark ground."""
    f = oiio.ImageInput.open(os.path.join(TMP, "hud.png")); a = f.read_image("float").reshape(f.spec().height, f.spec().width, -1); f.close(); h, w = img.shape[:2]
    a = a[np.linspace(0, a.shape[0]-1, h).astype(int)][:, np.linspace(0, a.shape[1]-1, w).astype(int)]; al = a[..., 3:4]; box = al[..., 0] > .02
    bg = np.zeros((h, w), np.float32)
    for x0, x1 in ((.015, .20), (.88, .985)): bg[int(h*.835):int(h*.905), int(w*x0):int(w*x1)] = 1
    img = img*(1-.72*blur(bg, max(1, int(w*.008)), 3)[..., None]); return img*(1-al)+a[..., :3]*al

def tonemap(x, exposure):
    x = np.maximum(x, 0)*exposure; x = x*(2.51*x+.03)/(x*(2.43*x+.59)+.14); return np.clip(x, 0, 1)**(1/2.2)

def paint(name, cam_up, exposure=1.0, radius=3, mix=.8, vignette=.75, ink=.8, out=None):
    """The colour frames: a brush-like Kuwahara filter over the render, with canvas grain."""
    get = load(os.path.join(TMP, name+".exr")); keep = blur((np.round(get("Material Index", "X")) == 91).astype(np.float32), 2, 1)   # The printed page stays sharp.
    c = tonemap(get("Combined", "RGB"), exposure).astype(np.float32); r = max(1, round(radius*c.shape[1]/1920)); pad = r*4
    c = np.pad(c, ((pad, pad), (pad, pad), (0, 0)), mode="edge"); h, w, _ = c.shape; best = None; bv = None
    for size in (r, r*2):
        m = blur(c, size, 1); v = (blur(c*c, size, 1)-m*m).sum(-1)*(1 if size == r else 1.25)
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                if dx or dy:
                    mm = np.roll(m, (dy*size, dx*size), (0, 1)); vv = np.roll(v, (dy*size, dx*size), (0, 1))
                    if best is None: best, bv = mm.copy(), vv.copy()
                    else: k = vv < bv; best[k] = mm[k]; bv[k] = vv[k]
    img = (best*mix+c*(1-mix))[pad:-pad, pad:-pad]; img = img*(1-keep)+c[pad:-pad, pad:-pad]*keep; h, w, _ = img.shape; d = blur(img, 2, 1); img = img+(img-d)*.5
    L = (img @ np.array([.3, .59, .11]))[..., None]; warm = L*np.array([1.16, .97, .76]); img = img*.42+warm*.58            # Brown lamplight, little other colour.
    if ink:                                                         # Contours and shadow strokes over the paint.
        _, n, z, oid, mid, ax = passes(name, cam_up); t = np.clip(blur(L[..., 0].astype(np.float32), 2, 1)*1.5+.30, 0, 1); k = w/1920
        a = hatch_ink(name, t, n, np.where(z > 1e5, 1e4, z), oid*200+mid, np.ones_like(t), ax, 4.0*max(k, .6), 1.4*max(k, .6), 1.0, .9, 3, 5)[..., None]*ink*(1-keep); img = img*(1-a)+np.array([.035, .022, .016])*a
    g = fbm(h, w, 5, 3, 2)-.5; img *= (1+g*.10)[..., None]
    v, u = np.mgrid[0:h, 0:w]; q = ((u/w-.5)**2+(v/h-.5)**2)*2; img *= (1-vignette*q)[..., None]
    save(out or os.path.join(OUT, name+".jpg"), img)

def read(path):
    f = oiio.ImageInput.open(path); a = f.read_image("float").reshape(f.spec().height, f.spec().width, -1)[..., :3]; f.close(); return a

def pages():
    """The printed pages of the book: the march plate on the right, handwriting on the left."""
    art = read(os.path.join(OUT, "march.jpg")); H, W = 1760, 1360; rng = np.random.default_rng(2)
    crop = art[:, int(art.shape[1]*.21):int(art.shape[1]*.21)+int(art.shape[0]*1.02)]; ph = int(W*.86/1.02); yy = np.linspace(0, crop.shape[0]-1, ph).astype(int); xx = np.linspace(0, crop.shape[1]-1, int(W*.86)).astype(int)
    page = np.ones((H, W, 3), np.float32)*PAPER; x0 = int(W*.07); y0 = int(H*.12); s = max(1, crop.shape[0]//ph); page[y0:y0+ph, x0:x0+len(xx)] = blur(crop, max(0, s-1), 1)[yy][:, xx] if s > 1 else crop[yy][:, xx]
    def script(p, x0, x1, y0, n, lh, size):
        for i in range(n):
            x = x0+(60 if i == 0 else 0); y = y0+i*lh; end = x1-(rng.random()*260 if i % 6 == 5 else rng.random()*40)
            while x < end:
                L = rng.integers(3, 10)*size*.62; t = np.linspace(0, 1, int(L*2.4)); f = rng.uniform(.9, 1.3)*L/size*7.5+rng.uniform(1, 2.5)*np.sin(t*5+rng.random()*6); ph_ = rng.random()*6
                tall = np.clip(np.interp(t, np.linspace(0, 1, 7), rng.choice([0, 0, 1.3, -1.0], 7)), -.9, 1.3); X = x+t*L+np.cos(t*f+ph_)*size*.20+size*.18*np.sin(t*f+ph_); Y = y-np.sin(t*f+ph_)*size*.24-tall*size*.55*np.maximum(np.sin(t*f+ph_)*np.sign(tall), 0)+rng.normal(0, .8)
                w_ = 1.1+.9*np.clip(np.cos(t*f+ph_), 0, 1)
                for a, b, q in zip(X, Y, w_):
                    k = int(np.ceil(q)); p[int(b)-k+1:int(b)+k, int(a)-k+1:int(a)+k] *= .52
                x += L+size*.75
    script(page, W*.24, W*.74, y0+ph+95, 1, 60, 30); left = np.ones((H, W, 3), np.float32)*PAPER; script(left, W*.12, W*.88, H*.13, 19, 66, 30)
    for n, p in (("page_left", left), ("page_right", page)):
        v = fbm(H, W, 240, 5+len(n))-.5; e = np.minimum.reduce([np.arange(W)[None].repeat(H, 0), W-np.arange(W)[None].repeat(H, 0), np.arange(H)[:, None].repeat(W, 1), H-np.arange(H)[:, None].repeat(W, 1)])/160
        save(os.path.join(TMP, n+".png"), np.clip(p*(1+v*.14)[..., None]*(1-.22*np.clip(1-e, 0, 1)[..., None]*np.array([.6, .9, 1.4])), .03, 1))

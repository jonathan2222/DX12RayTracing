"""The prologue in colour: the grandfather's study, the bookshelf, and the book on the table."""
import sys, os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from kit import *
SPINES = [(.15, .05, .03), (.07, .07, .045), (.05, .05, .06), (.20, .11, .05), (.10, .055, .03), (.27, .19, .11), (.08, .065, .05), (.13, .035, .035), (.13, .095, .05)]
def mats():
    d = dict(wood=mat("wood", (.13, .055, .025), .42, noise=.35, scale=5, stretch=(1, 1, .2), bump=.08), dark=mat("darkwood", (.07, .03, .015), .5, noise=.3, scale=6), wall=mat("wall", (.10, .13, .10), .95, noise=.1, scale=6),
        floor=mat("floor", (.16, .075, .035), .35, noise=.35, scale=3, stretch=(6, .5, 1)), leather=mat("leather", (.085, .026, .015), .42, noise=.3, scale=10, bump=.25, spec=.5), brass=mat("brass", (.75, .5, .2), .3, 1), page=mat("page", (.75, .66, .48), .9, noise=.08, scale=30),
        shade=mat("shade", (1, .62, .28), .9, emit=1.5), rug=mat("rug", (.12, .035, .025), 1, noise=.5, scale=14), rug2=mat("rug2", (.45, .32, .17), 1, noise=.3, scale=20), night=mat("night", (.20, .17, .15), 1, emit=.55),
        shirt=mat("shirt", (.50, .43, .34), .9, noise=.15, scale=9, bump=.35), glass=mat("glass", (1, .74, .40), .5, emit=3.0), trousers=mat("trousers", (.07, .065, .07), 1, noise=.2, scale=40), shoes=mat("shoes", (.05, .025, .015), .35), cord=mat("cord", (.23, .16, .09), 1, noise=.2, scale=40),
        white=mat("whitehair", (.72, .70, .66), .8, noise=.25, scale=90, bump=.7), brown=mat("brownhair", (.07, .035, .018), .6, noise=.5, scale=90, bump=.7), steel=mat("steel", (.5, .5, .5), .3, 1), china=mat("china", (.8, .77, .7), .2), curtain=mat("curtain", (.16, .05, .04), 1, noise=.2, scale=10), tea=mat("tea", (.12, .04, .01), .1))
    for i, c in enumerate(SPINES): d["s%d" % i] = mat("spine%d" % i, c, .6, noise=.25, scale=25)
    return d
def shelf(x, y, w, h, m, rot=0, seed=0, rows=7, gap=None):
    """A bookcase that faces -y. gap=(row, place): one book is missing there, and its place is returned."""
    g = random.Random(seed); root = link(bpy.data.objects.new("shelf", None)); root.location = (x, y, 0); root.rotation_euler = (0, 0, rot); D = .32
    for s in (-1, 1): box((.05, D+.04, h), (s*w/2, 0, h/2), m["wood"], bevel=.006, parent=root, index=3)
    box((w, .02, h), (0, D/2, h/2), m["dark"], parent=root, index=4); box((w+.16, D+.12, .09), (0, -.02, h+.02), m["wood"], bevel=.02, parent=root, index=3); box((w+.06, D+.06, .12), (0, -.01, .06), m["wood"], bevel=.01, parent=root, index=3)
    sh = (h-.14)/rows; at = None
    for r in range(rows):
        z0 = .14+r*sh; box((w-.05, D, .03), (0, 0, z0-.015), m["wood"], bevel=.004, parent=root, index=3); u = -w/2+.035
        while u < w/2-.07:
            if g.random() < .05: u += g.uniform(.05, .16)
            if g.random() < .045 and u < w/2-.35:        # A lying stack.
                zz = z0
                for _ in range(g.randint(2, 4)): t = g.uniform(.03, .05); box((.26, .19, t), (u+.14, -.04, zz+t/2), m["s%d" % g.randrange(9)], (0, 0, g.gauss(0, .08)), .004, parent=root, index=5+g.randrange(6)); zz += t+.001
                u += .29; continue
            t = g.uniform(.022, .062); bh = min(sh-.05, g.uniform(.20, .32)); d = g.uniform(.17, .23); lean = g.gauss(0, .012) if g.random() < .85 else .16
            if gap and r == gap[0] and at is None and u > gap[1]: at = root, Vector((u+.05, -.06, z0+.15)); u += .11; continue
            if u+t > w/2-.03: break
            k = g.randrange(9); by = -.05+g.gauss(0, .008); box((t, d, bh), (u+t/2+abs(lean)*bh/2, by, z0+bh/2+.002), m["s%d" % k], (0, lean, 0), .005, parent=root, index=5+g.randrange(8))
            if g.random() < .55:
                for q in (.18, .8): box((t+.002, .004, .007), (u+t/2+abs(lean)*bh/2, by-d/2, z0+bh*q), m["brass"], (0, lean, 0), parent=root, index=14)
            u += t+.003+abs(lean)*bh
    return root, at
def armchair(m, loc, yaw):
    r = link(bpy.data.objects.new("chair", None)); r.location = loc; r.rotation_euler = (0, 0, yaw); L = m["leather"]
    box((.66, .70, .20), (0, 0, .36), L, bevel=.06, seg=4, parent=r, index=30); box((.58, .64, .13), (0, -.03, .47), L, bevel=.06, seg=5, parent=r, index=31)
    box((.70, .20, .98), (0, .38, .82), L, (-.16, 0, 0), .09, seg=5, parent=r, index=32)
    for s in (-1, 1):
        box((.17, .74, .34), (s*.42, -.02, .46), L, bevel=.07, seg=5, parent=r, index=33); lathe([(0, -.39), (.085, -.385), (.10, -.36), (.10, .36), (.085, .385), (0, .39)], (s*.43, -.03, .645), L, 24, (math.pi/2, 0, 0), 34, r)
        box((.09, .34, .56), (s*.37, .24, 1.02), L, (-.16, 0, s*-.12), .045, seg=4, parent=r, index=35)
        for y in (-.30, .32): lathe([(.018, 0), (.03, .05), (.022, .10), (.04, .2)], (s*.32, y, 0), m["dark"], 14, parent=r, index=36)
    for i in range(3):
        for j in range(5): ball(.013, (-.2+i*.2+(j % 2)*.1-.05, .275+(j*.135+.62-.82)*.16, .62+j*.135), m["brass"], 37, sub=2, parent=r)
def table(m, loc, r=.42):
    lathe([(0, .70), (r-.02, .70), (r, .715), (r, .735), (r-.01, .745), (0, .745)], loc, m["wood"], 64, index=40); lathe([(.03, .2), (.05, .3), (.035, .45), (.06, .62), (.04, .7)], loc, m["wood"], 24, index=41)
    for i in range(3): a = i*2.094+.5; tube([[(loc[0], loc[1], .26), (loc[0]+.15*math.cos(a), loc[1]+.15*math.sin(a), .2), (loc[0]+.3*math.cos(a), loc[1]+.3*math.sin(a), .03)]], m["wood"], .028, 42)
def lamp(m, x, y, z, power=38):
    lathe([(0, 0), (.075, 0), (.08, .015), (.035, .035), (.022, .07), (.03, .10), (.075, .14), (.08, .18), (.045, .215), (.05, .25)], (x, y, z), m["brass"], 28, index=44)     # An oil lamp with a glass globe and a chimney.
    lathe([(.045, .25), (.115, .30), (.125, .345), (.095, .395), (.045, .43), (.038, .45)], (x, y, z), m["glass"], 40, index=45); lathe([(.026, .44), (.024, .60)], (x, y, z), m["glass"], 24, index=46)
    light("POINT", (x-.02, y-.17, z+.36), power, (1, .60, .28), .06)
def book_mesh(m, page_img=None, w=.30, h=.40, thick=.022):
    """An open book lying flat, spine along y. Pages bulge toward the spine."""
    r = link(bpy.data.objects.new("book", None)); n = 24
    for s in (-1, 1):
        v, f, uv = [], [], []
        for i in range(n+1):
            u = i/n; zz = thick*(1.15*math.sin(min(u*5, 1)*math.pi/2)*(1-u*.35)+.1)
            for q in (-h/2, h/2): v.append((s*u*w, q, zz)); uv.append((u if s > 0 else 1-u, 0 if q < 0 else 1))
        b = len(v); v += [(s*w*i/n, q, .003) for i in range(n+1) for q in (-h/2, h/2)]
        for i in range(n):
            a = 2*i; f.append((a, a+2, a+3, a+1) if s > 0 else (a, a+1, a+3, a+2)); f.append((a, b+a, b+a+2, a+2)); f.append((a+1, a+3, b+a+3, b+a+1))
        f.append((2*n, b+2*n, b+2*n+1, 2*n+1)); o = mesh("pages", v, f, m["page"], 50); l = o.data.uv_layers.new(name="UV")
        for p in o.data.polygons:
            for li in p.loop_indices: k = o.data.loops[li].vertex_index; l.data[li].uv = uv[k] if k < b else (.02, .02)
        o.parent = r
        if page_img and page_img[(s+1)//2]:
            q = bpy.data.materials.new("print"); q.pass_index = 91; q.use_nodes = True; t = q.node_tree; bs = t.nodes["Principled BSDF"]; bs.inputs["Roughness"].default_value = .9; bs.inputs["Specular IOR Level"].default_value = .1; im = t.nodes.new("ShaderNodeTexImage"); im.image = bpy.data.images.load(page_img[(s+1)//2])
            mx = t.nodes.new("ShaderNodeMix"); mx.data_type = "RGBA"; mx.blend_type = "MULTIPLY"; mx.inputs[0].default_value = 1; mx.inputs[7].default_value = (.93, .82, .62, 1); t.links.new(im.outputs[0], mx.inputs[6]); t.links.new(mx.outputs[2], bs.inputs[0]); o.data.materials.append(q)
            for i in range(n): o.data.polygons[i*3].material_index = 1
        box((w+.012, h+.02, .006), (s*(w/2+.004), 0, 0), m["s4"], bevel=.002, parent=r, index=51)
    return r
def scalp(c, l):     # Where hair grows, from the rest pose of the head.
    top = np.clip((c[:, 2]-1.695)/.02, -1, 1); back = np.minimum(np.clip((c[:, 1]-.012)/.02, -1, 1), np.clip((c[:, 2]-1.575)/.03, -1, 1)); front = np.clip((c[:, 1]+.083+(c[:, 2]-1.70)*.35)/.015, -1, 1)
    return np.where(l == 0, np.minimum(np.maximum(top, back), front), -1)
def beard(c, l): return np.where(l == 0, np.minimum(np.minimum(np.clip((1.578-c[:, 2]+np.abs(c[:, 0])*.45)/.012, -1, 1), np.clip((.0-c[:, 1])/.02, -1, 1)), np.clip((c[:, 2]-1.518)/.01, -1, 1)), -1)
def glasses(m):
    def f(root, hm):
        ps = []
        for s in (-1, 1): ps.append([(s*.033+.023*math.cos(a*.3), -.108+.004*abs(math.cos(a*.3)), 1.636+.019*math.sin(a*.3)) for a in range(22)]); ps.append([(s*.056, -.105, 1.64), (s*.078, -.05, 1.645), (s*.083, .005, 1.64)])
        ps.append([(-.010, -.110, 1.64), (0, -.114, 1.644), (.010, -.110, 1.64)]); o = tube(ps, m["steel"], .0016, 60, 2); o.parent = root; o.matrix_local = hm
    return f
def seated(yaw_head=0, nod=0, hands="rest", lean=0):
    def p(rig):
        rig.pose.bones["pelvis"].matrix = Matrix.Translation((0, .06, -.37)) @ rig.pose.bones["pelvis"].matrix; bpy.context.view_layer.update()
        for s, k in (("L", 1), ("R", -1)):
            b = rig.pose.bones["ik_foot."+s]; m = b.matrix.copy(); m.translation = Vector((k*.15, -.42-(.06 if k > 0 else 0), .10)); b.matrix = m; b = rig.pose.bones["pole_knee."+s]; m = b.matrix.copy(); m.translation = Vector((k*.22, -1.3, 1.1)); b.matrix = m; bpy.context.view_layer.update()
        turn(rig, "spine_01", x=lean); turn(rig, "spine_03", x=lean*.4)
        if hands == "rest": hand(rig, "L", (.40, -.24, .80), (-.05, -1, -.12), (0, 0, -1)); hand(rig, "R", (-.40, -.24, .80), (.05, -1, -.12), (0, 0, -1))
        if hands == "knees": hand(rig, "L", (.14, -.36, .70), (-.35, -1, -.35), (0, 0, -1)); hand(rig, "R", (-.12, -.34, .70), (.45, -1, -.3), (0, 0, -1))
        if hands == "one": hand(rig, "L", (.39, -.26, .80), (-.05, -1, -.16), (0, 0, -1)); hand(rig, "R", (-.13, -.33, .71), (.40, -1, -.3), (0, 0, -1))
        for s in "LR": curl(rig, s, 12)
        turn(rig, "head", x=nod, z=yaw_head)
    return p
def grandpa(m, **k): return person(action=None, helmet=False, gear=False, rifle=False, split=(waistcoat(m["shirt"], (.050, .036, .028)), m["trousers"], m["shoes"]), shells=[("Head", scalp, .014, m["white"], 1.1), ("Head", beard, .012, m["white"], 1.4), ("Head", lambda c, l: np.where(l == 2, 1, -1), .004, m["white"], 1)], **k)
def boy(m, **k): return person(action=None, helmet=False, gear=False, rifle=False, moustache=False, split=(waistcoat(m["shirt"], (.065, .043, .030)), m["cord"], m["shoes"]), shells=[("Head", scalp, .022, m["brown"], 1.3)], index=20, **k)
def room(m, gap=None):
    box((9, 8, .1), (0, 0, -.05), m["floor"], index=1); box((9, .1, 3.4), (0, 3.2, 1.7), m["wall"], index=2); box((.1, 8, 3.4), (-3.6, 0, 1.7), m["wall"], index=2); box((.1, 8, 3.4), (3.9, 0, 1.7), m["wall"], index=2); box((9, 8, .1), (0, 0, 3.4), m["wall"], index=2)
    at = None
    for i, x in enumerate((-2.75, -1.22, 1.36, 2.9)): _, a = shelf(x, 2.98, 1.46, 2.75, m, seed=i+3, gap=gap if i == 3 else None); at = a or at
    for i, y in enumerate((-.75, .75, 2.2)): shelf(-3.38, y, 1.44, 2.75, m, math.pi/2, 20+i)
    # The window between the bookcases, with the evening outside.
    box((.92, .02, 1.5), (.07, 3.14, 1.72), m["night"], index=70)
    for x in (-.40, .07, .54): box((.05, .06, 1.6), (x, 3.11, 1.72), m["wood"], index=71)
    for zz in (.95, 1.72, 2.48): box((1.0, .06, .05), (.07, 3.11, zz), m["wood"], index=71)
    for s in (-1, 1): tube([[(.07+s*(.40+.03*k), 3.02+.03*(k % 2), 2.7), (.07+s*(.43+.03*k), 3.0+.04*(k % 2), 1.6), (.07+s*(.42+.032*k), 3.02+.03*(k % 2), .5)] for k in range(6)], m["curtain"], .035, 72)
    box((3.4, 2.6, .012), (.1, .6, .006), m["rug2"], index=73); box((3.1, 2.3, .014), (.1, .6, .008), m["rug"], index=74); box((2.5, 1.7, .016), (.1, .6, .009), m["rug2"], index=75); box((2.4, 1.6, .018), (.1, .6, .010), m["rug"], index=76)
    light("AREA", (.07, 2.95, 1.75), 5, (.6, .65, .8), 1.2, (.07, 0, .9)); return at
def study():
    reset(); m = mats(); world((.10, .13, .2), .22); room(m)
    armchair(m, (.95, 1.35, 0), -.62); grandpa(m, loc=(.95, 1.35, 0), yaw=-.62, pose=seated(-16, 5, "one", 6))
    table(m, (-.02, 1.55, 0)); lamp(m, .10, 1.46, .745, 38);
    lathe([(.0, 0), (.028, 0), (.04, .055)], (-.22, 1.42, .75), m["china"], 24, index=52)
    box((.44, .44, .07), (-.95, .22, .44), m["leather"], (0, 0, .5), .03, 30, 4)
    for a in (.8, 2.37, 3.94, 5.5): tube([[(-.95+.17*math.cos(a+.5), .22+.17*math.sin(a+.5), .42), (-.95+.22*math.cos(a+.5), .22+.22*math.sin(a+.5), 0)]], m["dark"], .018, 36)
    boy(m, loc=(-.95, .20, 0), yaw=2.18, pose=seated(4, 3, "knees", 10))
    light("AREA", (-2.4, -1.6, 2.4), 24, (1, .66, .42), 1.4, (0, 1.2, .8)); light("SPOT", (-.25, .75, 1.65), 11, (1, .64, .34), .10, (.95, 1.2, 1.0), 62); camera((-1.35, -1.1, 1.38), (.55, 1.7, 1.0), 33); render("study", samples=70, bounces=5)
def question():
    """Over the grandfather's shoulder: the young man asks."""
    reset(); m = mats(); world((.10, .10, .11), .16); room(m); grandpa(m, loc=(.95, 1.35, 0), yaw=-1.05, pose=seated(0, 0)); table(m, (-.02, 1.75, 0)); lamp(m, -.10, 1.85, .745, 16)
    boy(m, loc=(-.95, .20, 0), yaw=2.18, pose=seated(-5, -9, "knees", 15)); box((.44, .44, .07), (-.95, .22, .44), m["leather"], (0, 0, .5), .03, 30, 4)
    light("SPOT", (-.1, 1.5, 1.75), 15, (1, .66, .38), .12, (-.8, .3, 1.1), 60); light("AREA", (1.9, .3, 2.0), 9, (1, .7, .45), .8, (-1.6, .1, 1.1)); camera((2.1, 2.5, 1.36), (-.72, .20, 1.04), 66); render("question", samples=70, bounces=4)
def shelfshot():
    reset(); m = mats(); world((.10, .13, .2), .16); root, at = room(m, gap=(4, .30)); p = root.location+at; print("GAP", p)
    def reach(rig):
        turn(rig, "spine_01", x=-3); turn(rig, "spine_03", x=-4, z=-10); turn(rig, "clavicle.R", y=12); turn(rig, "head", x=-14, z=8)
        hand(rig, "R", (-.44, -.42, 1.64), (.05, -.75, .30), (1, 0, 0)); hand(rig, "L", (.30, -.24, .98), (-.1, -.5, -.6), (-.6, 0, -.4)); curl(rig, "L", 16); curl(rig, "R", 14)
    # He faces the shelf, his right hand is on the book.
    gx, gy = p.x-.44, p.y-.72; _, parts = grandpa(m, loc=(gx, gy, 0), yaw=math.pi, pose=reach); box((.05, .20, .27), (p.x+.005, p.y-.15, p.z+.02), m["s7"], (.12, 0, 0), .006, 55); box((.044, .19, .255), (p.x+.005, p.y-.158, p.z+.02), m["page"], (.12, 0, 0), .002, 56)
    # His shadow is the soldier he was: the man casts none, an unseen soldier does.
    for o in bpy.data.objects:
        if o.parent and o.parent == parts["Uniform"].parent: o.visible_shadow = False
    s, sp = person((gx+.50, gy+.04, 0), math.pi-.25, "Idle_PortArms", 1)
    for o in sp.values(): o.visible_camera = o.visible_glossy = o.visible_diffuse = False
    light("SPOT", (gx-2.7, gy-1.0, .95), 170, (1, .60, .30), .015, (gx+.5, gy+.25, 1.35), 80); light("AREA", (gx-1.6, gy-2.4, 2.4), 7, (1, .7, .45), 1, (gx, gy, 1.3))
    camera((gx-1.35, gy-2.3, 1.45), (gx+.36, gy+.1, 1.42), 36); render("shelf", samples=70, bounces=4)
def book():
    reset(); m = mats(); world((.12, .13, .18), .2); images = os.path.join(os.path.dirname(HERE), "Images"); table(m, (0, -.32, 0), .75); box((9, 9, .1), (0, 0, -.05), m["rug"], index=1)
    b = book_mesh(m, (os.path.join(TMP, "page_left.png"), os.path.join(TMP, "page_right.png")), .34, .44); b.location = (0, 0, .75); b.rotation_euler = (0, 0, .10)
    def p(rig):
        rig.pose.bones["pelvis"].matrix = Matrix.Translation((0, 0, -.37)) @ rig.pose.bones["pelvis"].matrix; bpy.context.view_layer.update()
        turn(rig, "spine_01", x=14); turn(rig, "spine_03", x=8); hand(rig, "R", (-.33, -.52, .866), (.45, -1, -.06), (0, .06, -1)); hand(rig, "L", (.36, -.50, .878), (-.30, -1, -.06), (0, .06, -1)); curl(rig, "L", 9); curl(rig, "R", 9)
    grandpa(m, loc=(.02, .79, -.06), yaw=.0, pose=p)
    lathe([(0, .004), (.055, .004), (.075, .014)], (-.47, -.02, .745), m["china"], 32, index=52); lathe([(0, .012), (.026, .012), (.042, .066), (.040, .066), (.026, .02)], (-.47, -.02, .745), m["china"], 32, index=53); lathe([(0, .055), (.038, .055)], (-.47, -.02, .745), m["tea"], 32, index=54)
    # A medal beside the book.
    lathe([(0, .004), (.018, .004), (.02, 0)], (.44, -.24, .747), m["brass"], 32, index=57); box((.032, .06, .002), (.447, -.195, .748), m["s2"], (0, 0, -.15), index=58)
    lamp(m, .50, .10, .745, 6); light("AREA", (-1.3, -.7, 1.9), 10, (1, .72, .5), .8, (0, 0, .75)); camera((-.03, -.74, 1.50), (.03, .03, .76), 32, focus=1.0, fstop=5); render("book", samples=70, bounces=4)
if __name__ == "__main__": {"study": study, "question": question, "shelf": shelfshot, "book": book}[sys.argv[-1]]()

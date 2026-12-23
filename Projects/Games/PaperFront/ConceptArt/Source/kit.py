"""Shared pieces for the concept scenes: people, props, ground, and rendering with passes."""
import bpy, math, os, random, sys, time, numpy as np
from mathutils import Vector, Matrix, Euler
HERE = os.path.dirname(os.path.abspath(__file__)); TMP = os.environ["CONCEPT_TMP"]
sys.path.insert(0, HERE)
ROOT = os.path.abspath(os.path.join(HERE, "../../../../.."))
SOLDIER = os.path.join(ROOT, "Assets/Characters/WW1Soldier/WW1Soldier_LowPoly.blend")
rnd = random.Random(4)
_mats = {}

def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True); _mats.clear()
    return bpy.context.scene

def link(o, index=0, parent=None):
    if o.name not in bpy.context.scene.collection.objects: bpy.context.scene.collection.objects.link(o)
    o.pass_index = index
    if parent: o.parent = parent
    return o

def mat(name, color=(.5, .5, .5), rough=.8, metal=0, index=0, noise=0, scale=8, bump=0, emit=0, spec=.3, stretch=(1, 1, 1), alpha=1):
    if name in _mats: return _mats[name]
    m = bpy.data.materials.new(name); m.use_nodes = True; m.pass_index = index; t = m.node_tree; b = t.nodes["Principled BSDF"]
    b.inputs["Base Color"].default_value = (*color, 1); b.inputs["Roughness"].default_value = rough
    b.inputs["Metallic"].default_value = metal; b.inputs["Specular IOR Level"].default_value = spec
    if emit: b.inputs["Emission Color"].default_value = (*color, 1); b.inputs["Emission Strength"].default_value = emit
    if noise or bump:
        co = t.nodes.new("ShaderNodeTexCoord"); mp = t.nodes.new("ShaderNodeMapping"); mp.inputs["Scale"].default_value = stretch
        n = t.nodes.new("ShaderNodeTexNoise"); n.inputs["Scale"].default_value = scale; n.inputs["Detail"].default_value = 8
        t.links.new(co.outputs["Object"], mp.inputs[0]); t.links.new(mp.outputs[0], n.inputs["Vector"])
        if noise:
            r = t.nodes.new("ShaderNodeValToRGB"); r.color_ramp.elements[0].position = .3; r.color_ramp.elements[1].position = .7
            r.color_ramp.elements[0].color = (*[c*(1-noise) for c in color], 1); r.color_ramp.elements[1].color = (*[min(1, c*(1+noise)) for c in color], 1)
            t.links.new(n.outputs[0], r.inputs[0]); t.links.new(r.outputs[0], b.inputs["Base Color"])
        if bump:
            bp = t.nodes.new("ShaderNodeBump"); bp.inputs["Strength"].default_value = bump; bp.inputs["Distance"].default_value = .02
            t.links.new(n.outputs[0], bp.inputs["Height"]); t.links.new(bp.outputs[0], b.inputs["Normal"])
    _mats[name] = m; return m

def mesh(name, verts, faces, m, index=0, smooth=False):
    me = bpy.data.meshes.new(name); me.from_pydata([tuple(v) for v in verts], [], faces); me.update()
    if m: me.materials.append(m)
    if smooth: me.polygons.foreach_set("use_smooth", [True]*len(me.polygons))
    return link(bpy.data.objects.new(name, me), index)

def box(size, loc, m, rot=(0, 0, 0), bevel=0, index=0, seg=2, parent=None, subsurf=0):
    x, y, z = [s/2 for s in size]
    v = [(i, j, k) for i in (-x, x) for j in (-y, y) for k in (-z, z)]
    o = mesh("box", v, [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)], m, index, bevel > 0)
    o.location = loc; o.rotation_euler = rot
    if parent: o.parent = parent
    if bevel:
        b = o.modifiers.new("b", "BEVEL"); b.width = bevel; b.segments = seg; b.limit_method = "NONE"
    if subsurf: s = o.modifiers.new("s", "SUBSURF"); s.levels = s.render_levels = subsurf
    return o

def lathe(profile, loc, m, n=32, rot=(0, 0, 0), index=0, parent=None):
    v = [(r*math.cos(2*math.pi*i/n), r*math.sin(2*math.pi*i/n), z) for r, z in profile for i in range(n)]
    f = [(k*n+i, k*n+(i+1) % n, (k+1)*n+(i+1) % n, (k+1)*n+i) for k in range(len(profile)-1) for i in range(n)]
    o = mesh("lathe", v, f, m, index, True); o.location = loc; o.rotation_euler = rot
    if parent: o.parent = parent
    return o

def tube(paths, m, radius=.02, index=0, res=3, cyclic=False):
    """paths: lists of (x, y, z) or (x, y, z, radius factor)."""
    c = bpy.data.curves.new("tube", "CURVE"); c.dimensions = "3D"; c.bevel_depth = radius; c.bevel_resolution = res; c.use_fill_caps = True
    for p in paths:
        s = c.splines.new("POLY"); s.points.add(len(p)-1); s.use_cyclic_u = cyclic
        for q, a in zip(s.points, p): q.co = (*a[:3], 1); q.radius = a[3] if len(a) > 3 else 1
    c.materials.append(m); return link(bpy.data.objects.new("tube", c), index)

def ball(r, loc, m, index=0, scale=(1, 1, 1), sub=3, rough=0, freq=2.0, parent=None):
    bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=sub, radius=1); o = bpy.context.object; me = o.data
    if rough:
        off = Vector((rnd.random()*50, rnd.random()*50, 0)); from mathutils import noise
        for v in me.vertices: v.co *= 1+rough*noise.fractal(v.co*freq+off, 1, 2, 4)
    me.polygons.foreach_set("use_smooth", [True]*len(me.polygons)); me.materials.clear(); me.materials.append(m)
    o.scale = [r*s for s in scale]; o.location = loc; o.pass_index = index
    if parent: o.parent = parent
    return o

# --- Ground ---
def _vn(x, y, s):
    ix = np.floor(x).astype(np.int64); iy = np.floor(y).astype(np.int64); fx = x-ix; fy = y-iy; fx = fx*fx*(3-2*fx); fy = fy*fy*(3-2*fy)
    def h(a, b): q = np.sin(a*127.1+b*311.7+s*74.7)*43758.5453; return q-np.floor(q)
    return (h(ix, iy)*(1-fx)+h(ix+1, iy)*fx)*(1-fy)+(h(ix, iy+1)*(1-fx)+h(ix+1, iy+1)*fx)*fy
def noise2(x, y, f=1.0, s=0, o=4): return sum((_vn(x*f*2**i, y*f*2**i, s+i)-.5)*.5**i for i in range(o))
def craters(x, y, list_):
    h = np.zeros_like(x)
    for cx, cy, r, d in list_:
        q = np.hypot(x-cx, y-cy)/r; h += np.where(q < 1, -d*(1-q*q), 0)+d*.38*np.exp(-((q-1.12)/.22)**2)
    return h
def ground(fn, x0, x1, y0, y1, nx, ny, m, index=1, near=None):
    """Heightfield. near=(y, power) puts more rows close to the camera."""
    xs = np.linspace(x0, x1, nx); t = np.linspace(0, 1, ny); ys = y0+(y1-y0)*(t**near if near else t)
    X, Y = np.meshgrid(xs, ys); Z = fn(X, Y); v = np.stack([X, Y, Z], -1).reshape(-1, 3)
    i = np.arange((ny-1)*nx).reshape(ny-1, nx)[:, :-1].ravel(); f = np.stack([i, i+1, i+nx+1, i+nx], -1)
    me = bpy.data.meshes.new("ground"); me.from_pydata(v.tolist(), [], f.tolist()); me.materials.append(m)
    me.polygons.foreach_set("use_smooth", [True]*len(me.polygons)); me.update(); return link(bpy.data.objects.new("ground", me), index)

# --- Props ---
def tree(loc, height, m, index=0, seed=0, lean=.08, r=.2):
    g = random.Random(seed); paths = []
    def grow(p, d, L, rad, lvl):
        n = 6; pts = [(*p, rad)]
        for i in range(n):
            d = (d+Vector((g.gauss(0, .13), g.gauss(0, .13), g.gauss(.02, .06)))).normalized(); p = p+d*L/n
            rad *= .9 if lvl == 0 else .78; pts.append((*p, max(rad, .03)))
            if lvl < 2 and i > (2 if lvl == 0 else 0) and g.random() < .75:
                s = (d*.5+Vector((g.gauss(0, .8), g.gauss(0, .8), g.uniform(-.1, .6)))).normalized(); grow(p.copy(), s, L*g.uniform(.15, .42), rad*.5, lvl+1)
        if lvl == 0:      # Splintered top.
            for _ in range(4): q = p+Vector((g.gauss(0, .09), g.gauss(0, .09), g.uniform(.2, .7))); paths.append([(*p, rad*.6), (*q, .03)])
        paths.append(pts)
    grow(Vector(loc)-Vector((0, 0, .3)), Vector((g.gauss(0, lean), g.gauss(0, lean), 1)).normalized(), height, 1, 0)
    return tube(paths, m, r, index, 3)

def wire(a, b, m, wood, index=0, seed=0, coils=True, fn=None, posts=4, h=1.1):
    g = random.Random(seed); a, b = Vector(a), Vector(b); n = 60; paths = []; tops = []
    for k in range(posts):
        p = a.lerp(b, k/(posts-1)); p.z = fn(np.array([p.x]), np.array([p.y]))[0] if fn else p.z
        top = p+Vector((g.gauss(0, .12), g.gauss(0, .12), h*g.uniform(.85, 1.15))); tube([[(*(p-Vector((0, 0, .3))), 1), (*top, .8)]], wood, .045, index); tops.append((p, top))
    for (p0, t0), (p1, t1) in zip(tops, tops[1:]):
        for lv in (.35, .65, .95):
            q0, q1 = p0.lerp(t0, lv), p1.lerp(t1, lv if g.random() < .7 else .5); pts = []
            for i in range(25): u = i/24; pts.append((*(q0.lerp(q1, u)-Vector((0, 0, .13*math.sin(math.pi*u)))),))
            paths.append(pts)
            for i in range(1, 24, 2): c = Vector(pts[i]); d = Vector((g.gauss(0, 1), g.gauss(0, 1), g.gauss(0, 1))).normalized()*.045; paths.append([tuple(c-d), tuple(c+d)])
    if coils:
        L = (b-a).length; pts = []; side = (b-a).normalized().cross(Vector((0, 0, 1)))
        for i in range(int(L*42)):
            u = i/(L*42); p = a.lerp(b, u); z = fn(np.array([p.x]), np.array([p.y]))[0] if fn else p.z; th = i*.42; R = .38+.06*math.sin(i*.05)
            q = p+side*R*math.cos(th)+(b-a).normalized()*.1*math.sin(th*.5); pts.append((q.x, q.y, z+.36+R*math.sin(th)))
            if i % 5 == 0: d = Vector((g.gauss(0, 1), g.gauss(0, 1), g.gauss(0, 1))).normalized()*.035; q.z = pts[-1][2]; paths.append([tuple(q-d), tuple(q+d)])
        paths.append(pts)
    return tube(paths, m, .006, index, 1)

def sandbag(loc, rot, m, index=0, s=1.0):
    return box((.62*s*rnd.uniform(.92, 1.08), .36*s, .22*s), loc, m, (rnd.gauss(0, .06)+rot[0], rnd.gauss(0, .06)+rot[1], rnd.gauss(0, .08)+rot[2]), .1*s, index, 3, subsurf=1)

def plume(loc, h, m, index=0, seed=0, spread=.35, n=26):
    g = random.Random(seed)
    for i in range(n):
        u = (i+.5)/n; r = h*(.07+.15*u)*g.uniform(.8, 1.25); a = g.random()*6.28; d = h*spread*u**1.2*g.uniform(.1, 1)
        ball(r, (loc[0]+math.cos(a)*d, loc[1]+math.sin(a)*d*.5, loc[2]+h*u*.95), m, index+i % 3, sub=4, rough=.55, freq=1.3)

# --- People ---
_src = {}
def _load():
    if _src and all(o.name in bpy.data.objects for o in _src.values()): return _src
    _src.clear()
    with bpy.data.libraries.load(SOLDIER, link=False) as (a, b):
        b.objects = [n for n in a.objects if not n.startswith("Studio")]; b.actions = list(a.actions)
    for o in b.objects:
        bpy.context.scene.collection.objects.link(o); o.hide_render = True
        _src["rig" if o.type == "ARMATURE" else o.name.split("_")[-1] if "LP_" in o.name else "Rifle"] = o
    _src["acts"] = None; del _src["acts"]
    return _src

def parts_of(me):
    p = list(range(len(me.vertices)))
    def f(a):
        while p[a] != a: p[a] = p[p[a]]; a = p[a]
        return a
    for e in me.edges:
        a, b = f(e.vertices[0]), f(e.vertices[1])
        if a != b: p[a] = b
    return [f(i) for i in range(len(p))]

def waistcoat(shirt, color):
    """A shirt material with a waistcoat over it, from the "vest" value of the mesh."""
    m = shirt.copy(); t = m.node_tree; b = next(n for n in t.nodes if n.type == "BSDF_PRINCIPLED"); s = b.inputs["Base Color"]; a = t.nodes.new("ShaderNodeAttribute"); a.attribute_name = "vest"; g = t.nodes.new("ShaderNodeMath"); g.operation = "GREATER_THAN"; g.inputs[1].default_value = 0; t.links.new(a.outputs["Fac"], g.inputs[0])
    x = t.nodes.new("ShaderNodeMix"); x.data_type = "RGBA"; x.inputs[7].default_value = (*color, 1); t.links.new(g.outputs[0], x.inputs[0])
    if s.is_linked: t.links.new(s.links[0].from_socket, x.inputs[6])
    else: x.inputs[6].default_value = s.default_value[:]
    t.links.new(x.outputs[2], s); return m

def rest_groups(src):
    """Labels every vertex of the gear and head with the part it belongs to, from its place in the rest pose."""
    if "_groups" in bpy.app.driver_namespace and bpy.app.driver_namespace["_groups"][0] == src["rig"].name: return bpy.app.driver_namespace["_groups"][1]
    out = {}
    for k in ("Gear", "Head", "Uniform"):
        me = src[k].data; r = parts_of(me); co = np.array([v.co[:] for v in me.vertices]); r = np.array(r); lab = np.zeros(len(r), int)
        for q in set(r.tolist()):
            s = r == q; mn, mx = co[s].min(0), co[s].max(0)
            if k == "Gear": lab[s] = 1 if mn[2] > 1.5 else 0                       # 1: helmet and chin strap.
            if k == "Head": lab[s] = 2 if s.sum() > 150 and mn[1] < -.1 and mx[2] < 1.62 else 3 if abs(mn[0]) > .4 or mn[0] > .4 else 0   # 2: moustache, 3: hands.
        out[k] = lab
    bpy.app.driver_namespace["_groups"] = (src["rig"].name, out); return out

def person(loc=(0, 0, 0), yaw=0, action="Walk_PortArms", frame=1, pose=None, helmet=True, gear=True, rifle=True, moustache=True, uniform=True,
           mats=None, index=10, scale=1.0, tilt=(0, 0), keep=None, shells=(), attach=(), split=None):
    """A posed copy of the soldier, turned into plain meshes. pose(rig) can change the bones."""
    src = _load(); rig = src["rig"]; sc = bpy.context.scene; labels = rest_groups(src)
    for b in rig.pose.bones: b.matrix_basis = Matrix()
    if action:
        rig.animation_data_create(); act = next(a for a in bpy.data.actions if a.name.startswith(action)); rig.animation_data.action = act
        if hasattr(rig.animation_data, "action_slot") and act.slots: rig.animation_data.action_slot = act.slots[0]
        sc.frame_set(int(frame), subframe=frame-int(frame))
    elif rig.animation_data: rig.animation_data.action = None
    bpy.context.view_layer.update()
    if pose:
        if action:      # Keep what the action gave, then let the pose change it.
            keepm = {b.name: b.matrix_basis.copy() for b in rig.pose.bones}; rig.animation_data.action = None
            for b in rig.pose.bones: b.matrix_basis = keepm[b.name]
        pose(rig); bpy.context.view_layer.update()
    dg = bpy.context.evaluated_depsgraph_get(); root = bpy.data.objects.new("person", None); link(root)
    root.location = loc; root.rotation_euler = (tilt[0], tilt[1], yaw); root.scale = (scale,)*3; res = {}
    for j, k in enumerate(("Uniform", "Head", "Gear", "Rifle")):
        if (k == "Rifle" and not rifle) or (k == "Uniform" and not uniform): continue
        ev = src[k].evaluated_get(dg); me = bpy.data.meshes.new_from_object(ev, depsgraph=dg); me.transform(src[k].matrix_world)
        rest = np.array([v.co[:] for v in src[k].data.vertices])
        for key, fn, inflate, m, rough in shells:      # Hair and beards: a thicker copy of a part of the head.
            if key != k: continue
            w = fn(rest, labels[k]); sh = me.copy(); nr = [v.normal.copy() for v in me.vertices]; q = rest*140; nz = noise2(q[:, 0]+q[:, 2]*.6, q[:, 1]+q[:, 2]*.3, 1, 3)
            for v, n, a, b in zip(sh.vertices, nr, w, nz): v.co += n*(inflate*min(a, 1)*(1+rough*b)-.004*(a <= 0))
            import bmesh
            bm = bmesh.new(); bm.from_mesh(sh); bm.verts.ensure_lookup_table(); bmesh.ops.delete(bm, geom=[v for v, a in zip(bm.verts, w) if a <= -.5], context="VERTS"); bm.to_mesh(sh); bm.free()
            sh.materials.clear(); sh.materials.append(m); so = link(bpy.data.objects.new("shell", sh), index+5); so.parent = root
            sb = so.modifiers.new("s", "SUBSURF"); sb.levels = sb.render_levels = 1
        drop = np.zeros(len(me.vertices), bool)
        if k == "Gear": drop = (labels[k] == 1) & (not helmet) | (labels[k] == 0) & (not gear)
        if k == "Head": drop = (labels[k] == 2) & (not moustache)
        if keep and k in keep: drop |= ~keep[k](labels[k], np.array([v.co[:] for v in src[k].data.vertices]))
        if drop.all(): continue
        if drop.any():
            import bmesh
            bm = bmesh.new(); bm.from_mesh(me); bm.verts.ensure_lookup_table(); bmesh.ops.delete(bm, geom=[v for v, d in zip(bm.verts, drop) if d], context="VERTS"); bm.to_mesh(me); bm.free()
        o = bpy.data.objects.new("person_"+k, me); link(o, index+j); o.parent = root
        if mats and k in mats: me.materials.clear(); me.materials.append(mats[k])
        if split and k == "Uniform":                    # Civilian clothes: one material for each piece of the uniform.
            me.materials.clear(); [me.materials.append(q) for q in split]
            pr = np.array(parts_of(src[k].data)); lab = np.zeros(len(pr), int)
            for q in set(pr.tolist()):
                a = pr == q; mx = rest[a, 2].max(); mn = rest[a, 2].min(); lab[a] = 0 if mn > .7 else 2 if mx < .2 else 1
            x, z = np.abs(rest[:, 0]), rest[:, 2]; sd = np.minimum(np.minimum(np.interp(z, [1.0, 1.2, 1.38, 1.48], [.23, .185, .165, .115])-x, 1.49-z), np.where(rest[:, 1] < 0, x-(z-1.27)*.40, 1))
            at = me.attributes.new("vest", "FLOAT", "POINT"); at.data.foreach_set("value", np.where(lab == 0, sd, -1).astype(np.float32))    # Above 0 inside the waistcoat; the material draws the edge.
            for f in me.polygons: f.material_index = int(lab[f.vertices[0]])
        res[k] = o
    pb = rig.pose.bones["head"]; hm = pb.matrix @ pb.bone.matrix_local.inverted()
    for a in attach: a(root, hm)
    return root, res

def bone(rig, name, head, tail=None, roll_ref=None):
    """Places a control bone in the space of the figure."""
    b = rig.pose.bones[name]; head = Vector(head); q = (Vector(tail)-head).to_track_quat("Y", "Z") if tail else b.matrix.to_quaternion()
    if roll_ref is not None:
        y = (Vector(tail)-head).normalized(); x = y.cross(Vector(roll_ref)).normalized(); q = Matrix((x, y, x.cross(y))).transposed().to_quaternion()
    b.matrix = Matrix.Translation(head) @ q.to_matrix().to_4x4(); bpy.context.view_layer.update()
def turn(rig, name, x=0, y=0, z=0):
    """Rotates a bone about the axes of the figure (degrees)."""
    b = rig.pose.bones[name]; m = b.matrix.copy(); p = m.translation.copy()
    r = Euler([math.radians(a) for a in (x, y, z)]).to_matrix().to_4x4(); b.matrix = Matrix.Translation(p) @ r @ Matrix.Translation(-p) @ m; bpy.context.view_layer.update()

def hand(rig, side, wrist, direction, palm):
    """Puts a hand at a place, with the fingers along direction and the palm facing palm."""
    b = rig.pose.bones["ik_hand."+side]; sx = 1 if side == "L" else -1; rl = b.bone.matrix_local.to_3x3()
    def frame(d, p): d = Vector(d).normalized(); p = Vector(p); p = (p-d*p.dot(d)).normalized(); return Matrix((d, p, d.cross(p))).transposed()
    rot = frame(direction, palm) @ frame((.7*sx, 0, -.7), (-.7*sx, 0, -.7)).inverted()
    b.matrix = Matrix.Translation(Vector(wrist)) @ (rot @ rl).to_4x4(); bpy.context.view_layer.update()
def curl(rig, side, deg, thumb=10):
    for f in ("index", "middle", "ring", "pinky"):
        for j in (1, 2, 3): rig.pose.bones[f"{f}_0{j}.{side}"].rotation_mode = "XYZ"; rig.pose.bones[f"{f}_0{j}.{side}"].rotation_euler.x += math.radians(deg)
def move(rig, name, d):
    b = rig.pose.bones[name]; m = b.matrix.copy(); m.translation += Vector(d); b.matrix = m; bpy.context.view_layer.update()
RIFLE_AT = Vector((-.56, -.015, .965)); RIFLE_FWD = (Vector((-.89, -.71, .73))-Vector((-.49, .30, 1.0))).normalized()
RIFLE_UP = (RIFLE_AT-Vector((-.605, -.02, .91))); RIFLE_UP = (RIFLE_UP-RIFLE_FWD*RIFLE_UP.dot(RIFLE_FWD)).normalized()
def aim(rig, at, fwd, up=(0, 0, 1)):
    """Moves the rifle and both hands together, so the grip from the animation stays."""
    w = rig.pose.bones["weapon.R"]; T = w.matrix @ w.bone.matrix_local.inverted(); R = T.to_3x3()
    def fr(f, u): f = Vector(f).normalized(); u = Vector(u); u = (u-f*u.dot(f)).normalized(); return Matrix((f, u, f.cross(u))).transposed()
    a = T @ RIFLE_AT; M = Matrix.Translation(Vector(at)) @ (fr(fwd, up) @ fr(R @ RIFLE_FWD, R @ RIFLE_UP).inverted()).to_4x4() @ Matrix.Translation(-a)
    n = {k: M @ rig.pose.bones[k].matrix for k in ("ik_hand.R", "ik_hand.L")}
    for k, m in n.items(): rig.pose.bones[k].matrix = m; bpy.context.view_layer.update()
    pb = rig.pose.bones
    for side in "LR":                                 # The arms may be too short for the new place: bring the shoulder along until the hand is on the rifle.
        for _ in range(4):
            miss = pb["ik_hand."+side].head-pb["hand."+side].head
            if miss.length < .001: break
            move(rig, "clavicle."+side, miss*1.05)
    w = pb["weapon.R"]; R = (w.matrix @ w.bone.matrix_local.inverted()).to_3x3(); f, u = (R @ RIFLE_FWD).normalized(), (R @ RIFLE_UP).normalized(); s = f.cross(u)
    curl(rig, "L", 9); bpy.context.view_layer.update()
    for name, d in (("thumb_01.L", f*.90+u*.60-s*.30), ("thumb_02.L", f*.65+u*.75+s*.25), ("thumb_03.L", f*.35+u*.40+s*.90)):   # The thumb closes over the other side of the wood.
        b = pb[name]; m = b.matrix.copy(); q = (m.to_3x3() @ Vector((0, 1, 0))).rotation_difference(d.normalized()).to_matrix(); r = (q @ m.to_3x3()).to_4x4(); r.translation = m.translation; b.matrix = r; bpy.context.view_layer.update()
def stahlhelm(m, index=50):
    """German steel helmet, fitted to the head bone."""
    def f(root, hm):
        n = 40; prof = [(0, .125), (.045, .121), (.085, .102), (.112, .07), (.124, .03), (.128, 0), (.133, -.02), (.150, -.05)]; v = []
        for r, z in prof:
            for i in range(n):
                a = 2*math.pi*i/n; c, s = math.cos(a), math.sin(a); k = max(0, -z/.05); front = max(0, -s)**2
                v.append((r*c*.95, r*s*1.16-(.022*front*k), z-.025*k*(1-front)+.012*k*front))
        F = [(k*n+i, k*n+(i+1) % n, (k+1)*n+(i+1) % n, (k+1)*n+i) for k in range(len(prof)-1) for i in range(n)]
        o = mesh("stahlhelm", v, F, m, index, True); o.parent = root; o.matrix_local = hm @ Matrix.Translation((0, .005, 1.675)); s = o.modifiers.new("s", "SOLIDIFY"); s.thickness = .004
    return f
def splat(x, y, r, m, fn, seed=0, index=98):
    """A pool on uneven ground."""
    n = 96; K = 10; a = np.arange(n)/n*2*np.pi
    rad = r*(.95+1.1*noise2(9+np.cos(a)*1.5+seed*3, 9+np.sin(a)*1.5, 1, 2, 3)+.35*np.maximum(noise2(9+np.cos(a)*5+seed, 9+np.sin(a)*5, 1, 4, 2), 0))
    vs = [(x, y)]+[(x+rad[i]*k/K*math.cos(a[i]), y+rad[i]*k/K*math.sin(a[i])) for k in range(1, K+1) for i in range(n)]
    zz = fn(np.array([p[0] for p in vs]), np.array([p[1] for p in vs]))+.012; fs = [(0, 1+i, 1+(i+1) % n) for i in range(n)]+[(1+k*n+i, 1+(k+1)*n+i, 1+(k+1)*n+(i+1) % n, 1+k*n+(i+1) % n) for k in range(K-1) for i in range(n)]
    return mesh("splat", [(*p, float(q)+.018) for p, q in zip(vs, zz)], fs, m, index, True)
def spray(at, d, m, n=60, seed=0, L=.9, size=.012, index=98):
    g = random.Random(seed); d = Vector(d).normalized(); at = Vector(at); ps = []
    for i in range(n):
        u = g.random()**1.4*L; s = Vector((g.gauss(0, 1), g.gauss(0, 1), g.gauss(0, 1)))*.22*(u+.05); p = at+d*u+s-Vector((0, 0, .5*u*u)); r = g.uniform(.4, 1.7)*(1.3-u/L); q = p+(d+s*1.5).normalized()*g.uniform(.01, .07); ps.append([(*p, r), (*q, r*.35)])
    return tube(ps, m, size, index, 2)

# --- Camera, light and rendering ---
def camera(loc, target, lens=35, roll=0, focus=None, fstop=2.8):
    c = bpy.data.cameras.new("cam"); c.lens = lens; c.clip_end = 2000; c.clip_start = .02; o = link(bpy.data.objects.new("cam", c)); o.location = loc
    o.rotation_euler = ((Vector(target)-Vector(loc)).to_track_quat("-Z", "Y") @ Euler((0, 0, math.radians(roll))).to_quaternion()).to_euler()
    if focus: c.dof.use_dof = True; c.dof.focus_distance = focus; c.dof.aperture_fstop = fstop
    bpy.context.scene.camera = o; return o
def light(kind, loc, energy, color=(1, 1, 1), size=1.0, target=None, spot=60):
    l = bpy.data.lights.new("l", kind); l.energy = energy; l.color = color; o = link(bpy.data.objects.new("l", l)); o.location = loc
    if kind == "AREA": l.size = size
    elif kind == "SUN": l.angle = math.radians(size)
    else: l.shadow_soft_size = size
    if kind == "SPOT": l.spot_size = math.radians(spot); l.spot_blend = .7
    if target: o.rotation_euler = (Vector(target)-Vector(loc)).to_track_quat("-Z", "Y").to_euler()
    return o
def world(color, strength=1):
    w = bpy.data.worlds.new("w"); bpy.context.scene.world = w; w.use_nodes = True; b = w.node_tree.nodes["Background"]; b.inputs[0].default_value = (*color, 1); b.inputs[1].default_value = strength

def render(name, w=1920, h=1080, samples=24, scale=100, bounces=3):
    s = bpy.context.scene; s.render.engine = "CYCLES"; c = s.cycles; c.device = "CPU"; c.samples = int(os.environ.get("CONCEPT_SAMPLES", samples)); c.use_denoising = True
    c.max_bounces = bounces; c.diffuse_bounces = bounces; c.glossy_bounces = 2; c.use_adaptive_sampling = True; c.adaptive_threshold = .05; c.caustics_reflective = c.caustics_refractive = False
    r = s.render; r.resolution_x = w; r.resolution_y = h; r.resolution_percentage = int(os.environ.get("CONCEPT_SCALE", scale)); r.film_transparent = False
    vl = bpy.context.view_layer; vl.use_pass_normal = vl.use_pass_z = vl.use_pass_object_index = vl.use_pass_material_index = True
    r.image_settings.media_type = "MULTI_LAYER_IMAGE"; r.image_settings.file_format = "OPEN_EXR_MULTILAYER"; r.image_settings.color_depth = "32"
    r.filepath = os.path.join(TMP, name + ".exr"); R = np.array(s.camera.matrix_world.to_3x3().inverted()); np.save(os.path.join(TMP, name + "_cam.npy"), R)
    t = time.time(); bpy.ops.render.render(write_still=True); print("RENDERED", name, round(time.time()-t), "s"); return R @ np.array([0, 0, 1.])

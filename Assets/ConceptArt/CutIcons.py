# Makes the editor's pictures (Assets/Editor) from Runestone_IconsAndLogo.png: cuts out the icons and the logo, and makes the
# black around them transparent. Needs Blender, for its Python with numpy:
#   blender.exe -b --factory-startup --python Assets/ConceptArt/CutIcons.py
import bpy, os, struct
import numpy as np

here = os.path.dirname(os.path.abspath(__file__))
sheet = os.path.join(here, "Runestone_IconsAndLogo.png")
out = os.path.join(here, "..", "Editor")
os.makedirs(os.path.join(out, "Icons"), exist_ok=True)
Size = 152  # Of an icon, with the empty border.
Rows = [(425, 600), (605, 775), (795, 950)]
Names = [
    ["Rune", "Settings", "Play", "Stop", "Folder", "Save", "Delete", "Tools"],
    ["File", "Layers", "Cube", "Search", "Bookmark", "Error", "Help", "Info"],
    ["Warning", "Check", "Close", "Add", "Remove", "Refresh", "Expand", "Power"]]
Centers = [125, 330, 527, 694, 881, 1061, 1243, 1420]   # Of the columns.

def load(path):
    image = bpy.data.images.load(path)
    image.colorspace_settings.name = 'Non-Color'
    w, h = image.size
    a = np.empty(w * h * 4, np.float32)
    image.pixels.foreach_get(a)
    return a.reshape(h, w, 4)[::-1, :, :3].copy()

def save(name, rgba):
    h, w = rgba.shape[:2]
    image = bpy.data.images.new(name, w, h, alpha=True)
    image.colorspace_settings.name = 'Non-Color'
    image.alpha_mode = 'STRAIGHT'
    image.pixels.foreach_set(rgba[::-1].astype(np.float32).ravel())
    image.filepath_raw = os.path.join(out, name + ".png")
    image.file_format = 'PNG'
    image.save()

def spread(mask, n=1):
    for _ in range(n):
        m = mask.copy()
        m[1:] |= mask[:-1]; m[:-1] |= mask[1:]; m[:, 1:] |= mask[:, :-1]; m[:, :-1] |= mask[:, 1:]
        mask = m
    return mask

def flood(seed, allowed):
    while True:
        m = spread(seed) & allowed
        if (m == seed).all():
            return m
        seed = m

def cut(rgb):
    value = rgb.max(2)
    # Glow is purple: much more blue than green. Stone is nearly gray.
    dark = (value < 23 / 255) | ((value < 75 / 255) & (rgb[..., 1] < 0.52 * value))
    # A hole is a dark area that is wide somewhere. Cracks in the stone are not.
    core = ~spread(~(value < 20 / 255), 3)
    seed = core.copy()
    seed[0] = seed[-1] = True; seed[:, 0] = seed[:, -1] = True
    outside = flood(seed & dark, dark)
    # Outside is only light: as visible as it is bright. The edge of the stone is in between.
    light = np.clip((value - 16 / 255) / (1 - 16 / 255), 0, 1)
    alpha = np.where(outside, light, 1.0)
    edge = spread(outside) & ~outside
    near = value.copy()
    for _ in range(2):
        p = np.pad(near, 1, mode='edge')
        near = np.max([p[1:-1, 1:-1], p[:-2, 1:-1], p[2:, 1:-1], p[1:-1, :-2], p[1:-1, 2:]], 0)
    alpha = np.where(edge, np.clip(value / np.maximum(near, 1e-3) * 1.15, 0.3, 1), alpha)
    color = np.where(outside[..., None], rgb / np.maximum(value, 1e-3)[..., None], np.where(edge[..., None], np.clip(rgb / alpha[..., None], 0, 1), rgb))
    return np.dstack([color, alpha])

def polygon(points, h, w):
    # How much of each pixel is inside.
    n = 4
    y, x = (np.mgrid[0:h * n, 0:w * n] + 0.5) / n
    inside = np.zeros(x.shape, bool)
    for (x0, y0), (x1, y1) in zip(points, points[1:] + points[:1]):
        if y0 != y1:
            inside ^= ((y0 > y) != (y1 > y)) & (x < (x1 - x0) * (y - y0) / (y1 - y0) + x0)
    return inside.reshape(h, n, w, n).mean((1, 3))

def over(top, bottom):
    a, b = top[..., 3:], bottom[..., 3:] * (1 - top[..., 3:])
    return np.dstack([(top[..., :3] * a + bottom[..., :3] * b) / np.maximum(a + b, 1e-4), a + b])

def shrink(rgba, size):
    # The mean of what is below each new pixel.
    h = rgba.shape[0]
    p = np.dstack([rgba[..., :3] * rgba[..., 3:], rgba[..., 3]])
    edges = np.linspace(0, h, size + 1)
    cover = np.clip(np.minimum(edges[1:, None], np.arange(h) + 1) - np.maximum(edges[:-1, None], np.arange(h)), 0, 1)
    cover /= cover.sum(1, keepdims=True)
    p = np.einsum('yi,xj,ijc->yxc', cover, cover, p)
    return np.dstack([p[..., :3] / np.maximum(p[..., 3:], 1e-4), p[..., 3]])

def brighten(rgba, power, factor):
    return np.dstack([np.clip(rgba[..., :3] ** power * factor, 0, 1), rgba[..., 3]])

rgb = load(sheet)
icons = {}
for (y0, y1), names in zip(Rows, Names):
    for center, name in zip(Centers, names):
        rgba = cut(rgb[y0:y1, max(center - 92, 0):center + 92])
        a = rgba[..., 3] > 0.5
        ys, xs = np.flatnonzero(a.any(1)), np.flatnonzero(a.any(0))
        cy, cx = (ys[0] + ys[-1] + 1) // 2, (xs[0] + xs[-1] + 1) // 2
        full = np.zeros((400, 400, 4))
        h, w = rgba.shape[:2]
        full[200 - cy:200 - cy + h, 200 - cx:200 - cx + w] = rgba
        half = Size // 2
        icons[name] = full[200 - half:200 + half, 200 - half:200 + half]

# Not on the sheet: made of the minus, standing up, and the play sign.
bar = np.rot90(icons["Remove"])
icons["Pause"] = over(np.roll(bar, -24, 1), np.roll(bar, 24, 1))
icons["Step"] = over(np.roll(icons["Play"], -20, 1), np.roll(bar, 56, 1))
for name, rgba in icons.items():
    save("Icons/" + name, rgba)

# The logo's stone is as dark as the smoke in places, so it is cut out along its outline. The rest is only light.
Stone = [(328, 40.5), (420.5, 141.7), (415.7, 182.5), (398, 280), (287, 382.7), (179.5, 257), (223.7, 146.7), (245, 131), (265, 111), (290, 79.5)]
value = rgb.max(2)
inside = polygon(Stone, 420, 1536)
light = np.clip((value[:420] - 14 / 255) / (95 / 255), 0, 1)
alpha = np.maximum(light, inside)
logo = np.dstack([np.clip(rgb[:420] / np.maximum(alpha, 1e-3)[..., None], 0, 1), alpha])
# The smoke ends softly, not at the picture's edge.
fade = np.minimum(np.minimum(np.arange(1536), 1535 - np.arange(1536)) / 60, 1)[None] * np.minimum((419 - np.arange(420)) / 25, 1)[:, None]
logo[..., 3] *= fade
save("Logo", logo[14:, 40:1500])

# The program's icon: the logo's stone, and in the small sizes the simpler one of the icons.
stone = np.zeros((352, 352, 4))
stone[:, 53:299] = np.dstack([rgb[:420], inside])[36:388, 177:423]
pictures = []
for size in (16, 20, 24, 32, 40, 48, 64, 128, 256):
    pictures.append(brighten(shrink(icons["Rune"], size), 0.65, 1.15) if size < 48 else brighten(shrink(stone, size), 0.8, 1.1))
data = []
for picture in pictures:
    n = picture.shape[0]
    pixels = (np.clip(picture[::-1][..., [2, 1, 0, 3]], 0, 1) * 255 + 0.5).astype(np.uint8).tobytes()
    data.append(struct.pack('<IiiHHIIiiII', 40, n, n * 2, 1, 32, 0, 0, 0, 0, 0, 0) + pixels + bytes((n + 31) // 32 * 4 * n))
with open(os.path.join(out, "Editor.ico"), 'wb') as file:
    file.write(struct.pack('<HHH', 0, 1, len(data)))
    offset = 6 + 16 * len(data)
    for picture, d in zip(pictures, data):
        n = picture.shape[0] % 256
        file.write(struct.pack('<BBBBHHII', n, n, 0, 0, 1, 32, len(d), offset))
        offset += len(d)
    for d in data:
        file.write(d)

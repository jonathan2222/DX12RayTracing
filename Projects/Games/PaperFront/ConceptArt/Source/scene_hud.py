"""Health and ammunition for the gameplay frames, as one transparent picture."""
import sys, os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from kit import *
reset(); pale = mat("pale", (.86, .78, .71), emit=1); red = mat("red", (.40, .02, .02), emit=1); dark = mat("dark", (.02, .015, .015), emit=1); serif = bpy.data.fonts.load("C:/Windows/Fonts/georgia.ttf")
def flat(x, y, w, h, m, z=0): box((w, h, .001), (x, y, z), m)
def text(s, x, y, size): c = bpy.data.curves.new("t", "FONT"); c.body = s; c.size = size; c.font = serif; c.materials.append(pale); o = link(bpy.data.objects.new("t", c)); o.location = (x, y, 0)
flat(-8.86, -4.0, .24, .08, pale); flat(-8.86, -4.0, .08, .24, pale); flat(-7.65, -4.0, 1.94, .15, dark); flat(-8.03, -4.0, 1.14, .11, red, .01)
text("5", 7.62, -4.10, .36); flat(7.96, -4.0, .012, .26, pale); text("15", 8.03, -4.10, .27); flat(8.52, -4.05, .10, .20, pale); mesh("tip", [(8.47, -3.94, 0), (8.57, -3.94, 0), (8.545, -3.86, 0), (8.52, -3.82, 0), (8.495, -3.86, 0)], [(0, 1, 2, 3, 4)], pale); flat(8.52, -4.165, .12, .02, pale)
c = camera((0, 0, 5), (0, 0, 0)); c.data.type = "ORTHO"; c.data.ortho_scale = 19.2; s = bpy.context.scene; s.render.engine = "CYCLES"; s.cycles.samples = 16; s.cycles.use_denoising = False; s.render.film_transparent = True; s.view_settings.view_transform = "Standard"
s.render.resolution_x, s.render.resolution_y = 1920, 1080; s.render.image_settings.file_format = "PNG"; s.render.image_settings.color_mode = "RGBA"; s.render.filepath = os.path.join(TMP, "hud.png"); bpy.ops.render.render(write_still=True)

# (Q23-6) The OpenEXR test files written by another program (Blender), the reader's oracle:
#   blender --background --factory-startup --python tools/make_exr_refs.py -- <out folder>
# A 37 x 23 picture (odd sides: ZIP's 16-line chunks end short) with known values (HDR above 1, negatives, an alpha
# ramp), saved with each codec Blender has that the reader reads (NONE, RLE, ZIPS, ZIP) in half and float, and PIZ (the
# reader must say it doesn't read it). tests/data/exr/ keeps them; the test recomputes the values with exr_ref() below
# (src/texture_settings_test.c: the same formula).
import sys, os, bpy

out = sys.argv[sys.argv.index("--") + 1] if "--" in sys.argv else "."
os.makedirs(out, exist_ok=True)
W, H = 37, 23

def exr_ref(x, y):  # (top line y = 0)
    r = x / (W - 1) * 4.0           # 0 .. 4 (HDR)
    g = y / (H - 1)                 # 0 .. 1
    b = ((x * 7 + y * 3) % 11) / 10.0 - 0.25  # -0.25 .. 0.75 (negatives)
    a = (x + y) / (W + H - 2)       # 0 .. 1
    return r, g, b, a

img = bpy.data.images.new("ref", W, H, alpha=True, float_buffer=True)
px = [0.0] * (W * H * 4)
for y in range(H):
    for x in range(W):
        row = H - 1 - y  # (Blender's pixels: bottom line first)
        px[(row * W + x) * 4:(row * W + x) * 4 + 4] = exr_ref(x, y)
img.pixels = px
scene = bpy.context.scene
s = scene.render.image_settings
s.file_format = 'OPEN_EXR'
s.color_mode = 'RGBA'
for codec in ('NONE', 'RLE', 'ZIPS', 'ZIP', 'PIZ'):
    for depth in ('16', '32'):
        if codec == 'PIZ' and depth == '32':
            continue
        s.exr_codec = codec
        s.color_depth = depth
        path = os.path.join(out, "ref_%s_%s.exr" % (codec.lower(), "half" if depth == '16' else "float"))
        img.save_render(path, scene=scene)
        print("wrote", path)

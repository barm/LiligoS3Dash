#!/bin/sh
# Compile and run the host frame renderer (no ESP-IDF needed), then
# convert the PPM frames to PNG and build a contact sheet with PIL.
# Output defaults to ../../frames (i.e. ~/workspace/s3dash-port/frames,
# outside the repo). Usage: tools/render_frames.sh [output-dir]
# Set S3DASH_BOARD=AMOLED_191 for the AMOLED layout (default: LONG).
set -e
cd "$(dirname "$0")/.."
OUT="${1:-$PWD/../frames}"
g++ -std=c++17 -Wall -Wextra -DS3DASH_HOST_TEST -DCONFIG_S3DASH_BOARD_${S3DASH_BOARD:-LONG}=1 \
    -Imain -Imain/views \
    tools/render_frames.cpp \
    main/sprite.cpp \
    main/gauges.cpp \
    main/dash_data.cpp \
    main/views/dash_view.cpp \
    main/views/connecting_view.cpp \
    -o /tmp/s3dash_render_frames_${S3DASH_BOARD:-LONG}
/tmp/s3dash_render_frames_${S3DASH_BOARD:-LONG} "$OUT"

python3 - "$OUT" <<'PYEOF'
import sys, os, glob
out = sys.argv[1]
try:
    from PIL import Image, ImageDraw
except ImportError:
    print("PIL not available: leaving PPM frames unconverted in", out)
    sys.exit(0)

ppms = sorted(glob.glob(os.path.join(out, "**", "*.ppm"), recursive=True))
for ppm in ppms:
    Image.open(ppm).save(ppm[:-4] + ".png")
    os.remove(ppm)
print(f"converted {len(ppms)} frames to PNG")

def pick(seg, frac):
    files = sorted(glob.glob(os.path.join(out, seg, "*.png")))
    if not files:
        return None
    return files[min(len(files) - 1, int(frac * len(files)))]

# ~12 representative frames: connecting + spread across the segments.
choices = [("connecting", os.path.join(out, "frame_connecting.png"))]
for seg, fracs in (("idle", (0.0, 0.5, 1.0)),
                   ("accel", (0.0, 0.33, 0.66, 1.0)),
                   ("corner", (0.0, 0.5, 1.0)),
                   ("cruise", (0.0, 1.0))):
    for frac in fracs:
        p = pick(seg, frac)
        if p:
            choices.append((f"{seg} {os.path.basename(p)[11:-4]}", p))

W, H = Image.open(choices[0][1]).size
TW, TH, LABEL, COLS = 320, 320 * H // W, 14, 4
rows = (len(choices) + COLS - 1) // COLS
sheet = Image.new("RGB", (COLS * TW, rows * (TH + LABEL)), (24, 24, 24))
draw = ImageDraw.Draw(sheet)
for i, (label, path) in enumerate(choices):
    img = Image.open(path).resize((TW, TH))
    x, y = (i % COLS) * TW, (i // COLS) * (TH + LABEL)
    sheet.paste(img, (x, y))
    draw.text((x + 4, y + TH + 2), label, fill=(230, 230, 230))
sheet.save(os.path.join(out, "contact_sheet.png"))
print(f"contact sheet: {len(choices)} frames -> {os.path.join(out, 'contact_sheet.png')}")
PYEOF

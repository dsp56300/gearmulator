#!/usr/bin/env python3
"""Writes the Xphorm pointer of the qDefault skin, see mqXphormMap.h.

    qDefault/xphorm_pointer_page0.png   90 frames: a green tick on the rim of the knob, where the sound blends to
    qDefault/qXphormPointer.rcss        its spritesheet

The frames follow the knob strips of the skin (encoder_ranged_*): 128 px, 16 columns, the pointer turning from -135 to
+135 degrees. Needs Pillow. Run from anywhere: python generate_xphorm_pointer.py
"""

import math
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter

SKIN = Path(__file__).resolve().parent / "qDefault"

FRAME = 128
COLUMNS = 16
FRAMES = 90
SWEEP = 135.0				# degrees either side of the top, as the knob strips
INNER, OUTER = 45.0, 57.0	# the tick's radii: outside the knob's own pointer, which ends at 43, and on the rim
WIDTH = 7.0
COLOUR = (70, 235, 105, 255)
OUTLINE = (0, 0, 0, 200)
SS = 4						# supersampling


def tick(angle, width, inner, outer):
	"""The corners of a bar from inner to outer radius, angle in degrees clockwise from the top."""
	a = math.radians(angle)
	ux, uy = math.sin(a), -math.cos(a)
	tx, ty = -uy, ux
	c = FRAME * SS / 2
	hw = width * SS / 2
	p0 = (c + ux * inner * SS, c + uy * inner * SS)
	p1 = (c + ux * outer * SS, c + uy * outer * SS)
	return [(p0[0] + tx * hw, p0[1] + ty * hw), (p1[0] + tx * hw, p1[1] + ty * hw),
			(p1[0] - tx * hw, p1[1] - ty * hw), (p0[0] - tx * hw, p0[1] - ty * hw)]


def frame(angle):
	big = FRAME * SS
	img = Image.new("RGBA", (big, big), (0, 0, 0, 0))

	glow = Image.new("L", (big, big), 0)
	ImageDraw.Draw(glow).polygon(tick(angle, WIDTH + 4, INNER - 2, OUTER + 2), fill=110)
	glow = glow.filter(ImageFilter.GaussianBlur(3 * SS))
	img.paste((COLOUR[0], COLOUR[1], COLOUR[2], 255), (0, 0), glow)

	d = ImageDraw.Draw(img)
	d.polygon(tick(angle, WIDTH + 2, INNER - 1, OUTER + 1), fill=OUTLINE)
	d.polygon(tick(angle, WIDTH, INNER, OUTER), fill=COLOUR)
	return img.resize((FRAME, FRAME), Image.LANCZOS)


def main():
	rows = (FRAMES + COLUMNS - 1) // COLUMNS
	sheet = Image.new("RGBA", (FRAME * COLUMNS, FRAME * rows), (0, 0, 0, 0))
	for i in range(FRAMES):
		angle = -SWEEP + i * 2 * SWEEP / (FRAMES - 1)
		sheet.paste(frame(angle), ((i % COLUMNS) * FRAME, (i // COLUMNS) * FRAME))
	sheet.save(SKIN / "xphorm_pointer_page0.png", optimize=True)

	lines = ["/* written by generate_xphorm_pointer.py, do not edit */", "", "@spritesheet xphorm_pointer_page0", "{",
			 "\tsrc: xphorm_pointer_page0.png;"]
	lines += [f"\txphorm_pointer_{i:03d}: {(i % COLUMNS) * FRAME}px {(i // COLUMNS) * FRAME}px {FRAME}px {FRAME}px;" for i in range(FRAMES)]
	lines += ["}", "", "knob.xphormPointer", "{", f"\tframes: {FRAMES};", "\tspriteprefix: xphorm_pointer_;", "}", ""]
	(SKIN / "qXphormPointer.rcss").write_text("\n".join(lines), encoding="utf-8", newline="\n")


if __name__ == "__main__":
	main()

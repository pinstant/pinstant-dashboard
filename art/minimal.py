"""Generate Minimal Dash's Store artwork from its four-card layout."""
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
from PIL import Image, ImageDraw
import make_media as ds

ds.OUT = str(Path(ds.APP) / "minimal/media")
ink = "#fbf8ff"
pink = "#ff8eb9"
dark = "#1a1126"


def shelf(im, cx, cy, width):
    d = ImageDraw.Draw(im)
    left = cx - width / 2
    for n, color in enumerate((pink, ink, "#bbabe0", "#796693")):
        x = left + width * n * .257
        y = cy - width * (.172 if n == 0 else .125)
        d.rounded_rectangle((x, y, x + .226 * width, y + .293 * width), width * .036, color)
    d.polygon([(left+width*u, cy+width*v) for u, v in ((.085, -.084), (.085, .037), (.164, -.023))], fill=dark)


def wordmark(im, label, x, y, size, color=ink):
    d = ImageDraw.Draw(im)
    font = ds.font(size)
    l,t,r,b = d.textbbox((0,0), label, font=font)
    d.text((x-(r+l)/2, y-(t+b)/2), label, font=font, fill=color)


def main():
    im = ds.dark_canvas(512, 512, 70, 400, 330)
    shelf(im, 256, 266, 352)
    ds.save(im.convert("RGB"), "icon.png")
    im = ds.dark_canvas(1920, 620, 1460, 300, 480)
    shelf(im, 1410, 325, 680)
    ds.save(im.convert("RGB"), "hero.png")
    im = Image.new("RGBA", (1280, 360))
    shelf(im, 159, 190, 288)
    wordmark(im, "Minimal Dash", 810, 182, 134)
    ds.save(im.crop(im.getbbox()), "logo.png")
    for name,w,h,width,weight in (("card",1280,720,565,97), ("cover",600,900,422,66)):
        im = ds.dark_canvas(w, h, w*.25, h*.85, h*.68)
        shelf(im, w/2, h*.41, width)
        wordmark(im, "Minimal Dash", w/2, h*.68, weight)
        ds.save(im.convert("RGB"), name + ".png")


if __name__ == "__main__":
    main()

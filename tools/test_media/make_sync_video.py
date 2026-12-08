#!/usr/bin/env python3
"""Builds a playback test video (dev only, needs ffmpeg with libx265 and Pillow).

Background: photos with a slow zoom/pan (Ken Burns), changing with different
transitions (fades, slides, wipes, hard cuts). Foreground: a big MM:SS.mmm
counter with the frame number, a white flash plus a 1 kHz beep at every full
second (A/V sync), and a square moving at constant speed (judder).

The default matches a GoPro Hero 12 recording: 3840x2160, 50 fps, HEVC
Main 10 at about 40 Mbit/s, AAC.

  python3 tools/test_media/make_sync_video.py PHOTO_DIR OUT.mp4 [--seconds 120] [--size 3840x2160] [--fps 50]
"""
import argparse
import os
import subprocess
import sys
import tempfile

from PIL import Image, ImageOps

TRANSITIONS = ["fade", "slideleft", "cut", "circleopen", "wipeup", "dissolve", "cut", "smoothright", "zoomin", "radial"]
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf"


def prepare(photos, out_dir, w, h):
    """Each photo: EXIF rotation applied, cropped to cover 120 % of the frame (room to zoom and pan)."""
    paths = []
    for i, p in enumerate(photos):
        img = ImageOps.exif_transpose(Image.open(p)).convert("RGB")
        img = ImageOps.fit(img, (int(w * 1.2) // 2 * 2, int(h * 1.2) // 2 * 2), Image.LANCZOS)
        path = os.path.join(out_dir, f"scene{i:02d}.jpg")
        img.save(path, quality=92)
        paths.append(path)
    return paths


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("photos")
    ap.add_argument("out")
    ap.add_argument("--seconds", type=float, default=120)
    ap.add_argument("--size", default="3840x2160")
    ap.add_argument("--fps", type=int, default=50)
    ap.add_argument("--scene", type=float, default=8.0, help="seconds per scene")
    ap.add_argument("--bitrate", default="40M")
    ap.add_argument("--preset", default="fast")
    a = ap.parse_args()
    w, h = (int(v) for v in a.size.split("x"))
    xf = 1.0  # transition length
    count = max(2, int((a.seconds - xf) // (a.scene - xf)) + 1)
    files = sorted(f for f in os.listdir(a.photos) if f.lower().endswith((".jpg", ".jpeg", ".png")))
    if not files:
        sys.exit("no photos in " + a.photos)
    step = max(1, len(files) // count)
    chosen = [os.path.join(a.photos, files[(i * step) % len(files)]) for i in range(count)]

    with tempfile.TemporaryDirectory() as tmp:
        scenes = prepare(chosen, tmp, w, h)
        args = ["ffmpeg", "-v", "error", "-stats", "-y"]
        for s in scenes:
            args += ["-loop", "1", "-framerate", str(a.fps), "-t", f"{a.scene:.3f}", "-i", s]
        args += ["-f", "lavfi", "-i",
                 f"aevalsrc=0.6*sin(2*PI*1000*t)*lt(mod(t\\,1)\\,0.06):s=48000:c=stereo:d={a.seconds}"]
        f = []
        for i in range(count):
            # zoom in or out over the scene, panning a little in alternating directions
            zin = i % 2 == 0
            z = f"(1+0.18*t/{a.scene})" if zin else f"(1.18-0.18*t/{a.scene})"
            dx = "1" if i % 3 else "-1"
            f.append(f"[{i}:v]scale=w='trunc({w}*1.02*{z}/2)*2':h=-2:eval=frame:flags=bicubic,"
                     f"crop={w}:{h}:x='(iw-{w})/2+{dx}*(iw-{w})/3*(t/{a.scene}-0.5)':y='(ih-{h})/2',"
                     f"setsar=1,fps={a.fps},format=yuv420p10le[s{i}]")
        last = "s0"
        offset = a.scene - xf
        for i in range(1, count):
            kind = TRANSITIONS[(i - 1) % len(TRANSITIONS)]
            dur = 1.0 / a.fps if kind == "cut" else xf
            kind = "fade" if kind == "cut" else kind
            f.append(f"[{last}][s{i}]xfade=transition={kind}:duration={dur:.4f}:offset={offset:.4f}[x{i}]")
            last = f"x{i}"
            offset += a.scene - xf
        size = h // 9
        box = size // 2
        f.append(
            f"[{last}]trim=duration={a.seconds},setpts=PTS-STARTPTS,"
            # the counter and the frame number on a dark box
            f"drawtext=fontfile={FONT}:fontsize={size}:fontcolor=white:box=1:boxcolor=black@0.55:boxborderw={size // 5}:"
            f"x=(w-text_w)/2:y=h*0.62:text='%{{eif\\:trunc(t/60)\\:d\\:2}}\\:%{{eif\\:mod(trunc(t)\\,60)\\:d\\:2}}.%{{eif\\:mod(trunc(t*1000)\\,1000)\\:d\\:3}}',"
            f"drawtext=fontfile={FONT}:fontsize={size // 3}:fontcolor=white:box=1:boxcolor=black@0.55:boxborderw={size // 12}:"
            f"x=(w-text_w)/2:y=h*0.62+{int(size * 1.45)}:text='frame %{{frame_num}}  {a.fps} fps':start_number=0,"
            # the sync flash at every full second (2 frames, with the beep)
            f"drawbox=x=iw*0.04:y=ih*0.06:w={box * 3}:h={box * 3}:color=white:t=fill:enable='lt(mod(t\\,1)\\,{2.0 / a.fps - 1e-4})',"
            f"drawbox=x=iw*0.04:y=ih*0.06:w={box * 3}:h={box * 3}:color=white@0.9:t=6,"
            # a square crossing the picture in 4 s at constant speed (in drawbox, w/h are the box: iw/ih the picture)
            f"drawbox=x='mod(t\\,4)/4*(iw-{box})':y=ih*0.92:w={box}:h={box // 2}:color=0xFFB02E:t=fill[v]")
        args += ["-filter_complex", ";".join(f), "-map", "[v]", "-map", f"{count}:a",
                 "-c:v", "libx265", "-preset", a.preset, "-b:v", a.bitrate, "-maxrate", a.bitrate, "-bufsize", "80M",
                 "-pix_fmt", "yuv420p10le", "-profile:v", "main10", "-x265-params", f"keyint={a.fps}:log-level=error",
                 "-tag:v", "hvc1", "-r", str(a.fps), "-c:a", "aac", "-b:a", "192k", "-t", str(a.seconds),
                 "-movflags", "+faststart", a.out]
        subprocess.run(args, check=True)
    print("written", a.out)


if __name__ == "__main__":
    main()

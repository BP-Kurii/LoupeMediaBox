#!/usr/bin/env python3
"""Generates the video fixtures in tests/data/video with the ffmpeg command
line (dev only). Every frame N shows its number in binary: six vertical
stripes, 10 px wide, stripe k white when bit k of N is set (robust against
codec and color conversion errors).
Run: python3 tests/data/generate_video_fixtures.py
"""
import os
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "video")
BITS = "255*mod(trunc(N/pow(2,trunc(X/10))),2)"
SRC = f"nullsrc=s=64x48:r=25:d=2,geq=lum='{BITS}':cb=128:cr=128"  # 50 frames, 2 s


def run(*args):
    subprocess.run(["ffmpeg", "-v", "error", "-y", *args], check=True)


def noisy(path, w=64, h=48, frames=15, sigma=10.0):
    import random
    rng = random.Random(1234)
    raw = bytearray()
    for _ in range(frames):
        for y in range(h):
            for x in range(w):
                v = 60 + 2 * x + y + (40 if (x // 8 + y // 8) % 2 else 0)
                raw.append(max(0, min(255, round(v + rng.gauss(0, sigma)))))
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "gray", "-s", f"{w}x{h}", "-r", "25", "-i", "-",
                    "-c:v", "libx264", "-qp", "6", "-g", "15", "-pix_fmt", "yuv420p", path], input=bytes(raw), check=True)


def deep10(path, w=128, h=32, frames=10):
    """A dark 10-bit gray ramp (codes 64 + x): 128 steps that 8 bits keep as about 32;
    HEVC 10-bit lossless like a GoPro's."""
    raw = bytearray()
    for _ in range(frames):
        for y in range(h):
            for x in range(w):
                raw += (64 + x).to_bytes(2, "little")
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "gray10le", "-s", f"{w}x{h}", "-r", "25", "-i", "-",
                    "-c:v", "libx265", "-x265-params", "lossless=1:log-level=error", "-pix_fmt", "yuv420p10le", "-tag:v", "hvc1", path],
                   input=bytes(raw), check=True)


def big_smooth(path):
    """2002x1126 (no multiple of 16): smooth colors, 12 frames; reduced decoding (the conversion
    scales in bands) must match the full frame halved"""
    src = ("nullsrc=s=2002x1126:r=25:d=0.48,geq=lum='128+90*sin(X/70+N)*cos(Y/50)':"
           "cb='128+60*sin(Y/90)':cr='128+60*cos(X/110)'")
    run("-f", "lavfi", "-i", src, "-c:v", "libx264", "-crf", "16", "-g", "12", "-pix_fmt", "yuv420p", path)


def main():
    os.makedirs(OUT, exist_ok=True)
    # keyframe every 12 frames, so seeking has to decode up to the target
    run("-f", "lavfi", "-i", SRC, "-c:v", "libx264", "-qp", "4", "-g", "12", "-pix_fmt", "yuv420p", os.path.join(OUT, "frames_h264.mp4"))
    # 72 px wide: swscale's fast BGRA path writes past the end of the last row
    run("-f", "lavfi", "-i", SRC.replace("s=64x48", "s=72x48"), "-c:v", "libx264", "-qp", "4", "-g", "12", "-pix_fmt", "yuv420p",
        os.path.join(OUT, "frames_w72.mp4"))
    run("-f", "lavfi", "-i", SRC, "-c:v", "libvpx-vp9", "-lossless", "1", "-g", "12", os.path.join(OUT, "frames_vp9.webm"))
    run("-f", "lavfi", "-i", SRC, "-c:v", "mpeg4", "-q:v", "2", "-g", "12", os.path.join(OUT, "frames_mpeg4.avi"))
    # variable frame rate: frames 0-9 last 40 ms, 10-19 100 ms, 20-29 20 ms (1.6 s, the average rate
    # is no frame grid). Frame N starts at vfr_time(N) in tests/test_vfr.cpp
    vfr = "settb=1/1000,setpts='if(lt(N,10),N*40,if(lt(N,20),400+(N-10)*100,1400+(N-20)*20))/1000/TB'"
    run("-f", "lavfi", "-i", SRC.replace("d=2", "d=1.2"), "-vf", vfr, "-fps_mode", "vfr", "-enc_time_base", "1/1000", "-c:v", "libx264", "-qp", "4", "-g", "12",
        "-pix_fmt", "yuv420p", "-video_track_timescale", "1000", os.path.join(OUT, "frames_vfr.mp4"))
    run("-f", "lavfi", "-i", SRC.replace("d=2", "d=1.2"), "-vf", vfr, "-fps_mode", "vfr", "-enc_time_base", "1/1000", "-c:v", "libvpx-vp9", "-lossless", "1",
        "-g", "12", os.path.join(OUT, "frames_vfr.webm"))
    # a still scene with fresh noise in every frame (sigma 10): the enhanced still frame
    # (tests/test_still_frame.cpp) must come closer to the clean picture
    # 60 + 2x + y + 40 on every other 8x8 square, gray
    noisy(os.path.join(OUT, "noisy_static.mp4"))
    deep10(os.path.join(OUT, "deep_10bit.mp4"))
    big_smooth(os.path.join(OUT, "big_smooth.mp4"))
    # audio only: 1.5 s sine
    run("-f", "lavfi", "-i", "sine=frequency=440:duration=1.5", "-c:a", "libvorbis", os.path.join(OUT, "tone.ogg"))
    # two tones: 0.75 s 440 Hz, then 0.75 s 1760 Hz (tests tell the position by the frequency)
    run("-f", "lavfi", "-i", "sine=frequency=440:duration=0.75", "-f", "lavfi", "-i", "sine=frequency=1760:duration=0.75",
        "-filter_complex", "[0:a][1:a]concat=n=2:v=0:a=1", "-c:a", "libvorbis", os.path.join(OUT, "tones.ogg"))
    # video with sound (660 Hz)
    run("-f", "lavfi", "-i", SRC, "-f", "lavfi", "-i", "sine=frequency=660:duration=2", "-c:v", "libx264", "-qp", "4", "-g", "12",
        "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest", os.path.join(OUT, "av_h264_aac.mp4"))
    print("video fixtures written to", OUT)


if __name__ == "__main__":
    main()

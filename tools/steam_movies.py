#!/usr/bin/env python3
"""The Steam version's movies at the Vita's resolution (960x544), sound and all.

    steam_movies.py <the game's folder in Steam> <out folder>

Copy the result, <name>.mp4, to ux0:data/ct/mods/cutscenes/. Needs ffmpeg. The Steam files are MP4s with each byte XORed
with 0xFF - its place % 256. m1_ds and enosp2_ds have none there: the ROM's play.
"""
import os, subprocess, sys, tempfile

MOVIES = {"op_ds": ["001"], "m2_ds": ["002"], "m3_ds": ["003"], "m4_ds": ["004"], "m5_ds": ["005"], "m6_ds": ["006"],
          "m7_ds": ["007-en", "007"], "enosp1_ds": ["008"]}
MASK = bytes(0xFF - i for i in range(256)) * 4096  # 1 MB


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    steam, out = sys.argv[1:]
    os.makedirs(out, exist_ok=True)
    done = 0
    for name, files in MOVIES.items():
        source = next((p for p in (os.path.join(steam, f + ".dat") for f in files) if os.path.isfile(p)), None)
        if not source:
            print(f"{name}: no {files[-1]}.dat")
            continue
        print(f"{name}: {os.path.basename(source)}", flush=True)
        with tempfile.TemporaryDirectory(dir=out) as tmp:
            plain, half = os.path.join(tmp, "plain.mp4"), os.path.join(tmp, "small.mp4")
            with open(source, "rb") as f, open(plain, "wb") as g:
                while block := f.read(len(MASK)):
                    n = len(block)
                    g.write((int.from_bytes(block, "little") ^ int.from_bytes(MASK[:n], "little")).to_bytes(n, "little"))
            subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", plain, "-map", "0:v:0", "-map", "0:a:0?", "-vf",
                            "scale=960:544:force_original_aspect_ratio=decrease:force_divisible_by=2:flags=lanczos:out_color_matrix=bt709:out_range=tv,"
                            "pad=960:544:-1:-1,setsar=1,format=yuv420p",
                            "-c:v", "libx264", "-preset", "slow", "-tune", "animation", "-crf", "17", "-maxrate", "6M", "-bufsize", "6M",
                            "-profile:v", "high", "-level", "3.1", "-bf", "2", "-refs", "3", "-colorspace", "bt709", "-color_primaries", "bt709",
                            "-color_trc", "bt709", "-c:a", "aac", "-b:a", "256k", "-ar", "48000", "-ac", "2", "-movflags", "+faststart", half], check=True)
            os.replace(half, os.path.join(out, name + ".mp4"))
        done += 1
    print(f"{done} movies in {out}")


if __name__ == "__main__":
    main()

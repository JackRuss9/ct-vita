#!/usr/bin/env python3
"""The game's movies, from your own ROM, at the Vita's resolution (960x544), with their original sound.

    hd_movies.py <extracted movie folder> <Egg of Time built for PC> <out folder> [name ...]

The movie folder is `extract/files/movie` of the build. The result, <name>.mp4, goes to ux0:data/ct/mods/cutscenes/.

Picture: decoded by ffmpeg (Mobiclip; its colours are YCoCg, which ffmpeg does not say), enlarged four times by
Real-ESRGAN's animevideov3 (https://github.com/xinntao/Real-ESRGAN, BSD licence: realesr-animevideov3.pth beside this
script, from its release v0.2.5.0) and brought down to 960x544. The picture inside the DS's black bars is 256x142: a 16:9 one.
Sound: ffmpeg does not know its codec, so the game itself plays each movie on the PC and the runtime writes the samples its
decoder leaves (EGG_MOVIE_PCM). Three times: a busy PC may read some before they are written, and two of three agree.
Needs: ffmpeg with x264 and Python's numpy, opencv and torch. On two cores without a GPU, about an hour for all ten.
"""
import os, subprocess, sys
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
LUMA, FRAME = 256 * 192, 256 * 192 * 3 // 2


def model():
    import torch
    from torch import nn
    layers = [nn.Conv2d(3, 64, 3, 1, 1), nn.PReLU(64)]
    for _ in range(16):
        layers += [nn.Conv2d(64, 64, 3, 1, 1), nn.PReLU(64)]
    net = nn.Module()
    net.body = nn.ModuleList(layers + [nn.Conv2d(64, 48, 3, 1, 1)])
    data = torch.load(os.path.join(HERE, "realesr-animevideov3.pth"), map_location="cpu", weights_only=True)
    net.load_state_dict(data["params"])
    net.eval()

    def enlarge(rgb):
        with torch.inference_mode():
            x = y = torch.from_numpy(rgb).permute(2, 0, 1)[None]
            for layer in net.body:
                y = layer(y)
            y = nn.functional.pixel_shuffle(y, 4) + nn.functional.interpolate(x, scale_factor=4, mode="nearest")
            return (y[0].clamp(0, 1) * 255).round().byte().permute(1, 2, 0).numpy()
    return enlarge


def picture(movie, out, enlarge):
    import cv2
    src = subprocess.Popen(["ffmpeg", "-v", "quiet", "-i", movie, "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-"], stdout=subprocess.PIPE)
    enc = subprocess.Popen(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", "960x544", "-r", "15", "-i", "-",
                            "-vf", "scale=out_color_matrix=bt709:out_range=tv,format=yuv420p", "-c:v", "libx264", "-tune", "animation", "-crf", "17",
                            "-maxrate", "6M", "-bufsize", "6M", "-profile:v", "high", "-level", "3.1", "-g", "30", "-bf", "2", "-refs", "3",
                            "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709", "-color_range", "tv", out], stdin=subprocess.PIPE)
    last = big = None
    while len(b := src.stdout.read(FRAME)) == FRAME:
        if b != last:
            last, f = b, np.frombuffer(b, np.uint8)
            chroma = lambda a: cv2.resize(a.reshape(96, 128).astype(np.float32) - 128, (256, 192), interpolation=cv2.INTER_LINEAR)
            y, g, o = f[:LUMA].reshape(192, 256).astype(np.float32), chroma(f[LUMA:LUMA * 5 // 4]), chroma(f[LUMA * 5 // 4:])
            rgb = np.stack([y + o - g, y + g, y - o - g], 2)[24:166].clip(0, 255) / 255
            big = enlarge(np.pad(rgb, ((4, 4), (4, 4), (0, 0)), "edge"))[16:-16, 16:-16]
            big = cv2.resize(big, (960, 544), interpolation=cv2.INTER_AREA)
        enc.stdin.write(big.tobytes())
    enc.stdin.close()
    if enc.wait():
        sys.exit("ffmpeg could not write " + out)


def record(game, name, pcm):
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", EGG_PACED="1", EGG_MOVIE=name, EGG_MOVIE_PCM=pcm)
    subprocess.run([game], cwd=os.path.dirname(os.path.abspath(game)), env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=400)


def sound(pcm, wav_raw):
    """pcm: the three recordings' names. Each sample as two of them have it; the longest one's end."""
    sides = []
    for side in "01":
        takes = sorted((np.fromfile(f"{p}.{side}", "<i2") for p in pcm), key=len)
        a, b, c = takes
        n, m = len(a), len(b)
        out = c.copy()
        same = a == b[:n]
        out[:n][same] = a[same]
        odd = int(((a != b[:n]) & (a != c[:n]) & (b[:n] != c[:n])).sum())
        print(f"  {os.path.basename(pcm[0])} side {side}: {len(c) / 32000:.2f} s; samples that differ: {int((a != b[:n]).sum())}, "
              f"{int((a != c[:n]).sum())}, {int((b != c[:m]).sum())}; no two alike: {odd}")
        sides.append(out)
    n = min(map(len, sides))
    np.stack([s[:n] for s in sides], 1).tofile(wav_raw)


def join(video, raw, out):
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", video, "-f", "s16le", "-ar", "32000", "-ac", "2", "-i", raw, "-c:v", "copy",
                    "-af", "aresample=48000:filter_size=64", "-c:a", "aac", "-b:a", "256k", "-movflags", "+faststart", out], check=True)


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    movies, game, out = sys.argv[1:4]
    names = sys.argv[4:] or sorted(f[:-5] for f in os.listdir(movies) if f.endswith(".mods"))
    work = os.path.join(out, "work")
    os.makedirs(work, exist_ok=True)
    enlarge = None
    for name in names:
        print(name, flush=True)
        video, pcm = os.path.join(work, name + ".mp4"), [os.path.join(os.path.abspath(work), f"{name}.{k}") for k in "123"]
        if not os.path.exists(video):
            enlarge = enlarge or model()
            picture(os.path.join(movies, name + ".mods"), video + ".part.mp4", enlarge)
            os.rename(video + ".part.mp4", video)
        for p in pcm:
            if not os.path.exists(p + ".1"):
                record(game, name, p)
        sound(pcm, os.path.join(work, name + ".raw"))
        join(video, os.path.join(work, name + ".raw"), os.path.join(out, name + ".mp4"))


if __name__ == "__main__":
    main()

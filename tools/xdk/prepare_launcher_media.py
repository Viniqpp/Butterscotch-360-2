# Converts the launcher's personal media (launcher-media/, git-ignored) into what the
# console reads, inside a packaged launcher folder:
#   intro.mp4 / .mov / ...     -> intro/NNNN.jpg frames + intro.wav + intro.txt (startup video)
#   loading.avif / .png / .jpg -> loading.png (1280x720, the loading screen image)
#   <game>_keyart.gif          -> covers/<game>_anim.png frame sheet + .txt (loops while selected)
#   <game>_icon.png            -> covers/<game>_icon.png (drawn inside the game's tile)
# Usage: python tools/xdk/prepare_launcher_media.py <launcher-media dir> <dist launcher dir>
import glob, os, shutil, subprocess, sys
from PIL import Image, ImageSequence


def cover_fit(img, w, h):
    s = max(w / img.width, h / img.height)
    img = img.resize((max(w, round(img.width * s)), max(h, round(img.height * s))), Image.LANCZOS)
    x, y = (img.width - w) // 2, (img.height - h) // 2
    return img.crop((x, y, x + w, y + h))


def main(src, out):
    os.makedirs(os.path.join(out, "covers"), exist_ok=True)

    for path in glob.glob(os.path.join(src, "intro.*")):
        frames = os.path.join(out, "intro")
        shutil.rmtree(frames, ignore_errors=True)
        os.makedirs(frames)
        # 640x360 JPEG frames (decoded per frame on the console) and 16-bit PCM audio.
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", path, "-vf", "scale=640:360", "-q:v", "3",
                        os.path.join(frames, "%04d.jpg")], check=True)
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", path, "-vn", "-ac", "2", "-ar", "44100",
                        "-c:a", "pcm_s16le", os.path.join(out, "intro.wav")], check=False)
        rate = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                               "stream=r_frame_rate", "-of", "csv=p=0", path], capture_output=True, text=True).stdout.strip()
        num, den = (rate.split("/") + ["1"])[:2]
        count = len(glob.glob(os.path.join(frames, "*.jpg")))
        open(os.path.join(out, "intro.txt"), "w").write("%d %.4f\n" % (count, float(num) / float(den)))
        print("intro: %d frames at %s fps" % (count, rate))
        break

    for path in glob.glob(os.path.join(src, "loading.*")):
        cover_fit(Image.open(path).convert("RGB"), 1280, 720).save(os.path.join(out, "loading.png"))
        print("loading image from", os.path.basename(path))
        break

    for path in glob.glob(os.path.join(src, "*_keyart.gif")):
        key = os.path.basename(path)[:-len("_keyart.gif")]
        gif = Image.open(path)
        frames = [f.convert("RGBA").resize((gif.width // 2, gif.height // 2), Image.LANCZOS)
                  for f in ImageSequence.Iterator(gif)]
        w, h = frames[0].size
        sheet = Image.new("RGBA", (w, h * len(frames)))
        for i, f in enumerate(frames):
            sheet.paste(f, (0, h * i))
        sheet.save(os.path.join(out, "covers", key + "_anim.png"))
        ms = gif.info.get("duration", 100) or 100
        open(os.path.join(out, "covers", key + "_anim.txt"), "w").write("%d %d %d %d\n" % (len(frames), w, h, ms))
        print("%s: %d animation frames %dx%d, %d ms" % (key, len(frames), w, h, ms))

    for path in glob.glob(os.path.join(src, "*_icon.png")):
        shutil.copy(path, os.path.join(out, "covers", os.path.basename(path)))
        print("icon", os.path.basename(path))


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])

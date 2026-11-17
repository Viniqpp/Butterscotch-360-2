# Pulls launcher assets out of the player's own Deltarune Chapter 1 data.win at packaging
# time (nothing copyrighted is stored in the repo):
#   launcher/depth.txt  where IMAGE_DEPTH (the survey-program background) sits in its
#                       texture page; the console decodes that page once and caches it
#   launcher/sfx/*.ogg|wav  menu sounds (move / select / back)
# Usage: python tools/xdk/extract_launcher_assets.py <chapter1 data.win> <dist launcher dir>
import os, struct, sys

SOUNDS = {"move": "snd_menumove", "select": "snd_select", "back": "snd_smallswing"}


def main(win_path, out_dir):
    d = open(win_path, "rb").read()
    chunks, i = {}, 8
    while i < len(d):
        chunks[d[i:i + 4].decode()] = (i + 8, struct.unpack_from("<I", d, i + 4)[0])
        i += 8 + chunks[d[i:i + 4].decode()][1]
    u32 = lambda p: struct.unpack_from("<I", d, p)[0]
    i32 = lambda p: struct.unpack_from("<i", d, p)[0]
    cstr = lambda p: d[p:d.index(b"\0", p)].decode("utf8", "replace")
    table = lambda name: (lambda o: [u32(o + 4 + 4 * k) for k in range(u32(o))])(chunks[name][0])

    os.makedirs(os.path.join(out_dir, "sfx"), exist_ok=True)

    # IMAGE_DEPTH: sprite -> first frame's texture page item -> page blob.
    for p in table("SPRT"):
        if cstr(u32(p)) != "IMAGE_DEPTH":
            continue
        q = p + 56
        if i32(q) == -1:  # GMS2 "special" sprite header
            version, kind = u32(q + 4), u32(q + 8)
            q += 12
            if kind == 0:
                q += 8
                if version >= 2: q += 4
                if version >= 3: q += 4
        count, tpag = u32(q), u32(q + 4)
        assert count >= 1
        sx, sy, sw, sh, tx, ty, tw, th, bw, bh, page = struct.unpack_from("<11H", d, tpag)
        pages = table("TXTR")
        blob = u32(pages[page] + 24)
        ends = sorted(u32(e + 24) for e in pages) + [chunks["TXTR"][0] + chunks["TXTR"][1]]
        size = min(e for e in ends if e > blob) - blob
        with open(os.path.join(out_dir, "depth.txt"), "w") as f:
            f.write("%d %d %d %d %d %d %d %d %d\n" % (blob, size, sx, sy, sw, sh, tx, ty, bw))
        print("IMAGE_DEPTH: page %d, %dx%d at %d,%d" % (page, sw, sh, sx, sy))
        break
    else:
        print("IMAGE_DEPTH not found")

    # Menu sounds embedded in data.win (audio group 0).
    audio = table("AUDO")
    by_name = {}
    for p in table("SOND"):
        by_name[cstr(u32(p))] = p
    for key, name in SOUNDS.items():
        p = by_name.get(name)
        if not p:
            print("sound %s not found" % name)
            continue
        group, audio_id = i32(p + 28), i32(p + 32)
        src, entries = d, audio
        if group != 0:  # audio groups live in audiogroupN.dat next to data.win (same FORM layout)
            path = os.path.join(os.path.dirname(win_path), "audiogroup%d.dat" % group)
            if not os.path.exists(path):
                print("sound %s: %s missing" % (name, os.path.basename(path)))
                continue
            src = open(path, "rb").read()
            o = src.index(b"AUDO") + 8
            entries = [struct.unpack_from("<I", src, o + 4 + 4 * k)[0] for k in range(struct.unpack_from("<I", src, o)[0])]
        if not 0 <= audio_id < len(entries):
            print("sound %s: bad audio id" % name)
            continue
        a = entries[audio_id]
        data = src[a + 4:a + 4 + struct.unpack_from("<I", src, a)[0]]
        ext = "wav" if data[:4] == b"RIFF" else "ogg"
        with open(os.path.join(out_dir, "sfx", key + "." + ext), "wb") as f:
            f.write(data)
        print("sound %s -> sfx/%s.%s (%d bytes)" % (name, key, ext, len(data)))


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])

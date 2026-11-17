# Downloads the official Steam store art for Deltarune and Undertale into a launcher folder
# (covers for the tiles, and the loading screen's sliding background). The art belongs to
# its owners: it is fetched onto the player's own machine, never stored in the repo.
# Usage: python tools/xdk/fetch_steam_art.py <dist launcher dir>
import io, os, sys, urllib.request
from PIL import Image

GAMES = {"deltarune": 1671210, "undertale": 391540}
CDN = "https://shared.akamai.steamstatic.com/store_item_assets/steam/apps/%d/%s"


def fetch(appid, name):
    req = urllib.request.Request(CDN % (appid, name), headers={"User-Agent": "Mozilla/5.0"})
    with urllib.request.urlopen(req, timeout=30) as r:
        return Image.open(io.BytesIO(r.read())).convert("RGBA")


def main(out_dir):
    covers = os.path.join(out_dir, "covers")
    os.makedirs(covers, exist_ok=True)
    for key, appid in GAMES.items():
        try:
            # library_hero is the wide key art (3840x1240): good for a sliding background.
            img = fetch(appid, "library_hero.jpg")
        except Exception:
            img = fetch(appid, "header.jpg")
        img.thumbnail((1024, 1024)) # keep console memory and load time small
        img.save(os.path.join(covers, key + ".png"))
        print("%s: %dx%d" % (key, img.width, img.height))


if __name__ == "__main__":
    main(sys.argv[1])

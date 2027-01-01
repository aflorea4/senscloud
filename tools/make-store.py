#!/usr/bin/env python3
"""Writes spappstore.json, the list from which Homebrew (SPAppstore) offers this app, for a finished VBF.

    .venv/bin/python tools/make-store.py build/car/Senscloud_v0.1.0.vbf https://example.org/Senscloud_v0.1.0.vbf
        [--author NAME] [--ihu 3.0 --ihu 3.2] [--discoverable] [--out FILE]

The address is where that very file can be downloaded; put it there first. Size, checksum, ID and version are taken from the file, never
typed in. Nothing is sent anywhere: publish the list yourself. Without --ihu every unit may install it. Without --discoverable Homebrew's
Discover page leaves the list out, and people add it by its address."""
import argparse
import hashlib
import importlib.util
import json
import os
import re
import sys
from urllib.parse import urlsplit

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(HERE, "ihu"))
import manifest  # noqa: E402

SUMMARY = "Your own Nextcloud in the car: music, photos, videos, PDFs, files and calendar. Goes on where you stopped, and saves folders to USB. Unofficial, and tried in one car so far."      # Homebrew cuts it at 199 bytes


def in_vbf(path):                                        # the ManifestFile.ini in it; the file's checksums are checked on the way
    spec = importlib.util.spec_from_file_location("deploy_vbf", os.path.join(HERE, "tools", "deploy-vbf.py"))
    vbf = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(vbf)
    _, _, modules, payload = vbf.check(open(path, "rb").read())
    names = [f[0] for m in modules for f in m["files"]]
    text, = [d for n, d in zip(names, payload) if n.lower().endswith("\\app\\manifestfile.ini")]
    text = text.decode("utf-16")
    return lambda key: re.search(r'^%s\s*=\s*"?([^"\r\n]*)' % key, text, re.M).group(1).strip()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("vbf"); ap.add_argument("url")
    ap.add_argument("--author"); ap.add_argument("--ihu", action="append", choices=["3.0", "3.1", "3.2"])
    ap.add_argument("--discoverable", action="store_true"); ap.add_argument("--out", default=os.path.join(HERE, "spappstore.json"))
    o = ap.parse_args()
    at = urlsplit(o.url)
    if at.scheme != "https" or not at.netloc: sys.exit("Homebrew only loads from https:// addresses")
    if not os.path.isfile(o.vbf): sys.exit("there is no file " + o.vbf)
    conf, got = manifest.read_conf(os.path.join(HERE, "app.conf")), in_vbf(o.vbf)
    for key, want in (("PackageID", "0x%08X" % int(conf["PackageID"], 0)), ("ApplicationVersion", conf["Version"]), ("BuildVersion", "v" + conf["VersionName"])):
        if got(key) != want: sys.exit("%s is %s in the file and %s in app.conf: build it again" % (key, got(key), want))
    data = open(o.vbf, "rb").read()
    app = {"id": got("PackageID"), "name": got("ApplicationName"), "version": conf["VersionName"], "versionCode": int(conf["Version"]), "summary": SUMMARY}
    if o.author: app["author"] = o.author
    app.update(url=o.url, size=len(data), sha256=hashlib.sha256(data).hexdigest())
    for key, file in (("page", "docs/homebrew.md"), ("changes", "CHANGELOG.md")):      # what Homebrew shows when the app is tapped; from the top of the repository
        if os.path.isfile(os.path.join(HERE, file)): app[key] = file
    if o.ihu: app["ihu"] = sorted(set(o.ihu))
    with open(o.out, "w", encoding="utf-8") as f:
        json.dump({"format": 1, "name": conf["ApplicationName"], "discoverable": o.discoverable, "apps": [app]}, f, indent=2, ensure_ascii=False)
        f.write("\n")
    print("wrote %s: %s %s, %d bytes" % (o.out, app["name"], app["version"], app["size"]))


if __name__ == "__main__":
    main()

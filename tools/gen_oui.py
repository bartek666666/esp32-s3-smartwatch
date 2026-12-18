#!/usr/bin/env python3
"""
Builds oui.txt for the watch (copy it to the root of the SD card, e.g. via the DYSK USB mode).
Source: IEEE MA-L registry (https://standards-oui.ieee.org/oui/oui.csv).
Format: sorted lines of exactly LINE bytes: "AABBCC Vendor name padded with spaces\\n"
(fixed width = binary search with fseek on the watch, no index needed).
    python3 tools/gen_oui.py [out.txt]
"""
import csv, io, re, sys, unicodedata, urllib.request

URL = "https://standards-oui.ieee.org/oui/oui.csv"
NAME = 40
LINE = 6 + 1 + NAME + 1

SUFFIX = re.compile(r"[,.\s]+(co\.?,?\s*ltd\.?|corporation|corp\.?|inc\.?|incorporated|limited|ltd\.?|"
                    r"gmbh|s\.?a\.?|ag|llc|b\.?v\.?|s\.?r\.?l\.?|oy|ab|technology|technologies|electronics)$", re.I)


def clean(name):
    name = unicodedata.normalize("NFKD", name).encode("ascii", "ignore").decode()
    name = " ".join(name.split())
    for _ in range(3):                      # "Foo Technology Co., Ltd." -> "Foo"
        short = SUFFIX.sub("", name).strip(" ,.")
        if not short or short == name:
            break
        name = short
    return name[:NAME]


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "oui.txt"
    req = urllib.request.Request(URL, headers={"User-Agent": "curl/8.10"})
    data = urllib.request.urlopen(req, timeout=60).read().decode("utf-8", "replace")
    rows = {}
    for r in csv.DictReader(io.StringIO(data)):
        oui = r["Assignment"].strip().upper()
        if re.fullmatch(r"[0-9A-F]{6}", oui):
            rows[oui] = clean(r["Organization Name"]) or "?"
    with open(out, "w", newline="\n") as f:
        for oui in sorted(rows):
            f.write(f"{oui} {rows[oui]:<{NAME}}\n")
    print(f"{out}: {len(rows)} wpisów, {len(rows) * LINE // 1024} KB")


if __name__ == "__main__":
    main()

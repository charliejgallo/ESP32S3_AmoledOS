#!/usr/bin/env python3
"""Habitos: invent a few months of history, for the simulator and the pictures.

    python3 apps/habitos/tools/hb_seed.py sim/sim_fs/data [days]

Writes habitos.txt (the four examples) and habitos-reloj.txt / habitos-web.txt
with records for the last <days> days (90 by default), today left half done.
It overwrites those three files: never point it at a real card.
"""
import datetime
import os
import random
import sys

folder = sys.argv[1] if len(sys.argv) > 1 else "sim/sim_fs/data"
days = int(sys.argv[2]) if len(sys.argv) > 2 else 90
rnd = random.Random(7)
today = datetime.date.today()

defs = """# Habitos for AmoledOS, written by the portal page /habitos.
# id|type|name|unit|goal|step|colour, type = si, cuenta, valor or animo
caminar|si|Caminar||||0
agua|cuenta|Agua|vasos|8|1|1
peso|valor|Peso|kg|72|0.1|2
animo|animo|Ánimo|||1|6
leer|si|Leer 20 minutos|||1|3
"""

watch, web = [], []
weight = 76.0
for k in range(days, -1, -1):
    d = today - datetime.timedelta(days=k)
    ds = d.isoformat()
    st = d.strftime("%Y%m%d")
    def rec(lst, hid, val, hh):
        lst.append(f"{ds} {hid} {val} {st}{hh:02d}{rnd.randint(0, 59):02d}{rnd.randint(0, 59):02d}")
    if k > 0:
        if rnd.random() < (0.93 if k < 12 else 0.75):
            rec(watch, "caminar", 1, 19)
        rec(watch, "agua", rnd.choice([5, 6, 7, 8, 8, 8, 9, 10]), 21)
        if rnd.random() < 0.8:
            weight += rnd.uniform(-0.35, 0.25)
            rec(watch if rnd.random() < 0.7 else web, "peso", f"{weight:.1f}", 7)
        if rnd.random() < 0.85:
            rec(watch, "animo", rnd.choice([2, 3, 3, 4, 4, 4, 5, 5]), 22)
        if rnd.random() < 0.6:
            rec(web, "leer", 1, 23)
    else:
        rec(watch, "agua", 3, 12)
        rec(watch, "peso", f"{weight - 0.2:.1f}", 7)

for name, body in (("habitos.txt", defs),
                   ("habitos-reloj.txt", "\n".join(watch) + "\n"),
                   ("habitos-web.txt", "\n".join(web) + "\n")):
    path = os.path.join(folder, name)
    if os.path.islink(path):
        os.unlink(path)
    with open(path, "w", encoding="utf-8") as f:
        f.write(body)
print(f"{len(watch)} + {len(web)} records in {folder}")

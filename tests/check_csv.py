import csv
import re
import subprocess
import sys
from decimal import Decimal


def read(arg):
    text = subprocess.check_output([sys.argv[1], arg], text=True).splitlines()
    assert "UNCALIBRATED" in text[0] and "speed=FS interval_ms=1" in text[1]
    summaries = [dict(re.findall(r"(\w+)=([^ ]+)", s)) for s in text[3:5]]
    rows = list(csv.DictReader(text[7:]))
    for i in range(2):
        phase = [int(x) for x in text[5+i].split("phase_50us=")[1].split()[0].split(",")]
        hist = [int(x) for x in text[5+i].split("hist_1ms=")[1].split(",")]
        assert len(phase) == 20 and sum(phase) == int(summaries[i]["issued"])
        assert len(hist) == 8 and sum(hist) == int(summaries[i]["ok"])
    return summaries, rows


summary, data = read("dump")
assert len(data) == 20006
assert sum(r["warmup"] == "1" for r in data) == 6
for idx, name in enumerate(["press", "release"]):
    rows = [r for r in data if r["warmup"] == "0" and r["edge"] == name]
    assert len(rows) == 10000 and len({r["trial"] for r in rows}) == 10000
    values = []
    for r in rows:
        assert r["status"] == "OK"
        start, contact, end = (int(r[k]) for k in ("t_cmd_tick", "t_contact_tick", "t_usb_tick"))
        ticks = (end - contact) & 0xffffffff
        assert ticks == 10 * Decimal(r["latency_us"])
        assert ((end-start) & 0xffffffff) == ticks + 10 * Decimal(r["fixture_us"])
        values.append(ticks)
    values.sort()
    for p in (50, 95, 99):
        assert 10 * Decimal(summary[idx][f"p{p}"]) == values[(p*len(values)+99)//100-1]
    assert Decimal(summary[idx]["min"])*10 == values[0]
    assert Decimal(summary[idx]["max"])*10 == values[-1]
    assert Decimal(summary[idx]["mean"])*10 == (sum(values)+len(values)//2)//len(values)
summary, data = read("dump-failure")
assert summary[0]["p50"] == "-" and summary[0]["contact_lost"] == "1"
assert data[-4]["status"] == "CONTACT_LOST" and data[-4]["latency_us"] == ""
assert data[-2]["status"] == "TIMEOUT" and not data[-2]["t_usb_tick"]
assert data[-1]["status"] == "UNPAIRED" and not data[-1]["latency_us"]
print("Recomputed 20,000 edges plus warmup and failure records")

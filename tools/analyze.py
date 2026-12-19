"""Audit one H750 DUMP CSV. Reference times must already share the contact/DATA endpoints."""
import argparse
import csv
from decimal import Decimal
import json
from pathlib import Path
import re


def require(value, message):
    if not value:
        raise ValueError(message)


def quantile(values, p):
    return sorted(values)[(len(values) * p + 99) // 100 - 1]


def key(row):
    return int(row["run"]), int(row["trial"]), row["edge"]


def audit(path, ref=None):
    text = path.read_text(encoding="utf-8-sig").splitlines()
    metadata = [line for line in text if line.startswith("# ")]
    rows = list(csv.DictReader(line for line in text if not line.startswith("# ")))
    require(len(metadata) >= 5, "missing metadata")
    info = dict(re.findall(r"(\w+)=([^\s]+)", " ".join(metadata[:3])))
    require(info["tick_hz"] == "10000000" and info["speed"] == "FS", "unsupported time base or group")
    require(info["source"] in ("CMD", "EDGE"), "invalid source")
    actual, seen = {}, set()
    for r in rows:
        require(r["warmup"] in ("0", "1"), "invalid warmup marker")
        if r["warmup"] == "1":
            continue
        k = key(r)
        require(k not in seen and k[2] in ("press", "release"), f"bad or duplicate row {k}")
        seen.add(k)
        if r["status"] != "OK":
            require(not r["latency_us"], f"invalid result presented as latency {k}")
            continue
        cmd, usb = int(r["t_cmd_tick"]), int(r["t_usb_tick"])
        start = int(r["t_contact_tick"]) if info["source"] == "EDGE" else cmd
        value = Decimal((usb-start) & 0xffffffff) / 10
        require(value == Decimal(r["latency_us"]), f"timestamp mismatch {k}")
        require(((usb-cmd) & 0xffffffff) < 400000, f"late result {k}")
        if info["source"] == "EDGE":
            require(Decimal(r["fixture_us"]) + value == Decimal(r["cmd_us"]), f"fixture mismatch {k}")
        actual[k] = value
    require(len({k[0] for k in seen}) <= 1, "mixed runs")
    require({k[1] for k in seen} == set(range(1, len(seen)//2 + 1)) and len(seen)%2 == 0, "missing edge")
    if info["incomplete"] == "0":
        require(len(seen) == 2 * int(info["goal"]), "truncated dump")
    reference = {}
    if ref is not None:
        require(info["source"] == "EDGE", "reference comparison requires EDGE origin")
        with ref.open(encoding="utf-8-sig", newline="") as stream:
            for r in csv.DictReader(stream):
                k = key(r)
                require(k not in reference, f"duplicate reference {k}")
                value = Decimal(r["reference_us"])
                require(value.is_finite() and value >= 0, "invalid reference")
                reference[k] = value
        require(actual and reference.keys() == actual.keys(), "unmatched analyzer records")
    result = {"metadata": info, "calibration_granted": False}
    for i, name in enumerate(("press", "release")):
        declared = dict(re.findall(r"(\w+)=([^\s]+)", metadata[3+i]))
        v = [value for k, value in actual.items() if k[2] == name]
        require(len(v) == int(declared["ok"]), f"{name} count mismatch")
        part = {"valid": len(v), "attempts": int(declared["attempts"]), "timeout": int(declared["timeout"])}
        part["timeout_fraction"] = part["timeout"]/part["attempts"] if part["attempts"] else None
        for p in (50, 95, 99):
            label = f"p{p}"
            q = quantile(v, p) if v else None
            require((q is None and declared[label] == "-") or
                    (q is not None and q == Decimal(declared[label])), f"{name} {label} mismatch")
            part[label+"_us"] = str(q) if q is not None else None
        if reference and v:
            errors = [abs(actual[k]-reference[k]) for k in actual if k[2] == name]
            part["absolute_error_p99_us"] = str(quantile(errors, 99))
            part["within_20us"] = quantile(errors, 99) <= Decimal(20)
        result[name] = part
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=Path)
    parser.add_argument("--reference", type=Path)
    args = parser.parse_args()
    try:
        print(json.dumps(audit(args.csv, args.reference), indent=2))
    except (ValueError, KeyError, IndexError, ArithmeticError, TypeError) as error:
        parser.error(str(error))

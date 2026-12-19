import csv
from decimal import Decimal
import json
from pathlib import Path
import subprocess
import sys

audit = Path(__file__).resolve().parents[1] / "tools/analyze.py"
data = Path("synthetic-edge.csv")
reference = Path("synthetic-reference.csv")
with data.open("wb") as stream:
    subprocess.run([sys.argv[1], "dump"], stdout=stream, check=True)
with data.open() as stream, reference.open("w") as out:
    writer = csv.writer(out)
    writer.writerow(["run", "trial", "edge", "reference_us"])
    for row in csv.DictReader(line for line in stream if not line.startswith("#")):
        if row["warmup"] == "1":
            continue
        offset = Decimal("20.0") if row["edge"] == "press" else Decimal("20.1")
        writer.writerow([row["run"], row["trial"], row["edge"], Decimal(row["latency_us"])+offset])
cmd = [sys.executable, audit, data, "--reference", reference]
result = json.loads(subprocess.check_output(cmd))
assert result["press"]["within_20us"] and not result["release"]["within_20us"]
assert result["calibration_granted"] is False
with reference.open("a") as out:
    out.write("1,1,release,1\n")
assert subprocess.run(cmd, capture_output=True).returncode != 0
with data.open("wb") as stream:
    subprocess.run([sys.argv[1], "dump-failure"], stdout=stream, check=True)
result = json.loads(subprocess.check_output(cmd[:3]))
assert result["press"]["p99_us"] is None
print("Synthetic 20.0 / 20.1 us boundary and duplicate rejection verified. No calibration.")

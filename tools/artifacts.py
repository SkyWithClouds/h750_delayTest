import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys

sha, build, role, m0, m1 = sys.argv[1:]
files = [Path("h750." + suffix) for suffix in ("elf", "hex", "bin", "map")]
binary = files[2].read_bytes()
sp, reset = struct.unpack_from("<II", binary)
if not (sp == 0x20020000 and reset & 1 and 0x08000000 <= reset < 0x08000000 + len(binary) <= 0x08020000):
    raise SystemExit("Invalid vectors or Flash overflow")
nm = subprocess.check_output(["arm-none-eabi-nm", "h750.elf"], text=True)
for symbol in ["TIM2_IRQHandler", "TIM5_IRQHandler", "OTG_FS_IRQHandler", "HAL_HCD_HC_NotifyURBChange_Callback"]:
    if " T " + symbol + "\n" not in nm:
        raise SystemExit("Missing strong interrupt handler " + symbol)
if role != "BENCH" and "close_switch" in nm:
    raise SystemExit("Unexpected active GPIO path")
meta = dict(sha=sha, build=build, role=role, m0=m0 or None, m1=m1 or None, cube="v1.13.0",
            calibration="UNVERIFIED", flash_bytes=len(binary),
            compiler=subprocess.check_output(["arm-none-eabi-gcc", "--version"], text=True).splitlines()[0])
files.append(Path("build.json"))
files[-1].write_text(json.dumps(meta, indent=2) + "\n")
Path("SHA256SUMS").write_text("".join(f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p}\n" for p in files))

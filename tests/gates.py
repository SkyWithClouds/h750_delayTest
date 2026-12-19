from pathlib import Path
import subprocess
import sys

cmake, root = sys.argv[1:]
for role, m0, m1, capture, valid in [
    ("OFFLINE","","","OFF",True),("OFFLINE","","","ON",False),
    ("MONITOR","","","OFF",False),("BENCH","","","OFF",False),
    ("BENCH","fixture-test","","OFF",False),("MONITOR","fixture-test","","ON",False),
    ("INVALID","","","OFF",False),("BENCH","ON","ON","ON",False),
    ("MONITOR","fixture-test","","OFF",True),("BENCH","fixture-test","test-monitor","ON",True)
]:
    result = subprocess.run([cmake, "-DH750_ROLE="+role, "-DM0_RECORD="+m0, "-DM1_RECORD="+m1,
                             "-DPA0_VERIFIED="+capture, "-P", Path(root)/"cmake/gates.cmake"], capture_output=True)
    assert (result.returncode == 0) == valid, (role, m0, m1, result.stderr)

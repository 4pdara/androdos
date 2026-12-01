"""Capture a genuine upstream generator's stdout, preserving failure status."""
from pathlib import Path
import subprocess
import sys

output = Path(sys.argv[1])
result = subprocess.run([sys.executable, *sys.argv[2:]], capture_output=True)
sys.stderr.buffer.write(result.stderr)
if result.returncode:
    raise SystemExit(result.returncode)
if not result.stdout.strip():
    raise ValueError('Upstream generator produced no output')
output.write_bytes(result.stdout)

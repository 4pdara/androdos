#!/usr/bin/env python3
"""Retry transient upstream availability errors without relaxing source verification."""
import argparse
from pathlib import Path
import subprocess
import sys
import time
p = argparse.ArgumentParser()
p.add_argument('--output', required=True)
a = p.parse_args()
builder = Path(__file__).with_name('art-source-snapshot.py')
for attempt in range(3):
    result = subprocess.run([sys.executable, str(builder), '--output', a.output],
                            capture_output=True, text=True, timeout=360)
    print(result.stdout, end='', flush=True)
    if result.returncode == 0:
        break
    print(result.stderr, end='', file=sys.stderr, flush=True)
    transient = any(marker in result.stderr for marker in ['HTTP Error 503', 'HTTP Error 502',
                    'HTTP Error 504', 'timed out', 'Connection reset'])
    if not transient or attempt == 2:
        raise SystemExit(result.returncode)
    time.sleep(5 * (attempt + 1))

#!/usr/bin/env python3
"""Ejemplo oficial SDK REST para TwinCast Radio Suite Pro."""
import json
import sys
import urllib.request

BASE = sys.argv[1] if len(sys.argv) > 1 else "http://127.0.0.1:8080"
with urllib.request.urlopen(f"{BASE}/api/v1/health") as r:
    print("Health:", json.loads(r.read().decode()))
with urllib.request.urlopen(f"{BASE}/api/v1/status") as r:
    st = json.loads(r.read().decode())
    print("Station:", st["station_name"], "| ON AIR:", st["on_air"], "| Mode:", st["automation_mode"])

#!/usr/bin/env python3
"""
Cryptographic integrity verification for BiRSR-NR-V2X-Mode2.
Verifies SHA-256 digests of all 192 original run JSONs, the 3 evaluated C++ source files,
and all 12 SUMO evaluation scenario pairs against configs/raw_results_sha256.json and
configs/campaign_manifest.json. Read-only; runs ZERO network simulations.
"""
import csv
import hashlib
import json
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent


def sha256(p: Path) -> str:
    return hashlib.sha256(p.read_bytes()).hexdigest()


def main():
    manifest = json.loads((REPO_ROOT / "configs/campaign_manifest.json").read_text())
    raw_reg = json.loads((REPO_ROOT / "configs/raw_results_sha256.json").read_text())

    # 1. Verify 3 evaluated C++ sources against original campaign manifest
    for fn, exp in manifest["source_hashes_sha256"].items():
        p = REPO_ROOT / "src/birsr/examples" / fn
        got = sha256(p)
        assert got == exp, f"SOURCE HASH MISMATCH for {fn}: {got} != {exp}"
        print(f"[OK] Evaluated C++ source {fn}: {got[:16]}...")

    # 2. Verify all 12 scenario pairs
    with (REPO_ROOT / "scenarios/realization_key.csv").open() as f:
        key_rows = list(csv.DictReader(f))
    assert len(key_rows) == 12
    for row in key_rows:
        env, rid = row["environment"], row["realization_id"]
        mob = REPO_ROOT / "scenarios" / env / rid / "mobility.txt"
        trf = REPO_ROOT / "scenarios" / env / rid / "traffic.txt"
        assert sha256(mob) == row["mobility_sha256"], f"Mobility mismatch for {rid}"
        assert sha256(trf) == row["traffic_sha256"], f"Traffic mismatch for {rid}"
    print("[OK] All 12 SUMO mobility and traffic scenario pairs match SHA-256 digests.")

    # 3. Verify all 192 original run JSON files
    checked = 0
    for rel, exp in raw_reg["raw_json_sha256"].items():
        p = REPO_ROOT / "results/raw" / rel
        assert p.exists(), f"Missing raw JSON: {rel}"
        got = sha256(p)
        assert got == exp, f"RAW JSON MISMATCH for {rel}: {got} != {exp}"
        checked += 1
    assert checked == 192
    print(f"[OK] All {checked}/192 original run JSON files verified bit-for-bit intact.")
    print("ALL INTEGRITY CHECKS PASSED.")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""
Portable 192-run NR-V2X Mode 2 simulation campaign orchestrator for BiRSR-NR-V2X-Mode2.

SAFE DEFAULT: Running this script without --execute performs a --dry-run validation of
all 192 job specifications, scenario paths, and expected output locations without
invoking ns-3. Pass --execute and --ns3-binary <path> only when intentionally running
the full simulation campaign on a patched ns-3.42/5G-LENA build.
"""
import argparse
import csv
import json
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent


def build_job_plan(repo_root: Path):
    with (repo_root / "scenarios/realization_key.csv").open() as f:
        key_rows = list(csv.DictReader(f))

    by_env = {"urban": [], "highway": []}
    for r in key_rows:
        by_env[r["environment"]].append(r)

    jobs = []
    main_methods = ["GEO", "MINHOP", "ETX", "RA_SINR", "AMPAD", "BIRSR"]
    abl_methods = ["BIRSR_1HOP", "BIRSR_NO_RX", "BIRSR_NO_RA", "BIRSR_NO_TX"]

    def add_job(blk, row, method, dl_scale, bg_scale, reord_ms, supp_mode):
        env = row["environment"]
        rid = row["realization_id"]
        sd = int(row["seed"])
        nodes = int(row["nodes_evaluated"])
        urban_flag = 1 if env == "urban" else 0
        out_name = f"{blk}__{env}_{sd}__{method}__{supp_mode}.json"
        jobs.append({
            "block": blk,
            "env": env,
            "realization_id": rid,
            "seed": sd,
            "nodes": nodes,
            "urban": urban_flag,
            "method": method,
            "deadlineScale": dl_scale,
            "bgRateScale": bg_scale,
            "reorderingTimerMs": reord_ms,
            "suppMode": supp_mode,
            "mobility": str(repo_root / "scenarios" / env / rid / "mobility.txt"),
            "traffic": str(repo_root / "scenarios" / env / rid / "traffic.txt"),
            "summary": str(repo_root / "results/raw" / blk / out_name),
        })

    for env in ["urban", "highway"]:
        for row in by_env[env]:
            for m in main_methods:
                add_job("mod_main", row, m, 1.0, 1.0, 20, "passive")
        for row in by_env[env][:4]:
            for m in main_methods:
                add_job("stress_main", row, m, 0.5, 3.0, 20, "passive")
            for m in abl_methods:
                add_job("stress_abl", row, m, 0.5, 3.0, 20, "passive")
        for row in by_env[env][:2]:
            for m in ["ETX", "AMPAD", "BIRSR"]:
                add_job("sens_35ms", row, m, 0.35, 3.0, 20, "passive")
            for m in ["GEO", "ETX", "AMPAD", "BIRSR"]:
                add_job("sens_t100", row, m, 0.5, 3.0, 100, "passive")
            for arm in ["event", "random", "voi"]:
                add_job("voi_arms", row, "BIRSR", 0.5, 3.0, 20, arm)
    return jobs


def format_cmd(binary: Path, job: dict):
    return [
        str(binary),
        f"--nodes={job['nodes']}",
        f"--seed={job['seed']}",
        "--run=1",
        "--duration=20.0",
        f"--urban={job['urban']}",
        f"--mobility={job['mobility']}",
        f"--traffic={job['traffic']}",
        f"--method={job['method']}",
        f"--deadlineScale={job['deadlineScale']}",
        f"--bgRateScale={job['bgRateScale']}",
        f"--reorderingTimerMs={job['reorderingTimerMs']}",
        f"--suppMode={job['suppMode']}",
        f"--summary={job['summary']}",
    ]


def main():
    ap = argparse.ArgumentParser(description="Bi-RSR 192-run campaign orchestrator (safe dry-run default).")
    ap.add_argument("--repo-root", type=Path, default=REPO_ROOT)
    ap.add_argument("--ns3-binary", type=Path, default=Path("ns3.42-birsr-iotj-debug"))
    ap.add_argument("--execute", action="store_true", help="Actually invoke ns-3 simulations (disabled by default).")
    ap.add_argument("--overwrite", action="store_true", help="Rerun jobs even if output summary JSON already exists.")
    args = ap.parse_args()

    jobs = build_job_plan(args.repo_root)
    assert len(jobs) == 192, f"Expected 192 jobs, built {len(jobs)}"

    missing_inputs = [j for j in jobs if not Path(j["mobility"]).exists() or not Path(j["traffic"]).exists()]
    existing_outputs = sum(1 for j in jobs if Path(j["summary"]).exists())

    if not args.execute:
        print(f"[DRY-RUN OK] Planned {len(jobs)} jobs across 6 blocks (12 realizations).")
        print(f"             Missing scenario inputs: {len(missing_inputs)}")
        print(f"             Existing raw JSON outputs: {existing_outputs}/{len(jobs)}")
        print(f"             Sample command: {' '.join(format_cmd(args.ns3_binary, jobs[0]))}")
        if missing_inputs:
            sys.exit(1)
        return

    if not args.ns3_binary.exists():
        sys.exit(f"ERROR: ns-3 binary not found at {args.ns3_binary}. Build patched ns-3.42 + 5G-LENA first.")

    for idx, job in enumerate(jobs, 1):
        out_p = Path(job["summary"])
        if out_p.exists() and not args.overwrite:
            continue
        out_p.parent.mkdir(parents=True, exist_ok=True)
        cmd = format_cmd(args.ns3_binary, job)
        print(f"[{idx}/{len(jobs)}] Running {job['block']} {job['realization_id']} {job['method']}/{job['suppMode']}...")
        subprocess.run(cmd, check=True)


if __name__ == "__main__":
    main()

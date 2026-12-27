#!/usr/bin/env python3
"""
Portable, read-only statistical reanalysis pipeline for Bi-RSR NR-V2X Mode 2.
Reads the 192 original run JSONs from results/raw/ and writes all processed CSV/JSON
artifacts into results/processed/. Executes ZERO network simulations.
"""
import argparse
import csv
import itertools
import json
import math
from pathlib import Path
import numpy as np
from scipy import stats

REPO_ROOT = Path(__file__).resolve().parent.parent

SEED_TO_ID = {
    ("urban", 63602): "U1", ("urban", 63604): "U2", ("urban", 63612): "U3",
    ("urban", 63614): "U4", ("urban", 63616): "U5", ("urban", 63624): "U6",
    ("highway", 63601): "H1", ("highway", 63603): "H2", ("highway", 63611): "H3",
    ("highway", 63613): "H4", ("highway", 63615): "H5", ("highway", 63623): "H6",
}
PRIOR_CAL_SEEDS = {63601, 63602, 63603, 63604}

DISPLAY_NAME = {
    "GEO": "GEO",
    "MINHOP": "MinHop",
    "ETX": "ETX-2H",
    "RA_SINR": "RA-SINR",
    "AMPAD": "2H-Ref",
    "BIRSR": "Bi-RSR",
    "BIRSR_1HOP": "One hop",
    "BIRSR_NO_RX": "No RX",
    "BIRSR_NO_RA": "No RA",
    "BIRSR_NO_TX": "No TX",
    "passive": "Passive",
    "voi": "Gate",
    "event": "Event",
    "random": "Random",
}

LOWER_IS_BETTER = {"fg_dmr", "fg_delay_mean", "fg_delay_p95", "util_pct", "p_weak_pct"}


def holm_adjust(p_vals):
    m = len(p_vals)
    order = sorted(range(m), key=lambda i: p_vals[i])
    adj = [0.0] * m
    prev = 0.0
    for rank, idx in enumerate(order):
        val = min(1.0, max(prev, (m - rank) * p_vals[idx]))
        adj[idx] = val
        prev = val
    return adj


def exact_sign_flip_p(diffs):
    """Exact two-sided paired permutation (sign-flip) p-value over all 2^n sign assignments."""
    arr = np.asarray(diffs, dtype=float)
    n = len(arr)
    obs = abs(float(np.mean(arr)))
    cnt = 0
    total = 1 << n
    for signs in itertools.product((-1.0, 1.0), repeat=n):
        m = abs(float(np.mean(arr * np.asarray(signs))))
        if m >= obs - 1e-12:
            cnt += 1
    return cnt / total


def extract_run_row(blk: str, jf: Path):
    j = json.loads(jf.read_text())
    cfg = j["config"]
    fg = j["FG"]
    bg = j["BG"]
    fair = j["fairness"]
    rad = j["radio"]
    reg = j["regime"]

    env = "urban" if cfg["urban"] else "highway"
    seed = int(cfg["seed"])
    rid = SEED_TO_ID[(env, seed)]
    method = cfg["method"]
    supp = cfg.get("supp_mode", "passive")
    fg_gen = int(fg["generated"])
    bg_gen = int(bg["generated"])
    tot_gen = fg_gen + bg_gen
    comb_timely = 100.0 * (fg["timely"] + bg["timely"]) / tot_gen if tot_gen else 0.0

    lo_n = int(reg["hop_lowsinr_n"])
    hi_n = int(reg["hop_hisinr_n"])
    q_n = int(reg["hop_queued_n"])
    e_n = int(reg["hop_empty_n"])
    sinr_tot = lo_n + hi_n
    rlc_fg_tot = q_n + e_n
    p_weak = (100.0 * lo_n / sinr_tot) if sinr_tot > 0 else float("nan")
    sinr_cov = (100.0 * sinr_tot / rlc_fg_tot) if rlc_fg_tot > 0 else float("nan")

    dir_elig = int(reg["fg_direct_eligible"])
    byp_n = int(reg["fg_weak_direct_bypassed"])
    byp_pct = (100.0 * byp_n / dir_elig) if dir_elig > 0 else 0.0

    # Exact outcome conservation verification
    fg_sum = fg["timely"] + fg["late"] + fg["no_route"] + fg["expired"] + fg["hop_cap"] + fg["rlc_rejected"] + fg["phy_harq_drop"]
    bg_sum = bg["timely"] + bg["late"] + bg["no_route"] + bg["expired"] + bg["hop_cap"] + bg["rlc_rejected"] + bg["phy_harq_drop"]
    assert fg_sum == fg_gen, f"FG conservation mismatch in {jf}"
    assert bg_sum == bg_gen, f"BG conservation mismatch in {jf}"

    return {
        "block": blk,
        "env": env,
        "realization_id": rid,
        "seed": seed,
        "prior_cal_parent": seed in PRIOR_CAL_SEEDS,
        "method": method,
        "display_method": DISPLAY_NAME.get(supp if blk == "voi_arms" else method, method),
        "supp": supp,
        "fg_gen": fg_gen,
        "bg_gen": bg_gen,
        "fg_timely": 100.0 * fg["timely_rate"],
        "fg_pdr": 100.0 * fg["pdr"],
        "fg_dmr": 100.0 * fg["dmr"],
        "fg_delay_mean": fg["delay_timely_mean_ms"],
        "fg_delay_p50": fg["delay_timely_p50_ms"],
        "fg_delay_p95": fg["delay_timely_p95_ms"],
        "fg_hops": fg["hops_mean"],
        "fg_late_pct": 100.0 * fg["late"] / fg_gen,
        "fg_exp_pct": 100.0 * fg["expired"] / fg_gen,
        "fg_noroute_pct": 100.0 * fg["no_route"] / fg_gen,
        "fg_hopcap_pct": 100.0 * fg["hop_cap"] / fg_gen,
        "fg_rlcrej_pct": 100.0 * fg["rlc_rejected"] / fg_gen,
        "fg_residual_pct": 100.0 * fg["phy_harq_drop"] / fg_gen,
        "fg_p05": 100.0 * fair["fg_flow_p05"],
        "fg_min": 100.0 * fair["fg_flow_min"],
        "bg_timely": 100.0 * bg["timely_rate"],
        "bg_pdr": 100.0 * bg["pdr"],
        "bg_dmr": 100.0 * bg["dmr"],
        "bg_p05": 100.0 * fair["bg_flow_p05"],
        "bg_min": 100.0 * fair["bg_flow_min"],
        "bg_delay_mean": bg["delay_timely_mean_ms"],
        "bg_delay_p95": bg["delay_timely_p95_ms"],
        "bg_residual_pct": 100.0 * bg["phy_harq_drop"] / bg_gen,
        "combined_timely": comb_timely,
        "ctrl_pct": 100.0 * rad["ctrl_share"],
        "util_pct": 100.0 * rad["total_util"],
        "harq_ack_pct": 100.0 * rad["harq_ack_rate"],
        "pssch_dec_pct": 100.0 * rad["pssch_decode_rate"],
        "beacon_avg_bytes": rad["beacon_avg_bytes"],
        "data_rf_attempts": int(rad["data_rf_attempts"]),
        "dec_us_mean": fair["decision_us_mean"],
        "dec_us_p95": fair["decision_us_p95"],
        "supp_sent": int(fair["supp_beacons_sent"]),
        "supp_suppressed": int(fair["supp_beacons_suppressed"]),
        "direct_eligible": dir_elig,
        "weak_direct_bypassed": byp_n,
        "bypass_frac": byp_pct,
        "hop_lowsinr_n": lo_n,
        "hop_hisinr_n": hi_n,
        "hop_sinr_coverage_pct": sinr_cov,
        "p_weak_pct": p_weak,
        "hop_lowsinr_ok_pct": 100.0 * reg["hop_lowsinr_ok"] if reg["hop_lowsinr_ok"] >= 0 else float("nan"),
        "hop_hisinr_ok_pct": 100.0 * reg["hop_hisinr_ok"] if reg["hop_hisinr_ok"] >= 0 else float("nan"),
        "menu_sinr_spread": reg["menu_sinr_spread_mean_db"],
        "menu_q_contrast": 100.0 * reg["menu_queue_contrast_frac"],
        "menu_ra_contrast": 100.0 * reg["menu_ra_ge10pct_frac"],
        "bg_flows_n": int(fair["bg_flows_n"]),
        "fg_flows_n": int(fair["fg_flows_n"]),
        "_bg_flow_rates": [100.0 * x for x in fair["bg_flow_rates"]],
        "_fg_flow_rates": [100.0 * x for x in fair["fg_flow_rates"]],
    }


def main():
    ap = argparse.ArgumentParser(description="Recompute all Bi-RSR statistics and diagnostics from raw JSONs.")
    ap.add_argument("--raw-dir", type=Path, default=REPO_ROOT / "results/raw")
    ap.add_argument("--out-dir", type=Path, default=REPO_ROOT / "results/processed")
    args = ap.parse_args()
    args.out_dir.mkdir(parents=True, exist_ok=True)

    blocks = ["mod_main", "stress_main", "stress_abl", "sens_35ms", "sens_t100", "voi_arms"]
    rows = []
    for blk in blocks:
        for jf in sorted((args.raw_dir / blk).glob("*.json")):
            rows.append(extract_run_row(blk, jf))

    assert len(rows) == 192, f"Expected 192 run JSONs, found {len(rows)}"

    # 1. Write world_level_raw.csv (without private flow arrays)
    csv_fields = [k for k in rows[0].keys() if not k.startswith("_")]
    with (args.out_dir / "world_level_raw.csv").open("w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=csv_fields)
        w.writeheader()
        for r in rows:
            w.writerow({k: r[k] for k in csv_fields})

    # Helper lookup by (block, env, key) -> {seed: row}
    # Construct matched analytical cohorts (reusing full BIRSR stress runs as controls for stress_abl and voi_arms)
    by_bems = {}
    for r in rows:
        k = r["supp"] if r["block"] == "voi_arms" else r["method"]
        by_bems.setdefault((r["block"], r["env"], k), {})[r["seed"]] = r

    cohort_specs = {
        "mod_main": (["GEO", "MINHOP", "ETX", "RA_SINR", "AMPAD", "BIRSR"], "BIRSR", None),
        "stress_main": (["GEO", "MINHOP", "ETX", "RA_SINR", "AMPAD", "BIRSR"], "BIRSR", None),
        "stress_abl": (["BIRSR", "BIRSR_1HOP", "BIRSR_NO_RX", "BIRSR_NO_RA", "BIRSR_NO_TX"], "BIRSR", ("stress_main", "BIRSR")),
        "sens_35ms": (["ETX", "AMPAD", "BIRSR"], "BIRSR", None),
        "sens_t100": (["GEO", "ETX", "AMPAD", "BIRSR"], "BIRSR", None),
        "voi_arms": (["passive", "event", "random", "voi"], "passive", ("stress_main", "BIRSR")),
    }

    summary_metrics = [
        "fg_timely", "fg_pdr", "fg_dmr", "fg_delay_mean", "fg_delay_p50", "fg_delay_p95", "fg_hops",
        "fg_late_pct", "fg_exp_pct", "fg_noroute_pct", "fg_hopcap_pct", "fg_rlcrej_pct", "fg_residual_pct",
        "fg_p05", "fg_min", "bg_timely", "bg_pdr", "bg_dmr", "bg_p05", "bg_min",
        "bg_delay_mean", "bg_delay_p95", "bg_residual_pct", "combined_timely",
        "ctrl_pct", "util_pct", "harq_ack_pct", "pssch_dec_pct", "beacon_avg_bytes",
        "data_rf_attempts", "dec_us_mean", "dec_us_p95", "bypass_frac",
        "supp_sent", "supp_suppressed", "p_weak_pct", "hop_lowsinr_ok_pct", "hop_hisinr_ok_pct",
        "hop_sinr_coverage_pct", "menu_sinr_spread", "menu_q_contrast", "menu_ra_contrast"
    ]
    paired_metrics = [
        "fg_timely", "fg_dmr", "bg_timely", "bg_p05", "bg_min",
        "fg_delay_mean", "fg_delay_p95", "combined_timely", "util_pct", "p_weak_pct"
    ]

    master = {}
    summary_rows = []
    paired_rows = []
    weak_rows = []
    acct_rows = []

    for blk, (methods, ref_key, borrow) in cohort_specs.items():
        master[blk] = {}
        for env in ["urban", "highway"]:
            # Determine matched seeds from a non-borrowed method
            probe_m = methods[1] if borrow else methods[0]
            seeds = sorted(by_bems[(blk, env, probe_m)].keys())
            rids = [SEED_TO_ID[(env, s)] for s in seeds]
            n = len(seeds)

            # Gather method tables
            m_data = {}
            for m in methods:
                if borrow and m == ref_key:
                    src_blk, src_m = borrow
                    m_data[m] = {s: by_bems[(src_blk, env, src_m)][s] for s in seeds}
                else:
                    m_data[m] = {s: by_bems[(blk, env, m)][s] for s in seeds}

            means_dict = {}
            for m in methods:
                srow = {"block": blk, "env": env, "method": m, "display_method": DISPLAY_NAME.get(m, m), "n_worlds": n}
                means_dict[m] = {}
                for mk in summary_metrics:
                    vals = [m_data[m][s][mk] for s in seeds if not math.isnan(m_data[m][s][mk])]
                    mu = float(np.mean(vals)) if vals else float("nan")
                    sd = float(np.std(vals, ddof=1)) if len(vals) > 1 else 0.0
                    means_dict[m][mk] = {"mean": mu, "sd": sd, "values": [m_data[m][s][mk] for s in seeds]}
                    srow[f"{mk}_mean"] = round(mu, 6)
                    srow[f"{mk}_sd"] = round(sd, 6)
                summary_rows.append(srow)

                # Weak-link avoidance summary
                if blk in ("mod_main", "stress_main", "stress_abl"):
                    lo_tot = sum(m_data[m][s]["hop_lowsinr_n"] for s in seeds)
                    hi_tot = sum(m_data[m][s]["hop_hisinr_n"] for s in seeds)
                    weak_rows.append({
                        "block": blk, "env": env, "method": m, "display_method": DISPLAY_NAME.get(m, m),
                        "n_realizations": n,
                        "p_weak_mean_pct": round(means_dict[m]["p_weak_pct"]["mean"], 4),
                        "p_weak_sd_pct": round(means_dict[m]["p_weak_pct"]["sd"], 4),
                        "p_weak_per_realization": json.dumps([round(m_data[m][s]["p_weak_pct"], 4) for s in seeds]),
                        "low_sinr_hops_total": lo_tot,
                        "high_sinr_hops_total": hi_tot,
                        "coverage_mean_pct": round(means_dict[m]["hop_sinr_coverage_pct"]["mean"], 4),
                        "low_sinr_ok_mean_pct": round(means_dict[m]["hop_lowsinr_ok_pct"]["mean"], 4),
                        "high_sinr_ok_mean_pct": round(means_dict[m]["hop_hisinr_ok_pct"]["mean"], 4),
                    })

                if blk in ("mod_main", "stress_main"):
                    acct_rows.append({
                        "block": blk, "env": env, "method": m, "display_method": DISPLAY_NAME.get(m, m),
                        "n_realizations": n,
                        "fg_timely_pct": round(means_dict[m]["fg_timely"]["mean"], 4),
                        "fg_late_pct": round(means_dict[m]["fg_late_pct"]["mean"], 4),
                        "fg_expired_pct": round(means_dict[m]["fg_exp_pct"]["mean"], 4),
                        "fg_noroute_pct": round(means_dict[m]["fg_noroute_pct"]["mean"], 4),
                        "fg_hopcap_pct": round(means_dict[m]["fg_hopcap_pct"]["mean"], 4),
                        "fg_rlcrej_pct": round(means_dict[m]["fg_rlcrej_pct"]["mean"], 4),
                        "fg_residual_pct": round(means_dict[m]["fg_residual_pct"]["mean"], 4),
                    })

            # Paired tests vs ref_key with Holm within each (block, env, metric) family
            comps = [m for m in methods if m != ref_key]
            paired_dict = {}
            for mk in paired_metrics:
                raw_p_list = []
                temp = []
                for c in comps:
                    ref_vals = np.array([m_data[ref_key][s][mk] for s in seeds], dtype=float)
                    cmp_vals = np.array([m_data[c][s][mk] for s in seeds], dtype=float)
                    diffs = ref_vals - cmp_vals
                    d_mean = float(np.mean(diffs))
                    d_sd = float(np.std(diffs, ddof=1)) if n > 1 else 0.0
                    se = d_sd / math.sqrt(n) if n > 1 else 0.0
                    t_crit = float(stats.t.ppf(0.975, df=n - 1)) if n > 1 else 0.0
                    ci_lo, ci_hi = d_mean - t_crit * se, d_mean + t_crit * se
                    if se > 1e-15:
                        t_stat = d_mean / se
                        p_raw = float(2.0 * stats.t.sf(abs(t_stat), df=n - 1))
                    else:
                        t_stat = 0.0 if abs(d_mean) < 1e-15 else math.copysign(float("inf"), d_mean)
                        p_raw = 1.0 if abs(d_mean) < 1e-15 else 0.0
                    cmp_mean = float(np.mean(cmp_vals))
                    rel_pct = (100.0 * d_mean / cmp_mean) if abs(cmp_mean) > 1e-12 else 0.0
                    d_z = (d_mean / d_sd) if d_sd > 1e-15 else 0.0
                    p_flip = exact_sign_flip_p(diffs)
                    loo = [float(np.mean(np.delete(diffs, i))) for i in range(n)] if n > 1 else [d_mean]
                    pos_cnt = int(np.sum(diffs > 1e-12))
                    fav_cnt = int(np.sum(diffs < -1e-12)) if mk in LOWER_IS_BETTER else pos_cnt
                    raw_p_list.append(p_raw)
                    temp.append((c, diffs, d_mean, d_sd, rel_pct, ci_lo, ci_hi, t_stat, p_raw, d_z, p_flip, min(loo), max(loo), pos_cnt, fav_cnt))

                p_holms = holm_adjust(raw_p_list)
                paired_dict[mk] = {}
                for (c, diffs, d_mean, d_sd, rel_pct, ci_lo, ci_hi, t_stat, p_raw, d_z, p_flip, loo_lo, loo_hi, pos_cnt, fav_cnt), ph in zip(temp, p_holms):
                    rec = {
                        "mean": d_mean, "sd": d_sd, "rel_pct": rel_pct,
                        "ci_lo": ci_lo, "ci_hi": ci_hi, "t_stat": t_stat,
                        "p_raw": p_raw, "p_holm": ph, "d_z": d_z,
                        "p_sign_flip": p_flip, "loo_min": loo_lo, "loo_max": loo_hi,
                        "n_pos": pos_cnt, "n_favorable": fav_cnt, "n": n,
                        "diffs": [float(x) for x in diffs], "rids": rids,
                    }
                    paired_dict[mk][c] = rec
                    paired_rows.append({
                        "block": blk, "env": env, "metric": mk,
                        "reference": DISPLAY_NAME.get(ref_key, ref_key),
                        "comparator": c, "display_comparator": DISPLAY_NAME.get(c, c),
                        "n_worlds": n, "direction_favorable": "lower" if mk in LOWER_IS_BETTER else "higher",
                        "diff_mean": round(d_mean, 4), "diff_sd": round(d_sd, 4),
                        "rel_pct": round(rel_pct, 2),
                        "ci95_lo": round(ci_lo, 4), "ci95_hi": round(ci_hi, 4),
                        "t_stat": round(t_stat, 4), "d_z": round(d_z, 4),
                        "p_raw": round(p_raw, 6), "p_holm": round(ph, 6),
                        "p_sign_flip": round(p_flip, 5),
                        "loo_min": round(loo_lo, 4), "loo_max": round(loo_hi, 4),
                        "n_positive": f"{pos_cnt}/{n}",
                        "n_favorable": f"{fav_cnt}/{n}",
                        "per_realization_diffs": json.dumps([round(float(x), 4) for x in diffs]),
                    })

            master[blk][env] = {
                "n_worlds": n, "seeds": seeds, "rids": rids,
                "means": means_dict, "paired_vs_ref": paired_dict,
            }

    # 2. Calibration-overlap exclusion sensitivity (excluding U1, U2, H1, H2)
    hist_rows = []
    for blk in ["mod_main", "stress_main"]:
        for env in ["urban", "highway"]:
            seeds_all = master[blk][env]["seeds"]
            seeds_clean = [s for s in seeds_all if s not in PRIOR_CAL_SEEDS]
            for c in ["AMPAD", "ETX", "GEO", "RA_SINR", "MINHOP"]:
                diffs_all = [by_bems[(blk, env, "BIRSR")][s]["fg_timely"] - by_bems[(blk, env, c)][s]["fg_timely"] for s in seeds_all]
                diffs_cln = [by_bems[(blk, env, "BIRSR")][s]["fg_timely"] - by_bems[(blk, env, c)][s]["fg_timely"] for s in seeds_clean]
                hist_rows.append({
                    "block": blk, "env": env, "comparator": c, "display_comparator": DISPLAY_NAME[c],
                    "n_all": len(diffs_all), "mean_all_pp": round(float(np.mean(diffs_all)), 4),
                    "pos_all": f"{sum(x > 0 for x in diffs_all)}/{len(diffs_all)}",
                    "n_excluded_overlap": len(diffs_cln),
                    "mean_excluded_pp": round(float(np.mean(diffs_cln)), 4),
                    "pos_excluded": f"{sum(x > 0 for x in diffs_cln)}/{len(diffs_cln)}",
                })

    # 3. Real unsmoothed ECDF flow data directly from raw JSON flow arrays
    ecdf_out = {}
    for blk in ["mod_main", "stress_main"]:
        ecdf_out[blk] = {}
        for env in ["urban", "highway"]:
            ecdf_out[blk][env] = {}
            seeds = master[blk][env]["seeds"]
            for m in ["GEO", "MINHOP", "ETX", "RA_SINR", "AMPAD", "BIRSR"]:
                bg_all, fg_all = [], []
                bg_counts, fg_counts = [], []
                for s in seeds:
                    r = by_bems[(blk, env, m)][s]
                    bg_all.extend(r["_bg_flow_rates"])
                    fg_all.extend(r["_fg_flow_rates"])
                    bg_counts.append(len(r["_bg_flow_rates"]))
                    fg_counts.append(len(r["_fg_flow_rates"]))
                ecdf_out[blk][env][m] = {
                    "n_realizations": len(seeds),
                    "bg_flow_counts_per_realization": bg_counts,
                    "fg_flow_counts_per_realization": fg_counts,
                    "bg_total_flows": len(bg_all),
                    "fg_total_flows": len(fg_all),
                    "bg_min_flow_pct": min(bg_all),
                    "fg_min_flow_pct": min(fg_all),
                    "bg_sorted_pct": sorted(bg_all),
                    "fg_sorted_pct": sorted(fg_all),
                }

    # Write all outputs
    def write_csv(path: Path, data: list):
        with path.open("w", newline="") as f:
            w = csv.DictWriter(f, fieldnames=list(data[0].keys()))
            w.writeheader()
            w.writerows(data)

    write_csv(args.out_dir / "summary_tables.csv", summary_rows)
    write_csv(args.out_dir / "paired_tests_holm.csv", paired_rows)
    write_csv(args.out_dir / "weak_link_avoidance.csv", weak_rows)
    write_csv(args.out_dir / "calibration_overlap_sensitivity.csv", hist_rows)
    write_csv(args.out_dir / "delivery_accounting.csv", acct_rows)
    (args.out_dir / "ecdf_flow_data.json").write_text(json.dumps(ecdf_out, indent=2))
    (args.out_dir / "all_world_stats.json").write_text(json.dumps(master, indent=2))

    print(f"[ANALYZE OK] Processed 192 JSONs -> {args.out_dir}")
    print(f"             summary={len(summary_rows)} rows, paired={len(paired_rows)} contrasts, weak_link={len(weak_rows)} rows, hist_sens={len(hist_rows)} rows")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""
Independent offline analytical sensitivity test for the exact Bi-RSR service kernel
and two-hop scoring model (matching src/birsr/examples/birsr-iotj-kernel.h bit-for-bit).

SCOPE NOTICE:
This script evaluates ONLY the mathematical equations of the Bi-RSR kernel and direct-vs-relay
decision margin under controlled single-parameter sweeps on deterministic inputs. It does NOT
run any ns-3 or SUMO simulation and does NOT represent end-to-end network sensitivity.
"""
import json
import math
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
OUT_PATH = REPO_ROOT / "results/processed/offline_kernel_sensitivity.json"

BIN_MS = 2.0
MAX_BINS = 60
MAX_TAIL_HOPS = 8


def norm_cdf(z: float) -> float:
    return 0.5 * (1.0 + math.erf(z * 0.70710678118654752440))


def clamp(x: float, lo: float, hi: float) -> float:
    return max(lo, min(hi, x))


def exp_age(age_ms: float, tau_ms: float) -> float:
    return 1.0 if age_ms <= 0.0 else math.exp(-age_ms / tau_ms)


def sinr_prior_db(dist_m: float, urban: bool) -> float:
    d = max(dist_m, 10.0)
    g_ref = 11.0 if urban else 16.0
    eta = 3.0 if urban else 2.2
    return g_ref - 10.0 * eta * math.log10(d / 100.0)


def compute_hop_pmf(
    *,
    dist_m: float,
    urban: bool = True,
    budget_bins: int = 25,
    extra_age_ms: float = 0.0,
    has_fwd_sinr: bool = False,
    fwd_sinr_db: float = 0.0,
    fwd_rx_ok: float = -1.0,
    rx_age_ms: float = 1000.0,
    has_tx_state: bool = False,
    tx_queue_bytes: float = 0.0,
    tx_hol_ms: float = 0.0,
    tx_age_ms: float = 1000.0,
    has_tx_ra: bool = False,
    tx_ra_frac: float = 0.80,
    tx_busy_frac: float = 0.15,
    tx_ra_age_ms: float = 1000.0,
    has_rx_busy: bool = False,
    rx_busy_frac: float = 0.15,
    rx_busy_age_ms: float = 1000.0,
    is_hop2: bool = False,
    is_virtual_frontier: bool = False,
    # Parametric knobs for offline kernel sensitivity sweeps
    q_cap: float = 0.88,
    gamma0: float = 9.15,
    sigma0: float = 3.8,
    sigma_age: float = 2.8,
    eta_ir: float = 0.70,
    ra_knee: float = 0.55,
    busy_knee: float = 0.35,
    tau_harq_ms: float = 3.5,
    hol_knee_ms: float = 8.25,
    tb_scale_bytes: float = 480.0,
    max_attempts: int = 5,
):
    """Exact Python mirror of birsriotj::computeHopPmf in birsr-iotj-kernel.h."""
    if budget_bins < 0:
        return {}, 0.0, 20.0
    B = min(MAX_BINS, budget_bins)
    tau_rx_ms, tau_ra_ms, tau_tx_ms = 500.0, 300.0, 250.0
    nom_ra, nom_busy = 0.80, 0.15

    prior_db = sinr_prior_db(dist_m, urban)
    eff_sinr_db = prior_db
    rx_fresh = 0.0
    obs_rx_ok = -1.0
    if is_virtual_frontier:
        eff_sinr_db = 14.5 if urban else 16.5
        rx_fresh = 0.65
    elif has_fwd_sinr:
        a_rx = exp_age(rx_age_ms + extra_age_ms, tau_rx_ms)
        eff_sinr_db = a_rx * fwd_sinr_db + (1.0 - a_rx) * prior_db
        rx_fresh = a_rx
        obs_rx_ok = fwd_rx_ok
    else:
        eff_sinr_db = prior_db - (4.5 if urban else 0.5)
        rx_fresh = 0.0

    sigma_eff = math.sqrt(sigma0 * sigma0 + (1.0 - rx_fresh) * sigma_age * sigma_age)

    tx_ra, tx_busy, rx_busy = nom_ra, nom_busy, nom_busy
    if has_tx_ra:
        a_ra = exp_age(tx_ra_age_ms + extra_age_ms, tau_ra_ms)
        if tx_ra_frac >= 0.0:
            tx_ra = a_ra * tx_ra_frac + (1.0 - a_ra) * nom_ra
        if tx_busy_frac >= 0.0:
            tx_busy = a_ra * tx_busy_frac + (1.0 - a_ra) * nom_busy
    if has_rx_busy and rx_busy_frac >= 0.0:
        a_rb = exp_age(rx_busy_age_ms + extra_age_ms, tau_ra_ms)
        rx_busy = a_rb * rx_busy_frac + (1.0 - a_rb) * nom_busy

    e_tx_ra = (ra_knee - tx_ra) / ra_knee if tx_ra < ra_knee else 0.0
    e_tx_busy = (tx_busy - busy_knee) / (1.0 - busy_knee) if tx_busy > busy_knee else 0.0
    e_rx_busy = (rx_busy - busy_knee) / (1.0 - busy_knee) if rx_busy > busy_knee else 0.0
    s_ra = clamp(q_cap * (1.0 - 0.35 * e_tx_ra - 0.35 * e_tx_busy) * (1.0 - 0.25 * e_rx_busy), 0.30, 0.90)

    w_emp = 0.0
    emp_clamped = 0.5
    if obs_rx_ok >= 0.0 and rx_fresh > 0.01:
        base_w = 0.15 if is_hop2 else 0.25
        w_emp = base_w * rx_fresh
        emp_clamped = clamp(obs_rx_ok, 0.02, 0.98)

    d_tx_ms = 0.0
    s_tx = 1.0
    if has_tx_state:
        a_tx = exp_age(tx_age_ms + extra_age_ms, tau_tx_ms)
        q_ex = max(0.0, a_tx * tx_queue_bytes - tb_scale_bytes)
        h_ex = max(0.0, a_tx * tx_hol_ms - hol_knee_ms)
        extra_tbs = q_ex / tb_scale_bytes
        d_tx_ms = extra_tbs * 5.0 + 0.65 * h_ex
        if extra_tbs > 0.0 or h_ex > 0.0:
            s_tx = 1.0 / (1.0 + 0.10 * extra_tbs + 0.015 * h_ex)

    d_ra_ms = 2.5 + 2.5 * (1.0 - tx_ra) + 4.0 * e_tx_ra + 3.0 * e_tx_busy

    prev_f = 0.0
    nz = {}
    tot_mass = 0.0
    delay_num = 0.0
    for m in range(1, max(1, max_attempts) + 1):
        ir_gain = eta_ir * 10.0 * math.log10(float(m))
        f_phy = norm_cdf((eff_sinr_db + ir_gain - gamma0) / sigma_eff)
        p_blend = f_phy
        if w_emp > 0.0:
            f_emp = 1.0 - (1.0 - emp_clamped) ** (1.0 + 0.55 * float(m - 1))
            p_blend = (1.0 - w_emp) * f_phy + w_emp * f_emp
        cur_f = max(prev_f, min(0.90, p_blend * s_ra * s_tx))
        pi_m = cur_f - prev_f
        prev_f = cur_f
        if pi_m <= 1e-9:
            continue
        dm = d_tx_ms + d_ra_ms + float(m - 1) * tau_harq_ms
        f_bin = dm / BIN_MS
        b_lo = int(math.floor(f_bin))
        frac = f_bin - float(b_lo)
        if b_lo <= B:
            if b_lo >= 0:
                w_lo = pi_m * (1.0 - frac)
                if w_lo > 1e-9:
                    nz[b_lo] = nz.get(b_lo, 0.0) + w_lo
                tot_mass += w_lo
                delay_num += w_lo * dm
            if 0 <= b_lo + 1 <= B and frac > 1e-9:
                w_hi = pi_m * frac
                if w_hi > 1e-9:
                    nz[b_lo + 1] = nz.get(b_lo + 1, 0.0) + w_hi
                tot_mass += w_hi
                delay_num += w_hi * dm
    exp_d = (delay_num / tot_mass) if tot_mass > 1e-9 else float(B + 1) * BIN_MS
    return nz, tot_mass, exp_d


def build_tail_table(urban: bool = True, **kw):
    r_eff = 95.0 if urban else 170.0
    hk, _, _ = compute_hop_pmf(
        dist_m=0.75 * r_eff,
        urban=urban,
        budget_bins=MAX_BINS,
        has_fwd_sinr=True,
        fwd_sinr_db=13.5 if urban else 15.5,
        rx_age_ms=100.0,
        has_tx_ra=True,
        tx_ra_frac=0.80,
        tx_busy_frac=0.15,
        tx_ra_age_ms=100.0,
        has_rx_busy=True,
        rx_busy_frac=0.15,
        rx_busy_age_ms=100.0,
        **kw,
    )
    c = [[0.0] * (MAX_BINS + 1) for _ in range(MAX_TAIL_HOPS + 1)]
    for u in range(MAX_BINS + 1):
        c[0][u] = 1.0
    for k in range(1, MAX_TAIL_HOPS + 1):
        for u in range(MAX_BINS + 1):
            c[k][u] = sum(w * c[k - 1][u - j] for j, w in hk.items() if j <= u)
    return r_eff, c


def eval_canonical_3node(
    *,
    budget_ms: float = 50.0,
    rx_age_ms: float = 10.0,
    relay_q_bytes: float = 0.0,
    relay_ra_frac: float = 0.80,
    **kw,
):
    """Exact 3-node geometry (u=0, v=75 m, z=200 m, urban) matching verify_math_checks.cpp."""
    b = int(math.floor(budget_ms / BIN_MS))
    r_eff, c_tab = build_tail_table(urban=True, **kw)

    # Direct hop u -> z (200 m, weak observed SINR 4.0 dB, rxOk 0.10)
    _, d_score, _ = compute_hop_pmf(
        dist_m=200.0,
        urban=True,
        budget_bins=b,
        has_fwd_sinr=True,
        fwd_sinr_db=4.0,
        fwd_rx_ok=0.10,
        rx_age_ms=rx_age_ms,
        has_tx_ra=False,
        has_rx_busy=False,
        **kw,
    )

    # Relay hop 1 u -> v (75 m, strong observed SINR 16.0 dB, rxOk 0.95)
    k1, _, d1_mean = compute_hop_pmf(
        dist_m=75.0,
        urban=True,
        budget_bins=b,
        has_fwd_sinr=True,
        fwd_sinr_db=16.0,
        fwd_rx_ok=0.95,
        rx_age_ms=rx_age_ms,
        has_tx_ra=False,
        has_rx_busy=False,
        **kw,
    )

    # Terminal hop 2 v -> z (125 m, observed weak link -2.0 dB, rxOk 0.10)
    k2_term, _, _ = compute_hop_pmf(
        dist_m=125.0,
        urban=True,
        budget_bins=b,
        extra_age_ms=d1_mean,
        has_fwd_sinr=True,
        fwd_sinr_db=-2.0,
        fwd_rx_ok=0.10,
        rx_age_ms=rx_age_ms,
        has_tx_state=(relay_q_bytes > 0.0),
        tx_queue_bytes=relay_q_bytes,
        tx_hol_ms=0.0,
        tx_age_ms=rx_age_ms,
        has_tx_ra=True,
        tx_ra_frac=relay_ra_frac,
        tx_busy_frac=0.15,
        tx_ra_age_ms=rx_age_ms,
        is_hop2=True,
        **kw,
    )
    j_term = sum(w1 * w2 for b1, w1 in k1.items() for b2, w2 in k2_term.items() if b1 + b2 <= b)

    # Virtual frontier hop 2 (dist=r_eff=95 m, dist_rem = 125 - 95 = 30 m)
    k2_vf, _, _ = compute_hop_pmf(
        dist_m=r_eff,
        urban=True,
        budget_bins=b,
        extra_age_ms=d1_mean,
        has_tx_state=(relay_q_bytes > 0.0),
        tx_queue_bytes=relay_q_bytes,
        tx_hol_ms=0.0,
        tx_age_ms=rx_age_ms,
        has_tx_ra=True,
        tx_ra_frac=relay_ra_frac,
        tx_busy_frac=0.15,
        tx_ra_age_ms=rx_age_ms,
        is_hop2=True,
        is_virtual_frontier=True,
        **kw,
    )
    r_rem = 0.25 + (125.0 - r_eff) / r_eff
    j_vf = 0.0
    for b1, w1 in k1.items():
        for b2, w2 in k2_vf.items():
            if b1 + b2 <= b:
                u_rem = min(MAX_BINS, b - b1 - b2)
                c1 = c_tab[1][u_rem]
                if c1 > 1e-9:
                    j_vf += w1 * w2 * (c1 ** r_rem)

    j_full = max(j_term, j_vf)
    return {
        "D": round(d_score, 8),
        "J_term": round(j_term, 8),
        "J_vf": round(j_vf, 8),
        "J_full": round(j_full, 8),
        "margin": round(j_full - d_score, 8),
        "choose_relay": j_full > d_score + 1e-9,
    }


def main():
    base = eval_canonical_3node()
    # Cross-check against exact C++ values from tests/verify_math_checks.cpp:
    # D=0.37328244, J_term=0.07108052, J_full=0.71166830
    assert abs(base["D"] - 0.37328244) < 1e-7, f"Mismatch D: {base['D']}"
    assert abs(base["J_term"] - 0.07108052) < 1e-7, f"Mismatch J_term: {base['J_term']}"
    assert abs(base["J_full"] - 0.71166830) < 1e-7, f"Mismatch J_full: {base['J_full']}"

    sweeps = {
        "scope": "Exact analytical kernel/score sensitivity matching birsr-iotj-kernel.h (zero network simulation)",
        "baseline_3node_exact_cpp_match": base,
        "q_cap_sweep": [{"q_cap": v, **eval_canonical_3node(q_cap=v)} for v in [0.80, 0.84, 0.88, 0.90]],
        "gamma0_sweep_db": [{"gamma0_db": v, **eval_canonical_3node(gamma0=v)} for v in [7.5, 8.5, 9.15, 10.0, 11.0]],
        "rx_age_sweep_ms": [{"rx_age_ms": v, **eval_canonical_3node(rx_age_ms=v)} for v in [0.0, 100.0, 300.0, 600.0, 1000.0]],
        "relay_queue_sweep_bytes": [
            {"relay_q_bytes": v, **eval_canonical_3node(relay_q_bytes=v)} for v in [0.0, 480.0, 1920.0, 4800.0, 9600.0]
        ],
        "relay_ra_sweep": [{"relay_ra_frac": v, **eval_canonical_3node(relay_ra_frac=v)} for v in [0.20, 0.35, 0.55, 0.80, 0.95]],
        "budget_sweep_ms": [{"budget_ms": v, **eval_canonical_3node(budget_ms=v)} for v in [10.0, 20.0, 35.0, 50.0, 100.0]],
    }

    # Verify q^2 ceiling on all q_cap values
    for row in sweeps["q_cap_sweep"]:
        assert row["J_full"] <= row["q_cap"] ** 2 + 1e-7, f"Ceiling violated for q={row['q_cap']}"

    OUT_PATH.parent.mkdir(parents=True, exist_ok=True)
    OUT_PATH.write_text(json.dumps(sweeps, indent=2) + "\n")
    print(f"[OFFLINE SENSITIVITY OK] Exact match to C++ kernel (|err| < 1e-7) -> {OUT_PATH}")
    print(f"  Baseline 3-node: D={base['D']:.8f}, J_term={base['J_term']:.8f}, J_full={base['J_full']:.8f}, margin={base['margin']:.8f}")


if __name__ == "__main__":
    main()

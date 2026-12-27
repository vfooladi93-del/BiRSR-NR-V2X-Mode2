#!/usr/bin/env python3
"""
Deterministic Technical Supplement generator for BiRSR-NR-V2X-Mode2.
Reads results/processed/, scenarios/realization_key.csv, and configs/ to build
supplement/supplement.tex cleanly without hand-copied numbers.
"""
import csv
import json
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
PROC_DIR = REPO_ROOT / "results/processed"
SUPP_DIR = REPO_ROOT / "supplement"
SUPP_DIR.mkdir(parents=True, exist_ok=True)


def load_csv(path: Path):
    with path.open() as f:
        return list(csv.DictReader(f))


def fmt_p(val: float) -> str:
    if val < 0.001:
        return "$<0.001$"
    return f"${val:.3f}$"


def esc(s: str) -> str:
    return s.replace("_", "\\_").replace("%", "\\%")


def build_realization_table():
    rows = load_csv(REPO_ROOT / "scenarios/realization_key.csv")
    lines = [
        r"\begin{table*}[t]",
        r"\centering",
        r"\caption{Complete Realization-to-Seed Mapping, Block Membership, Calibration-Overlap Flag, and SHA-256 Digests}",
        r"\label{tab:s_realizations}",
        r"\scriptsize",
        r"\setlength{\tabcolsep}{3.5pt}",
        r"\begin{tabular}{@{}lcccccccll@{}}",
        r"\toprule",
        r"\textbf{ID} & \textbf{Env.} & \textbf{Seed} & \textbf{UEs} & \textbf{Mod.} & \textbf{Stress/Abl.} & \textbf{Sens./Rep.} & \textbf{Parent Calib.} & \textbf{Mobility SHA-256 (12)} & \textbf{Traffic SHA-256 (12)} \\",
        r"\midrule",
    ]
    for r in rows:
        yn = lambda k: "Yes" if r[k] == "True" else "No"
        lines.append(
            f"{r['realization_id']} & {r['environment'].title()} & {r['seed']} & {r['nodes_evaluated']} & "
            f"{yn('in_moderate')} & {yn('in_stress_and_ablation')} & {yn('in_sensitivity_and_reporting')} & "
            f"{yn('prior_parent_calibration_overlap')} & \\texttt{{{r['mobility_sha256'][:12]}}} & "
            f"\\texttt{{{r['traffic_sha256'][:12]}}} \\\\"
        )
    lines += [r"\bottomrule", r"\end{tabular}", r"\end{table*}"]
    return "\n".join(lines)


def build_paired_table(block: str, title: str, label: str, metrics, env_filter=None):
    rows = [
        r for r in load_csv(PROC_DIR / "paired_tests_holm.csv")
        if r["block"] == block and r["metric"] in metrics and (env_filter is None or r["env"] == env_filter)
    ]
    m_lbl = {
        "fg_timely": "FG Timely (pp)",
        "bg_timely": "BG Timely (pp)",
        "bg_p05": "BG $p_{05}$ (pp)",
        "bg_min": "BG Min (pp)",
        "combined_timely": "Combined (pp)",
        "fg_delay_p95": "FG $p_{95}$ (ms)",
        "util_pct": "Rec.\\ Load (pp)",
        "p_weak_pct": "$P_{\\mathrm{weak}}$ (pp)",
    }
    lines = [
        r"\begin{table*}[t]",
        r"\centering",
        f"\\caption{{{title}}}",
        f"\\label{{{label}}}",
        r"\scriptsize",
        r"\setlength{\tabcolsep}{3.2pt}",
        r"\begin{tabular}{@{}lllccccccc@{}}",
        r"\toprule",
        r"\textbf{Env.} & \textbf{Metric} & \textbf{Comparator} & \textbf{Mean $\Delta$} & \textbf{Marginal 95\% CI} & \textbf{$d_z$} & \textbf{$p_{\mathrm{raw}}$} & \textbf{$p_H$} & \textbf{$p_{\mathrm{SF}}$} & \textbf{LOO Range (Fav.)} \\",
        r"\midrule",
    ]
    prev_grp = None
    for r in rows:
        grp = (r["env"], r["metric"])
        if prev_grp is not None and grp != prev_grp:
            lines.append(r"\addlinespace[2pt]")
        prev_grp = grp
        mu = float(r["diff_mean"])
        lo, hi = float(r["ci95_lo"]), float(r["ci95_hi"])
        dz = float(r["d_z"])
        pr, ph, psf = float(r["p_raw"]), float(r["p_holm"]), float(r["p_sign_flip"])
        lmin, lmax = float(r["loo_min"]), float(r["loo_max"])
        fav = r["n_favorable"]
        lines.append(
            f"{r['env'].title()} & {m_lbl[r['metric']]} & {esc(r['display_comparator'])} & "
            f"${mu:+.2f}$ & $[{lo:+.2f}, {hi:+.2f}]$ & ${dz:+.2f}$ & "
            f"{fmt_p(pr)} & {fmt_p(ph)} & {fmt_p(psf)} & $[{lmin:+.2f}, {lmax:+.2f}]$ ({fav}) \\\\"
        )
    lines += [r"\bottomrule", r"\end{tabular}", r"\end{table*}"]
    return "\n".join(lines)


def build_calib_table():
    rows = load_csv(PROC_DIR / "calibration_overlap_sensitivity.csv")
    lines = [
        r"\begin{table*}[t]",
        r"\centering",
        r"\caption{Calibration-Overlap Exclusion Sensitivity on FG Timely Delivery ($\Delta = \text{Bi-RSR} - \text{Comparator}$, pp)}",
        r"\label{tab:s_calib}",
        r"\scriptsize",
        r"\setlength{\tabcolsep}{4.5pt}",
        r"\begin{tabular}{@{}lllcccc@{}}",
        r"\toprule",
        r"\textbf{Regime} & \textbf{Env.} & \textbf{Comp.} & \textbf{All ($n$)} & \textbf{Fav.} & \textbf{No-Calib ($n$)} & \textbf{Fav.} \\",
        r"\midrule",
    ]
    for r in rows:
        reg = "Mod." if r["block"] == "mod_main" else "Stress"
        lines.append(
            f"{reg} & {r['env'].title()} & {esc(r['display_comparator'])} & "
            f"${float(r['mean_all_pp']):+.2f}$ ({r['n_all']}) & {r['pos_all']} & "
            f"${float(r['mean_excluded_pp']):+.2f}$ ({r['n_excluded_overlap']}) & {r['pos_excluded']} \\\\"
        )
    lines += [r"\bottomrule", r"\end{tabular}", r"\end{table*}"]
    return "\n".join(lines)


def build_weak_link_table():
    rows = [r for r in load_csv(PROC_DIR / "weak_link_avoidance.csv") if r["block"] in ("stress_main", "stress_abl")]
    lines = [
        r"\begin{table*}[t]",
        r"\centering",
        r"\caption{Receiver-Assisted Weak-Link Avoidance ($P_{\mathrm{weak}}$) and Single-Hop Completion Conditional on Reported SINR ($<8$ dB vs.\ $\ge 8$ dB) under Stress ($n=4$/env)}",
        r"\label{tab:s_weak}",
        r"\scriptsize",
        r"\setlength{\tabcolsep}{3.5pt}",
        r"\begin{tabular}{@{}llccccccc@{}}",
        r"\toprule",
        r"\textbf{Env.} & \textbf{Method} & \textbf{$P_{\mathrm{weak}}$ Mean $\pm$ SD (\%)} & \textbf{Per-Realization $P_{\mathrm{weak}}$ (\%)} & \textbf{$<8$~dB Hops} & \textbf{$\ge 8$~dB Hops} & \textbf{Cov. (\%)} & \textbf{OK $<8$~dB (\%)} & \textbf{OK $\ge 8$~dB (\%)} \\",
        r"\midrule",
    ]
    seen = set()
    for r in rows:
        key = (r["env"], r["display_method"])
        if key in seen:
            continue
        seen.add(key)
        vals = ", ".join(f"{v:.2f}" for v in json.loads(r["p_weak_per_realization"]))
        lines.append(
            f"{r['env'].title()} & {esc(r['display_method'])} & "
            f"${float(r['p_weak_mean_pct']):.2f} \\pm {float(r['p_weak_sd_pct']):.2f}$ & [{vals}] & "
            f"{int(r['low_sinr_hops_total']):,} & {int(r['high_sinr_hops_total']):,} & "
            f"${float(r['coverage_mean_pct']):.1f}$ & ${float(r['low_sinr_ok_mean_pct']):.1f}$ & "
            f"${float(r['high_sinr_ok_mean_pct']):.1f}$ \\\\"
        )
    lines += [r"\bottomrule", r"\end{tabular}", r"\end{table*}"]
    return "\n".join(lines)


def build_n2_tables():
    world = load_csv(PROC_DIR / "world_level_raw.csv")
    idx = {(r["block"], r["realization_id"], r["method"], r["supp"]): r for r in world}

    # 1) Matched 50 vs 35 ms + 100 ms RLC timer
    lines1 = [
        r"\begin{table*}[t]",
        r"\centering",
        r"\caption{Individual Realization Outcomes (Descriptive $n=2$/env) for Matched Deadline Tightening ($50$ vs.\ $35$~ms at $3\times$ BG) and RLC UM Reordering-Timer Sensitivity ($20$ vs.\ $100$~ms)}",
        r"\label{tab:s_n2_sens}",
        r"\scriptsize",
        r"\setlength{\tabcolsep}{3.6pt}",
        r"\begin{tabular}{@{}llccccccccc@{}}",
        r"\toprule",
        r"\textbf{Arm} & \textbf{Method} & \textbf{U1 FG} & \textbf{U2 FG} & \textbf{U Mean} & \textbf{U BG Min} & \textbf{H1 FG} & \textbf{H2 FG} & \textbf{H Mean} & \textbf{H BG Min} & \textbf{Mean $p_{95}$ (ms)} \\",
        r"\midrule",
    ]
    specs = [
        ("50 ms / 20 ms RLC", "stress_main", ["GEO", "ETX", "AMPAD", "BIRSR"]),
        ("35 ms / 20 ms RLC", "sens_35ms", ["ETX", "AMPAD", "BIRSR"]),
        ("50 ms / 100 ms RLC", "sens_t100", ["GEO", "ETX", "AMPAD", "BIRSR"]),
    ]
    disp = {"GEO": "GEO", "ETX": "ETX-2H", "AMPAD": "2H-Ref", "BIRSR": "Bi-RSR"}
    for arm_lbl, blk, ms in specs:
        for m in ms:
            u1 = idx[(blk, "U1", m, "passive")]
            u2 = idx[(blk, "U2", m, "passive")]
            h1 = idx[(blk, "H1", m, "passive")]
            h2 = idx[(blk, "H2", m, "passive")]
            um = 0.5 * (float(u1["fg_timely"]) + float(u2["fg_timely"]))
            ubm = 0.5 * (float(u1["bg_min"]) + float(u2["bg_min"]))
            hm = 0.5 * (float(h1["fg_timely"]) + float(h2["fg_timely"]))
            hbm = 0.5 * (float(h1["bg_min"]) + float(h2["bg_min"]))
            p95 = 0.25 * sum(float(x["fg_delay_p95"]) for x in (u1, u2, h1, h2))
            lines1.append(
                f"{arm_lbl} & {disp[m]} & {float(u1['fg_timely']):.2f} & {float(u2['fg_timely']):.2f} & "
                f"{um:.2f} & {ubm:.2f} & {float(h1['fg_timely']):.2f} & {float(h2['fg_timely']):.2f} & "
                f"{hm:.2f} & {hbm:.2f} & {p95:.2f} \\\\"
            )
        lines1.append(r"\midrule")
    lines1[-1] = r"\bottomrule"
    lines1 += [r"\end{tabular}", r"\end{table*}"]

    # 2) Supplementary reporting arms (4 arms x 4 realizations)
    lines2 = [
        r"\begin{table*}[t]",
        r"\centering",
        r"\caption{Individual Realization Outcomes for Supplementary Reporting Policies under Stress ($50$~ms, $3\times$ BG, Descriptive $n=2$/env)}",
        r"\label{tab:s_voi}",
        r"\scriptsize",
        r"\setlength{\tabcolsep}{3.6pt}",
        r"\begin{tabular}{@{}llccccccccc@{}}",
        r"\toprule",
        r"\textbf{Env.} & \textbf{Policy} & \textbf{R1 FG (\%)} & \textbf{R2 FG (\%)} & \textbf{Mean FG} & \textbf{$\Delta$FG (pp)} & \textbf{Mean BG} & \textbf{BG Min} & \textbf{Ctrl (\%)} & \textbf{Extra Bcn (R1/R2)} & \textbf{Suppr.\ (R1/R2)} \\",
        r"\midrule",
    ]
    arm_list = [("passive", "Passive", "stress_main"), ("voi", "Gate (VoI)", "voi_arms"),
                ("event", "Event", "voi_arms"), ("random", "Random", "voi_arms")]
    for env, r1, r2 in [("Urban", "U1", "U2"), ("Highway", "H1", "H2")]:
        b1 = float(idx[("stress_main", r1, "BIRSR", "passive")]["fg_timely"])
        b2 = float(idx[("stress_main", r2, "BIRSR", "passive")]["fg_timely"])
        bm = 0.5 * (b1 + b2)
        for sp, lbl, blk in arm_list:
            x1 = idx[(blk, r1, "BIRSR", sp)]
            x2 = idx[(blk, r2, "BIRSR", sp)]
            f1, f2 = float(x1["fg_timely"]), float(x2["fg_timely"])
            fm = 0.5 * (f1 + f2)
            bgm = 0.5 * (float(x1["bg_timely"]) + float(x2["bg_timely"]))
            bgmin = 0.5 * (float(x1["bg_min"]) + float(x2["bg_min"]))
            ctrl = 0.5 * (float(x1["ctrl_pct"]) + float(x2["ctrl_pct"]))
            e1, e2 = int(float(x1["supp_sent"])), int(float(x2["supp_sent"]))
            s1, s2 = int(float(x1["supp_suppressed"])), int(float(x2["supp_suppressed"]))
            lines2.append(
                f"{env} & {lbl} & {f1:.2f} & {f2:.2f} & {fm:.2f} & ${fm - bm:+.2f}$ & "
                f"{bgm:.2f} & {bgmin:.2f} & {ctrl:.2f} & {e1:,}/{e2:,} & {s1:,}/{s2:,} \\\\"
            )
        lines2.append(r"\midrule")
    lines2[-1] = r"\bottomrule"
    lines2 += [r"\end{tabular}", r"\end{table*}"]
    return "\n".join(lines1) + "\n\n" + "\n".join(lines2)


def build_offline_sens_table():
    d = json.loads((PROC_DIR / "offline_kernel_sensitivity.json").read_text())
    lines = [
        r"\begin{table}[t]",
        r"\centering",
        r"\caption{Offline Analytical Kernel Sensitivity on Canonical 3-Node Example (Zero Network Simulation; Matches \texttt{birsr-iotj-kernel.h} to $<10^{-7}$)}",
        r"\label{tab:s_offline_sens}",
        r"\scriptsize",
        r"\setlength{\tabcolsep}{3.0pt}",
        r"\resizebox{\columnwidth}{!}{%",
        r"\begin{tabular}{@{}llcccc@{}}",
        r"\toprule",
        r"\textbf{Sweep} & \textbf{Setting} & \textbf{$D$} & \textbf{$J_{\mathrm{term}}$} & \textbf{$J_{\mathrm{full}}$} & \textbf{Margin $J{-}D$} \\",
        r"\midrule",
    ]
    for row in d["q_cap_sweep"]:
        lines.append(f"$q$ ceiling & $q={row['q_cap']:.2f}$ & {row['D']:.4f} & {row['J_term']:.4f} & {row['J_full']:.4f} & ${row['margin']:+.4f}$ \\\\")
    lines.append(r"\midrule")
    for row in d["gamma0_sweep_db"]:
        lines.append(f"MCS $\\gamma_{{\\mathrm{{th}}}}$ & ${row['gamma0_db']:.2f}$ dB & {row['D']:.4f} & {row['J_term']:.4f} & {row['J_full']:.4f} & ${row['margin']:+.4f}$ \\\\")
    lines.append(r"\midrule")
    for row in d["rx_age_sweep_ms"]:
        lines.append(f"RX age & ${row['rx_age_ms']:.0f}$ ms & {row['D']:.4f} & {row['J_term']:.4f} & {row['J_full']:.4f} & ${row['margin']:+.4f}$ \\\\")
    lines.append(r"\midrule")
    for row in d["relay_queue_sweep_bytes"]:
        lines.append(f"Relay queue & ${row['relay_q_bytes']:.0f}$ B & {row['D']:.4f} & {row['J_term']:.4f} & {row['J_full']:.4f} & ${row['margin']:+.4f}$ \\\\")
    lines += [r"\bottomrule", r"\end{tabular}}", r"\end{table}"]
    return "\n".join(lines)


def main():
    tex = r"""\documentclass[journal]{IEEEtran}

\usepackage{amsmath,amssymb,amsfonts,amsthm}
\usepackage{graphicx}
\usepackage{xcolor}
\usepackage{booktabs}
\usepackage{array}
\usepackage{multirow}
\usepackage{url}
\usepackage{hyperref}

\hypersetup{
  colorlinks=true,
  linkcolor=blue!60!black,
  citecolor=blue!60!black,
  urlcolor=blue!60!black,
  pdftitle={Technical Supplement: Bi-RSR Receiver-Informed Cross-Layer Routing for NR-V2X Mode 2},
  pdfauthor={Vahid Fooladi}
}

\newtheorem{proposition}{Proposition}
\newtheorem{corollary}{Corollary}
\renewcommand{\thefigure}{S\arabic{figure}}
\renewcommand{\thetable}{S\arabic{table}}

\newcommand{\Reff}{R_{\mathrm{eff}}}
\newcommand{\ECDF}{E_{\mathrm{CDF}}}

\begin{document}

\title{Technical Supplement for ``Bi-RSR: Receiver-Informed Cross-Layer Routing for Deadline-Constrained Multihop NR-V2X Mode~2''}

\author{Vahid~Fooladi%
\thanks{V.~Fooladi is with the Department of Electrical and Computer Engineering, Tarbiat Modares University, Tehran 14116, Iran (e-mail: v.fooladi@modares.ac.ir; ORCID: 0009-0005-5597-0041).}}

\maketitle

\noindent This Technical Supplement provides complete parameter provenance, simulator and upstream-patch documentation, full mathematical proofs with standalone C++17 verification records, wire-format specifications, exact comparator formulas, realization-to-seed mappings, complete paired statistical tables, calibration-overlap sensitivity checks, weak-link and outcome-accounting diagnostics, individual $n=2$ sensitivity outputs, and portable verification instructions accompanying the main IEEE IoTJ manuscript.

% =============================================================================
\section{Complete Parameter Specification and Offline Provenance}
% =============================================================================
All parameters of the evaluated \mbox{Bi-RSR} kernel (\texttt{src/birsr/examples/birsr-iotj-kernel.h}) fall into four provenance groups:
\begin{enumerate}
\item \textbf{Group~A (Simulator / Radio Settings):} MCS~14 $50\%$-BLER threshold $\gamma_{\mathrm{th}} = 9.15$~dB from \texttt{ns3::NrEesmIrT1}, HARQ attempt cap $A = 5$, Mode~2 selection window $[T_1, T_2] = [2, 33]$ slots ($[0.5, 8.25]$~ms at $60$~kHz SCS, $\mu=2$, $0.25$~ms/slot), $100$~ms sensing window, $10$~dBm TX power, and $64$~KB RLC UM buffer.
\item \textbf{Group~B (Model Design Parameters):} Discrete bin width $\Delta = 2.0$~ms, horizon $B_{\max} = 60$ bins ($120$~ms), tail cap $K_{\max} = 8$ hops, effective single-hop reach $\Reff = \min(R_{\mathrm{env}}, R_{\mathrm{ref}}) \in \{95, 170\}$~m ($R_{\mathrm{ref}} = 200$~m), predictor TB normalization scale $Q_{\mathrm{tb}} = 480$~B (matching the $400$~B application payload plus IPv4/UDP and multihop headers, not a fixed 10-RB MCS~14 TBS), HARQ retry spacing $\tau_{\mathrm{harq}} = 3.5$~ms (PSFCH period $4$ slots $= 1.0$~ms plus processing/grant turnaround), path-loss priors $(\gamma_{\mathrm{ref}}, \eta_{\mathrm{pl}}) = (11.0\text{ dB}, 3.0)$ urban and $(16.0\text{ dB}, 2.2)$ highway with $d_{\min}=10$~m, $d_0=100$~m, and continuation/menu design scalars $(\rho_0, \lambda_{\mathrm{cap}}, \zeta_{\mathrm{tail}}, \theta_{\mathrm{dir}}, \delta_{\mathrm{prog}}) = (0.25, 2.0, 0.85, 1.8, 1.0\text{ m})$.
\item \textbf{Group~C (Empirically Selected / Development-Stage Tuning):} Mode~2 survival ceiling $q = 0.88$, saturation knees $\kappa_{\mathrm{ra}} = 0.55$, $\kappa_{\mathrm{busy}} = 0.35$, contention slopes $(c_1, c_2, c_3) = (0.35, 0.35, 0.25)$, virtual frontier SINR $\gamma_{\mathrm{vf}} \in \{14.5, 16.5\}$~dB and freshness $\omega_{\mathrm{vf}} = 0.65$, exponential aging constants $(\tau_{\mathrm{rx}}, \tau_{\mathrm{ra}}, \tau_{\mathrm{tx}}) = (500, 300, 250)$~ms, dispersion and HARQ-IR parameters $(\sigma_0, \sigma_{\mathrm{age}}, \eta_{\mathrm{ir}}) = (3.8\text{ dB}, 2.8\text{ dB}, 0.70)$, reciprocal/unverified offsets $(\delta_{\mathrm{asym}}, \zeta_{\mathrm{rev}}, \delta_{\mathrm{unv}}) = (2.0\text{ dB}, 0.75, 4.5/0.5\text{ dB})$, empirical fusion weights $\bar{w} \in \{0.55, 0.25, 0.15\}$ (unicast ACK / hop-1 beacon / hop-2 beacon), ACK-to-beacon mix $w_{\mathrm{ack}} = 0.75$, lift exponents $\nu \in \{0.40, 0.55\}$, access-delay coefficients $(\tau_{\mathrm{ra},0..3}) = (2.5, 2.5, 4.0, 3.0)$~ms, and backlog coefficients $(\tau_{\mathrm{tb}}, c_{\mathrm{hol}}, \lambda_q, \lambda_h, \lambda_{\mathrm{tot}}) = (5.0\text{ ms/TB}, 0.65, 0.10, 0.015\text{ ms}^{-1}, 0.25)$.
\item \textbf{Group~D (Numerical and Computational Bounds):} $[s_{\min}, s_{\max}] = [0.30, 0.90]$, $[\underline{p}, \overline{p}] = [0.02, 0.98]$, zero-mass tolerance $\tau_{\mathrm{tol}} = 10^{-9}$, tie tolerances $(\tau_{\mathrm{tie}}, \tau_d) = (10^{-9}, 10^{-6}\text{ m})$, and second-hop menu cap $M_2 = 5$.
\end{enumerate}

\emph{Development-Stage Provenance Record:} Prior development archives preserve (i) an 18-budget discrete policy coordinate search on separate development seeds ($63301$, $63302$; \texttt{configs/dev\_policy\_search\_r6.json}) that screened high-level dissemination knobs (neighbor capacity, topology depth, beacon cadence), and (ii) final development validation on excluded seeds $63621$ (highway) and $63622$ (urban) comprising $14$ smoke runs and $166$ validation runs. No automated gradient optimizer or exhaustive grid search over kernel coefficients was performed; all Group~C coefficients were fixed prior to executing all 192 evaluation runs. Table~\ref{tab:s_offline_sens} summarizes the independent offline analytical sensitivity sweep of the exact C++ kernel on the canonical 3-node decision example (zero network simulations; reproduced via \texttt{tests/kernel\_sensitivity\_offline.py}).

__OFFLINE_SENS__

% =============================================================================
\section{Simulator Details, Upstream Patches, and Accounting}
% =============================================================================
All 192 runs executed on one shared compiled build of \texttt{ns-3.42} (base commit \texttt{c90c13b8310a}) and \texttt{5G-LENA} \texttt{contrib/nr} (base commit \texttt{c379a4c25df4}; full 40-character hashes in \texttt{configs/upstream\_verification.json}) with exactly \textbf{15 modified upstream files} captured verbatim in \texttt{patches/ns3-lte-rlc-um.patch} (2 files) and \texttt{patches/5glena-nr-sl-mode2.patch} (13 files):
\begin{itemize}
\item \texttt{src/lte/model/lte-rlc-um.\{h,cc\}} ($+11/-1$ lines): adds static passive admission trace \texttt{m\_birsrSlAdmission} inside \texttt{DoTransmitNrSlPdcpPdu} without altering UM buffering or reordering logic (\texttt{ReorderingTimer} default $= 100$~ms).
\item \texttt{nr-sl-ue-mac-scheduler-fixed-mcs.\{h,cc\}} ($+162/-375$ lines, under \texttt{contrib/nr/model/}): tracks and prunes pending Mode~2 grants (\texttt{TrackPending}, \texttt{PrunePending}, \texttt{FilterTxOpportunities}) to prevent overlapping multi-destination grant corruption.
\item \texttt{contrib/nr/model/nr-sl-ue-mac.\{h,cc\}} ($+204/-126$ lines) and \texttt{nr-sl-ue-mac-harq.\{h,cc\}} ($+65/-30$ lines): preserves Mode~2 HARQ/PSFCH state across concurrent unicast/broadcast bearers and exports passive traces (\texttt{BirSrReservation}, \texttt{BirSrFeedbackDecision}, \texttt{BirSrGrantIssued}, \texttt{BirSrSensingRx}, \texttt{BirSrBsr}, \texttt{BirSrHarqEnqueue}, \texttt{BirSrFlush}).
\item \texttt{contrib/nr/model/nr-spectrum-phy.\{h,cc\}}, \texttt{nr-ue-phy.\{h,cc\}}, \texttt{nr-phy.cc}, \texttt{nr-phy-mac-common.h}, \texttt{nr-sl-phy-mac-common.h} ($+253/-86$ lines): fixes sidelink half-duplex multi-signal edge cases and exports passive RF/control/PSFCH traces (\texttt{BirSrSlRfTx}, \texttt{BirSrSlCtrlTx}, \texttt{BirSrSlFeedbackTx}, \texttt{BirSrRxEligibility}).
\end{itemize}

\emph{Accounting and Implementation Nuances:} (1) At $40$~MHz / $60$~kHz SCS, \texttt{GetRbNum()} returns $53$ RBs (with fallback to $53$ if $<10$; TS~38.101-1 Table~5.3.2-1 specifies $51$ RBs), yielding $5\times 10 = 50$ usable RBs and denominator $50 \times 20\times 10^9 \times (9/20) = 4.5\times 10^{11}$~RB$\cdot$ns. (2) \emph{Recorded Transmission Load} sums PSCCH+PSSCH RB$\cdot$ns across concurrent transmissions and excludes \texttt{BirSrSlFeedbackTx} (PSFCH). (3) \emph{Residual Undelivered} equals $100\% - (\text{Timely} + \text{Late} + \text{Expired} + \text{NoRoute} + \text{HopCap} + \text{RlcRej} + \text{SockRej})$. (4) In \texttt{birsr-iotj-kernel.h}, \texttt{TailTable::eval} (invoked by the \emph{One hop} ablation) uses geometric interpolation $C_{k_0}^{1-f} C_{k_1}^f$ for $\rho \ge 1$, whereas \texttt{evaluateRhrCandidate} (used by full \mbox{Bi-RSR} and 2-hop ablations) uses arithmetic interpolation $(1-f)C_{k_0} + fC_{k_1}$.

% =============================================================================
\section{Full Proofs and Standalone C++17 Verification}
% =============================================================================

\subsection{Complete Proof of Proposition~1}
\emph{Part (a) (Fixed-Kernel Slack Monotonicity):} Let $K_{\mathrm{typ}}(j) \ge 0$ be the fixed nominal hop kernel. By definition, $C_0(u) \equiv 1$ is nondecreasing in $u \in \{0,\dots,B_{\max}\}$. Assuming $C_{k-1}(\cdot)$ is nondecreasing, for any $u < B_{\max}$,
\begin{align*}
C_k(u{+}1) - C_k(u) &= K_{\mathrm{typ}}(u{+}1)C_{k-1}(0) \\
&\quad + \sum_{j=0}^{u} K_{\mathrm{typ}}(j)\Delta C_{k-1}(u{-}j) \ge 0,
\end{align*}
where $\Delta C_{k-1}(m) := C_{k-1}(m{+}1) - C_{k-1}(m) \ge 0$.
Hence every $C_k(u)$ is nondecreasing in $u$. Because $\psi, \zeta_{\mathrm{tail}} \ge 0$, $x \mapsto x^{\rho}$ is nondecreasing on $[0,1]$ for $\rho > 0$, and both arithmetic and geometric convex combinations preserve monotonicity, $\tilde{C}_w(u)$ is nondecreasing in $u$ for every $w \in \mathcal{W}_v$. For fixed nonnegative kernels $K_{uv}, K_{vw}$, increasing $b$ to $b{+}1$ adds nonnegative boundary terms ($i{+}j=b{+}1$) and replaces $\tilde{C}_w(b{-}i{-}j)$ by $\tilde{C}_w(b{+}1{-}i{-}j) \ge \tilde{C}_w(b{-}i{-}j)$; therefore $D(b{+}1) \ge D(b)$ and $J_w(v; b{+}1) \ge J_w(v; b)$ for all $w$, so $J(v; b{+}1) = \max_w J_w(v; b{+}1) \ge J(v; b)$. (As verified in \texttt{tests/verify\_math\_checks.cpp}, when $\delta_{\mathrm{extra}} = \bar{d}_{uv}(b)$ varies with $b$, admitting a later HARQ attempt raises $\bar{d}_{uv}$ from $3.08151470$~ms at $b=3$ to $3.10784900$~ms at $b=4$, showing why fixed kernels are essential.)

\emph{Part (b) (Strict Sub-Reach Decrease and AM--GM Gap):} On $0 < d < (1-\rho_0)\Reff$, $\rho(d) = \rho_0 + d/\Reff \in (\rho_0, 1)$, so if $\tau_{\mathrm{tol}} < C_1(u) < 1$ and $r_h \ge 1$, then $\psi(r_h, \rho) = 1$ and $\frac{\partial}{\partial d}[C_1(u)]^{\rho(d)} = \Reff^{-1}[C_1(u)]^{\rho(d)}\ln C_1(u) < 0$. For $d \ge (1-\rho_0)\Reff$ ($\rho \ge 1$), increasing $d$ strictly increases $f = \rho - k_0$ within each interval $(k_0, k_0{+}1)$; when $C_{k_0}(u) > C_{k_1}(u) > \tau_{\mathrm{tol}}$, both $(1-f)C_{k_0} + fC_{k_1}$ and $C_{k_0}^{1-f}C_{k_1}^f$ strictly decrease in $f$, and by the weighted AM--GM inequality, $C_{k_0}^{1-f}C_{k_1}^f < (1-f)C_{k_0} + fC_{k_1}$ strictly for $f \in (0,1)$ (verified numerically at $\rho=1.5, u=20$: $C_{\mathrm{geom}} = 0.81560255 < C_{\mathrm{arith}} = 0.81748577$).

\emph{Part (c) (Exact Direct-vs-Relay Condition and $q^2$ Ceiling):} Since $\tilde{C}_w(u) \le 1$, $K_{vw}(j) = 0$ for $j < a_{vw}$, and $\sum_{j \ge 0} K_{vw}(j) \le q$, every $w \in \mathcal{W}_v$ satisfies
\begin{align*}
J_w(v) &= \sum_{i=0}^{b - a_{vw}} K_{uv}(i) \sum_{j=a_{vw}}^{b-i} K_{vw}(j) \tilde{C}_w(b{-}i{-}j) \\
&\le q \sum_{i=0}^{b - a_{vw}} K_{uv}(i) \le q \sum_{i=0}^{b - a_v} K_{uv}(i) \le q^2,
\end{align*}
where the sum is empty (hence $J(v)=0$) if $b < a_{uv} + a_v$. Because fractional bin-splitting puts mass at $\lfloor d_m/\Delta \rfloor$, $a_{xy} \ge \lfloor d_{\mathrm{ra},xy}/\Delta \rfloor$, giving sufficient infeasibility condition $b < \lfloor d_{\mathrm{ra},uv}/\Delta \rfloor + \min_w \lfloor d_{\mathrm{ra},vw}/\Delta \rfloor$ (verified: two $3$~ms hops at $b=2$ retain $0.17858754$ mass via bin $(1,1)$ because $a_{uv} = a_{vw} = 1$). Taking $\max_{w \in \mathcal{W}_v}$ establishes Eq.~(17) of the main manuscript ($q^2 = 0.7744$ at $q=0.88$).

\subsection{Complete Proof of Proposition~2 and Corollary~1}
For any fixed $w \in \mathcal{W}_v$, let $g_w(u) = \sum_{j=0}^{u} K_{vw}(j)\tilde{C}_w(u{-}j)$ for $u \in \{0,\dots,b\}$. Since $K_{vw} \ge 0$ and $\tilde{C}_w \in [0,1]$ is nondecreasing, $0 \le g_w(0) \le g_w(1) \le \dots \le g_w(b) \le \sum_{j=0}^{b} K_{vw}(j) \le q$. Writing $J_w(v) - J'_w(v) = T_1 + T_2 + T_3$ as in the main paper, let $S_1(t) = \sum_{i=0}^{t} (K_{uv}(i) - K'_{uv}(i))$ with $S_1(-1) = 0$. Discrete summation by parts yields
\begin{align*}
T_1 &= \sum_{i=0}^{b} \bigl(S_1(i) - S_1(i{-}1)\bigr) g_w(b{-}i) \\
&= S_1(b) g_w(0) + \sum_{t=0}^{b-1} S_1(t)\bigl[g_w(b{-}t) - g_w(b{-}t{-}1)\bigr].
\end{align*}
Because $g_w(0) \ge 0$ and every increment $g_w(b{-}t) - g_w(b{-}t{-}1) \ge 0$,
\begin{align*}
|T_1| &\le \max_{0\le t\le b}|S_1(t)|\Bigl(g_w(0){+}\sum_{t=0}^{b-1}[g_w(b{-}t){-}g_w(b{-}t{-}1)]\Bigr) \\
&= \ECDF(K_{uv}, K'_{uv})\, g_w(b) \le q\epsilon_{1,v}.
\end{align*}
Similarly, for each fixed $i \in \{0,\dots,b\}$ with $u_i = b - i$, let $S_2(t) = \sum_{j=0}^{t}(K_{vw}(j) - K'_{vw}(j))$. Summation by parts on the inner sum of $T_2$ gives
\begin{align*}
\Bigl|\sum_{j=0}^{u_i}\bigl(K_{vw}(j){-}K'_{vw}(j)\bigr)\tilde{C}_w(u_i{-}j)\Bigr|
&\le \ECDF(K_{vw}, K'_{vw})\tilde{C}_w(u_i) \\
&\le \epsilon_{2,v},
\end{align*}
and multiplying by $K'_{uv}(i) \ge 0$ and summing over $i$ yields $|T_2| \le \bigl(\sum_{i=0}^{b} K'_{uv}(i)\bigr)\epsilon_{2,v} \le q\epsilon_{2,v}$. Finally, $|T_3| \le \bigl(\sum_{i+j\le b} K'_{uv}(i)K'_{vw}(j)\bigr)\epsilon_{C,v} \le q^2\epsilon_{C,v}$. Combining $|T_1|+|T_2|+|T_3|$ over all $w \in \mathcal{W}_v$ and using $|\max_w J_w - \max_w J'_w| \le \max_w |J_w - J'_w|$ completes Proposition~2. Corollary~1 follows immediately since $J'(v^*) - J'(v) \ge (J(v^*) - \Delta_{v^*}) - (J(v) + \Delta_v) > \tau_{\mathrm{tie}}$.

\emph{Standalone C++17 Verification Log (\texttt{tests/verify\_math\_checks.cpp}, GCC \texttt{-std=c++17 -O2 -Wall -Wextra}, 0 warnings):}
\begin{itemize}
\item \texttt{[PASS 1]} Wire formats exact: beacon $= 24 + 4n + 14p$ ($46$~B for $n=2, p=1$), data header $= 38 + 2|V_p|$ ($42$~B for $|V_p|=2$), sentinels $-128$ (SINR) and $255$ (fractions).
\item \texttt{[PASS 2]} Prop.~1 checks: 2-hop $3$~ms convolution at $b=2$ $= 0.17858754$; truncated mean shift $3.08151470 \to 3.10784900$~ms ($b=3 \to 4$); $C_{\mathrm{geom}}/C_{\mathrm{arith}} = 0.81560255/0.81748577$; canonical 3-node example $D = 0.37328244$, $J_{\mathrm{term}} = 0.07108052$, $J_{\mathrm{full}} = 0.71166830$, margin $= 0.33838586 > (1+2q)(0.12) = 0.33120000$.
\item \texttt{[PASS 3]} Prop.~2 \& Cor.~1 over $1{,}000$ random perturbed instances: \textbf{0 violations}, $\max |J-J'|/\Delta_{\mathrm{CDF}} = 0.96127356$, $\max |J-J'|/\Delta_{\ell_1} = 0.93767788$, $548/548$ decisive Corollary~1 pairs preserved.
\end{itemize}

% =============================================================================
\section{Wire Serialization and Aging Specification}
% =============================================================================
Table~\ref{tab:s_wire} gives the exact byte-level wire layout verified against \texttt{src/birsr/examples/birsr-iotj-proto.h}. Queue bytes are quantized to nearest $16$~B via \texttt{(ownQBytes + 8) / 16}; SINR uses $0.5$~dB steps in $[-63.5, +63.5]$~dB with sentinel $-128$; percentages use $1\%$ steps in $[0,100]$ with sentinel $255$. Direct beacon reception stamps \texttt{lastDirectBeaconNs = nowNs}; service state carries origin timestamp \texttt{min(nowNs, stampMs * 1e6)}; heard-neighbor testimonies stamp \texttt{nowNs} on receipt and expire after $T_{\mathrm{link}} = 1000$~ms ($T_{\mathrm{svc}} = 1000$~ms, $T_{\mathrm{dest}} = 4000$~ms).

\begin{table}[t]
\centering
\caption{Exact Wire Layout of Periodic Beacon and Unicast Data Header}
\label{tab:s_wire}
\scriptsize
\setlength{\tabcolsep}{2.6pt}
\resizebox{\columnwidth}{!}{%
\begin{tabular}{@{}llcl@{}}
\toprule
\textbf{Frame} & \textbf{Section} & \textbf{Bytes} & \textbf{Fields & Encoding} \\
\midrule
Beacon & Base + Kin. & $19$ & magic(2), sender(2), stampMs(4), $n$(1), $p$(1), $x,y,v_x,v_y$(8), flags(1) \\
Beacon & Service (opt.) & $5$ & $Q_{/16}$(2, nearest 16~B), HoL(1, cap 255~ms), RA(1), busy(1) \\
Beacon & Heard nbr ($n$) & $4n$ & nbrID(2), sinrQ(1, $0.5$~dB, $-128$), okPct(1, $1\%$, $255$) \\
Beacon & Remote pos ($p$) & $14p$ & node(2), $x,y,v_x,v_y$(8), ageMs(2), depth/flags(1), pad(1) \\
\midrule
Data & Fixed hdr & $38$ & magic(2), pktID(8), genNs(8), dlNs(8), src/dst/prev/next(8), caps/fg/$|V_p|$(4) \\
Data & Visited list & $2|V_p|$ & $|V_p| \in [2, 11]$ visited node IDs ($42$--$60$~B total header) \\
\bottomrule
\end{tabular}}
\end{table}

% =============================================================================
\section{Exact Comparator Formulations}
% =============================================================================
All comparators operate on the exact same eligible candidate pool $\mathcal{C}_u$ (positive-progress filter with fallback to all unvisited mutual neighbors). Let $p_1 = \text{\texttt{causalEtxProb}}(u,v)$ denote the causal link probability (clamped in $[0.08, 0.98]$ from ACK EWMA, or $0.5\times$RX-lifted $+ 0.5\times$SINR-CDF, or prior):
\begin{itemize}
\item \textbf{GEO} (minimizes score): $S(v) = d_{vz}$ (greedy progress inspired by GPSR without perimeter mode).
\item \textbf{MinHop} (minimizes score): $S(v) = 1000\hat{h}_v + 0.01 d_{vz}$, where $\hat{h}_z = 1$, $\hat{h}_v = \text{BFS}(v\to z) + 1$ if reachable over fresh directed edges, else $1 + \lceil d_{vz}/\Reff \rceil$.
\item \textbf{ETX-2H} (minimizes score): $S(z) = 1/p_1$; for $v \ne z$, $S(v) = 1/p_1 + E_{\mathrm{rem}}$, where $E_{\mathrm{rem}} = 1.15(d_{vz}/R_{\mathrm{etx}})$ ($R_{\mathrm{etx}} = 155/215$~m U/H), replaced by $\min(E_{\mathrm{rem}}+1.05, 1/p_2)$ if $h\ge 2$ and $(v,z)$ is verified or $d_{vz} \le 1.6 R_{\mathrm{etx}}$, else $\max(1.10, E_{\mathrm{rem}})$.
\item \textbf{RA-SINR} (minimizes score): let $\gamma_1$ be observed RX SINR (or prior) and $L(v) = 1/p_1 + 0.25[\gamma_{\mathrm{th}} + 4.0 - \gamma_1]_+$. Then $S(z) = L(z)$, and for $v \ne z$, $S(v) = L(v) + 1.8(1 - \mathrm{ra}_v) + 1.5\mathrm{busy}_v + 1.25\max(1, d_{vz}/\Reff)$ (with default $\mathrm{ra}_v=0.75, \mathrm{busy}_v=0.15$ when absent).
\item \textbf{2H-Ref} (Controlled Two-Hop Deadline Reference, maximizes score): identical to \mbox{Bi-RSR} with \texttt{useRxHop1 = true}, \texttt{useAck = true}, \texttt{use2Hop = true}, and \texttt{useRxHop2 = useRa = useTx = false}.
\end{itemize}

% =============================================================================
\section{Realization Mapping and Complete Paired Statistics}
% =============================================================================
Table~\ref{tab:s_realizations} lists all 12 realizations (U1--U6, H1--H6) and their SHA-256 digests. Tables~\ref{tab:s_mod_paired_u}--\ref{tab:s_abl_paired} report complete paired Holm--Bonferroni, exact sign-flip, Cohen's $d_z$, and LOO diagnostics across Moderate, Stress, and Ablation blocks.

__REALIZATIONS__

__MOD_PAIRED__

__STRESS_PAIRED__

__ABL_PAIRED__

% =============================================================================
\section{Calibration-Overlap Sensitivity, Weak-Link Avoidance, and Outcome Accounting}
% =============================================================================
Table~\ref{tab:s_calib} reports FG timely-delivery contrasts with and without the four realizations (U1, U2, H1, H2) whose $150$/$200$-UE parent traces appeared in early awareness-calibration diagnostics. Table~\ref{tab:s_weak} details $P_{\mathrm{weak}}$ and single-hop completion conditional on $<8$~dB vs.\ $\ge 8$~dB SINR across all Stress methods and ablations. Fig.~\ref{fig:s1_acc} plots complete terminal FG packet outcome accounting under Urban and Highway Stress, explicitly labeling \emph{Residual Undelivered}.

__CALIB__

__WEAK__

\begin{figure*}[t]
\centering
\includegraphics[width=0.96\textwidth]{../figures/figS1_outcome_accounting.pdf}
\caption{Terminal FG packet outcome accounting under (a) Urban Stress and (b) Highway Stress ($n=4$ realizations per environment). Residual Undelivered is computed by subtraction after explicit Timely, Late, Expired, No Route, Hop Cap, RLC Rejected, and Socket Rejected counters ($0.0\%$ Hop Cap and RLC/Socket Rejected across all Stress runs).}
\label{fig:s1_acc}
\end{figure*}

% =============================================================================
\section{Descriptive \texorpdfstring{$n=2$}{n=2} Sensitivity and Supplementary Reporting Tables}
% =============================================================================
Tables~\ref{tab:s_n2_sens} and~\ref{tab:s_voi} present every individual realization outcome on U1, U2, H1, H2 for matched deadline tightening ($50$ vs.\ $35$~ms at $3\times$ BG), RLC UM reordering-timer sensitivity ($20$ vs.\ $100$~ms), and the four supplementary reporting policies.

__N2__

% =============================================================================
\section{Portable Verification and Reproduction Commands}
% =============================================================================
All data-integrity, statistical, mathematical, figure-generation, and dry-run checks execute locally in under $15$~s from the root of \texttt{BiRSR-NR-V2X-Mode2}:
{\footnotesize
\begin{verbatim}
python3 scripts/verify_integrity.py
python3 scripts/analyze_results.py
g++ -std=c++17 -O2 -Wall -Wextra \
  -Isrc/birsr/examples \
  tests/verify_math_checks.cpp \
  -o /tmp/verify_math_checks
/tmp/verify_math_checks
python3 tests/kernel_sensitivity_offline.py
python3 scripts/generate_figures.py
python3 scripts/run_campaign.py  # dry-run
\end{verbatim}}
To rebuild the simulator binary from scratch, apply \texttt{patches/ns3-lte-rlc-um.patch} and \texttt{patches/5glena-nr-sl-mode2.patch} to upstream commits \texttt{c90c13b8} and \texttt{c379a4c2}, copy \texttt{src/birsr/} into \texttt{contrib/birsr/}, build \texttt{birsr-iotj}, and pass \texttt{--execute --ns3-binary <path>} to \texttt{scripts/run\_campaign.py}. As documented in \texttt{README.md}, a fresh clean-room rerun of the 192 network simulations was intentionally omitted during final packaging to keep all 192 original JSON outputs unmodified.

\end{document}
"""
    tex = tex.replace("__OFFLINE_SENS__", build_offline_sens_table())
    tex = tex.replace("__REALIZATIONS__", build_realization_table())
    tex = tex.replace("__MOD_PAIRED__", build_paired_table(
        "mod_main",
        r"Complete Paired Statistical Contrasts: Moderate Urban ($n=6$, $100$~ms FG, $1\times$ BG; Bi-RSR minus Comparator)",
        "tab:s_mod_paired_u",
        ["fg_timely", "bg_timely", "bg_p05", "bg_min", "combined_timely", "util_pct"],
        env_filter="urban",
    ) + "\n\n" + build_paired_table(
        "mod_main",
        r"Complete Paired Statistical Contrasts: Moderate Highway ($n=6$, $100$~ms FG, $1\times$ BG; Bi-RSR minus Comparator)",
        "tab:s_mod_paired_h",
        ["fg_timely", "bg_timely", "bg_p05", "bg_min", "combined_timely", "util_pct"],
        env_filter="highway",
    ))
    tex = tex.replace("__STRESS_PAIRED__", build_paired_table(
        "stress_main",
        r"Complete Paired Statistical Contrasts: Stress Urban ($n=4$, $50$~ms FG, $3\times$ BG; Bi-RSR minus Comparator)",
        "tab:s_stress_paired_u",
        ["fg_timely", "bg_timely", "bg_p05", "bg_min", "combined_timely", "util_pct"],
        env_filter="urban",
    ) + "\n\n" + build_paired_table(
        "stress_main",
        r"Complete Paired Statistical Contrasts: Stress Highway ($n=4$, $50$~ms FG, $3\times$ BG; Bi-RSR minus Comparator)",
        "tab:s_stress_paired_h",
        ["fg_timely", "bg_timely", "bg_p05", "bg_min", "combined_timely", "util_pct"],
        env_filter="highway",
    ))
    tex = tex.replace("__ABL_PAIRED__", build_paired_table(
        "stress_abl",
        r"Complete Paired Statistical Contrasts: Stress Component Ablations ($n=4$/env; Full Bi-RSR minus Ablated Variant)",
        "tab:s_abl_paired",
        ["fg_timely", "bg_timely", "bg_min", "p_weak_pct"],
    ))
    tex = tex.replace("__CALIB__", build_calib_table())
    tex = tex.replace("__WEAK__", build_weak_link_table())
    tex = tex.replace("__N2__", build_n2_tables())
    # Fix one minor LaTeX table escape in tab:s_wire
    tex = tex.replace("Fields & Encoding", "Fields \\& Encoding")
    out_p = SUPP_DIR / "supplement.tex"
    out_p.write_text(tex, encoding="utf-8")
    print(f"[SUPP TEX OK] Wrote {out_p} ({len(tex)} chars)")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""
Publication-quality vector figure generator for:
  "Bi-RSR: Receiver-Informed Cross-Layer Routing for Deadline-Constrained Multihop NR-V2X Mode 2"

Generates Figs. 1-5 (manuscript) and Fig. S1 (Technical Supplement) directly from
results/raw/ and results/processed/ as embedded-font vector PDFs plus 300-DPI PNG previews.
"""
import csv
import json
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.patches import FancyBboxPatch, FancyArrowPatch
import numpy as np

REPO_ROOT = Path(__file__).resolve().parent.parent
RAW_DIR = REPO_ROOT / "results/raw"
PROC_DIR = REPO_ROOT / "results/processed"
FIG_DIR = REPO_ROOT / "figures"
FIG_DIR.mkdir(parents=True, exist_ok=True)

# IEEE print-ready typography (8-9 pt effective print font at exact IEEE 7.16-in width)
plt.rcParams.update({
    "font.family": "serif",
    "font.serif": ["Times New Roman", "DejaVu Serif", "Liberation Serif"],
    "mathtext.fontset": "stix",
    "font.size": 8.5,
    "axes.titlesize": 8.8,
    "axes.labelsize": 8.4,
    "xtick.labelsize": 7.9,
    "ytick.labelsize": 7.9,
    "legend.fontsize": 7.8,
    "axes.linewidth": 0.8,
    "lines.linewidth": 1.35,
    "pdf.fonttype": 42,
    "ps.fonttype": 42,
    "savefig.bbox": "tight",
    "savefig.pad_inches": 0.04,
})

COLORS = {
    "BIRSR": "#0072B2",    # Deep blue
    "AMPAD": "#D55E00",    # Vermilion
    "ETX": "#009E73",      # Bluish green
    "RA_SINR": "#CC79A7",  # Reddish purple
    "MINHOP": "#E69F00",   # Orange-amber
    "GEO": "#4D4D4D",      # Dark neutral charcoal
    "urban": "#0072B2",
    "highway": "#D55E00",
}
DISPLAY = {
    "BIRSR": "Bi-RSR",
    "AMPAD": "2H-Ref",
    "ETX": "ETX-2H",
    "RA_SINR": "RA-SINR",
    "MINHOP": "MinHop",
    "GEO": "GEO",
    "BIRSR_NO_RX": "No RX",
    "BIRSR_1HOP": "One hop",
    "BIRSR_NO_RA": "No RA",
    "BIRSR_NO_TX": "No TX",
}
LSTYLES = {
    "BIRSR": "-",
    "AMPAD": "--",
    "ETX": "-.",
    "RA_SINR": ":",
    "MINHOP": (0, (4, 1.5, 1, 1.5)),
    "GEO": (0, (1.5, 1.2)),
}
MARKERS = {
    "BIRSR": "o",
    "AMPAD": "s",
    "ETX": "^",
    "RA_SINR": "D",
    "MINHOP": "v",
    "GEO": "X",
}


def save_fig(fig, stem: str):
    fig.savefig(FIG_DIR / f"{stem}.pdf", format="pdf")
    fig.savefig(FIG_DIR / f"{stem}.png", format="png", dpi=300)
    plt.close(fig)
    print(f"[FIG OK] {stem}.pdf / .png")


def load_csv(name: str):
    with (PROC_DIR / name).open() as f:
        return list(csv.DictReader(f))


def weighted_step_ecdf(flow_lists_by_realization):
    """Exact equal-realization-weighted step ECDF without smoothing."""
    n_w = len(flow_lists_by_realization)
    pts = []
    for flist in flow_lists_by_realization:
        m_w = len(flist)
        w = 1.0 / (n_w * m_w)
        for v in flist:
            pts.append((float(v), w))
    pts.sort(key=lambda t: t[0])
    xs = [0.0]
    ys = [0.0]
    cum = 0.0
    i = 0
    while i < len(pts):
        x = pts[i][0]
        while i < len(pts) and pts[i][0] == x:
            cum += pts[i][1]
            i += 1
        xs.append(x)
        ys.append(min(1.0, cum))
    if xs[-1] < 100.0:
        xs.append(100.0)
        ys.append(ys[-1])
    return np.array(xs), np.array(ys)


def extract_equal_weighted_ecdfs():
    with (REPO_ROOT / "scenarios/realization_key.csv").open() as f:
        key_rows = list(csv.DictReader(f))
    seeds_by_env = {"urban": [], "highway": []}
    for r in key_rows:
        seeds_by_env[r["environment"]].append(int(r["seed"]))

    out = {}
    for blk, n_env in [("mod_main", 6), ("stress_main", 4)]:
        out[blk] = {}
        for env in ["urban", "highway"]:
            out[blk][env] = {}
            for m in ["BIRSR", "AMPAD", "ETX", "RA_SINR", "MINHOP", "GEO"]:
                bg_lists, fg_lists = [], []
                for sd in seeds_by_env[env][:n_env]:
                    fp = RAW_DIR / blk / f"{blk}__{env}_{sd}__{m}__passive.json"
                    d = json.loads(fp.read_text())
                    bg_lists.append([100.0 * float(x) for x in d["fairness"]["bg_flow_rates"]])
                    fg_lists.append([100.0 * float(x) for x in d["fairness"]["fg_flow_rates"]])
                out[blk][env][m] = {
                    "bg_xy": weighted_step_ecdf(bg_lists),
                    "fg_xy": weighted_step_ecdf(fg_lists),
                    "bg_n_flows": sum(len(x) for x in bg_lists),
                    "fg_n_flows": sum(len(x) for x in fg_lists),
                    "n_realizations": n_env,
                }
    return out


# =============================================================================
# FIGURE 1: Bi-RSR Architecture, Directional Awareness & Decision Flow
# =============================================================================
def make_fig1():
    fig, (ax1, ax2) = plt.subplots(
        1, 2, figsize=(7.16, 3.45), gridspec_kw={"width_ratios": [1.02, 1.0], "wspace": 0.12}
    )

    # --- Panel (a): Spatial directional topology & virtual frontier ---
    ax1.set_xlim(0.0, 10.0)
    ax1.set_ylim(0.0, 6.6)
    ax1.axis("off")
    ax1.set_title("(a) Directional Topology & Virtual Frontier", pad=5, fontweight="bold", fontsize=8.4)

    road = FancyBboxPatch((0.12, 0.18), 9.76, 6.22, boxstyle="round,pad=0.04,rounding_size=0.22",
                          fc="#F8FAFC", ec="#CBD5E1", lw=0.85, zorder=0)
    ax1.add_patch(road)
    ax1.plot([0.28, 9.72], [3.05, 3.05], ls=(0, (6, 4)), lw=0.65, color="#CBD5E1", zorder=1)

    def draw_node(ax, cx, cy, w, h, fc, ec, tc, lbl, ls="-"):
        box = FancyBboxPatch((cx - w / 2, cy - h / 2), w, h,
                             boxstyle="round,pad=0.02,rounding_size=0.20",
                             fc=fc, ec=ec, lw=1.15, ls=ls, zorder=6)
        ax.add_patch(box)
        ax.text(cx, cy, lbl, ha="center", va="center", fontsize=7.0, color=tc,
                fontweight="bold", linespacing=1.15, zorder=7)

    draw_node(ax1, 1.12, 2.85, 1.32, 0.90, "#0072B2", "#0F172A", "white", "$u$\nSender")
    draw_node(ax1, 4.05, 4.45, 1.32, 0.90, "#009E73", "#0F172A", "white", "$v$\nRelay")
    draw_node(ax1, 7.05, 4.95, 1.38, 0.88, "#E69F00", "#0F172A", "#0F172A", "$w$\n2-Hop")
    draw_node(ax1, 7.05, 2.95, 1.50, 0.88, "#FFFFFF", "#0072B2", "#0072B2", "$*$\nFrontier", ls="--")
    draw_node(ax1, 9.02, 1.55, 1.28, 0.88, "#D55E00", "#0F172A", "white", "$z$\nDest.")

    lbl_bg = dict(fc="#F8FAFC", ec="none", pad=0.8, alpha=0.92)

    # Reverse RX + service beacon (v -> u, top arc)
    arr_rx = FancyArrowPatch((3.55, 4.94), (1.12, 3.34), connectionstyle="arc3,rad=0.28",
                             arrowstyle="-|>,head_length=4.2,head_width=2.5", color="#009E73", lw=1.2, ls="--", zorder=4)
    ax1.add_patch(arr_rx)
    ax1.text(2.45, 5.82, "Reverse RX + service beacon\n($\\gamma_{uv}, \\hat{p}_{uv}, Q_v, H_v, \\mathrm{RA}_v$)",
             ha="center", va="center", fontsize=6.7, color="#006B4E", bbox=lbl_bg, zorder=8)

    # Committed hop u -> v
    ax1.annotate("", xy=(3.36, 4.22), xytext=(1.80, 3.22),
                 arrowprops=dict(arrowstyle="-|>,head_length=0.45,head_width=0.28", color="#0072B2", lw=1.75), zorder=5)
    ax1.text(2.35, 3.82, "Hop 1 $K_{uv}$", ha="center", va="center", fontsize=6.6,
             color="#0072B2", fontweight="bold", rotation=31, bbox=lbl_bg, zorder=8)

    # Local PSFCH HARQ ACK feedback
    arr_ack = FancyArrowPatch((3.44, 3.96), (1.82, 2.90), connectionstyle="arc3,rad=-0.20",
                              arrowstyle="-|>,head_length=3.8,head_width=2.2", color="#64748B", lw=0.95, ls=":", zorder=4)
    ax1.add_patch(arr_ack)
    ax1.text(3.02, 3.04, "PSFCH ACK", ha="center", va="center", fontsize=6.4,
             color="#475569", bbox=lbl_bg, zorder=8)

    # Planned hop 2: v -> w
    ax1.annotate("", xy=(6.33, 4.86), xytext=(4.74, 4.58),
                 arrowprops=dict(arrowstyle="-|>,head_length=0.42,head_width=0.25", color="#B45309", lw=1.3), zorder=5)
    ax1.text(5.52, 5.14, "Planned $K_{vw}$", ha="center", va="center", fontsize=6.6,
             color="#92400E", bbox=lbl_bg, zorder=8)

    # Virtual frontier hop 2: v -> *
    ax1.annotate("", xy=(6.27, 3.22), xytext=(4.72, 4.06),
                 arrowprops=dict(arrowstyle="-|>,head_length=0.42,head_width=0.25", color="#0072B2", lw=1.15, ls="--"), zorder=5)
    ax1.text(5.55, 3.88, "Virtual $R_{\\mathrm{eff}}$", ha="center", va="center", fontsize=6.5,
             color="#0072B2", rotation=-26, bbox=lbl_bg, zorder=8)

    # Statistical continuation to z
    ax1.annotate("", xy=(8.84, 2.02), xytext=(7.62, 4.50),
                 arrowprops=dict(arrowstyle="-|>,head_length=0.40,head_width=0.23", color="#D55E00", lw=1.1, ls=":"), zorder=4)
    ax1.annotate("", xy=(8.38, 1.82), xytext=(7.80, 2.62),
                 arrowprops=dict(arrowstyle="-|>,head_length=0.40,head_width=0.23", color="#D55E00", lw=1.1, ls=":"), zorder=4)
    ax1.text(8.85, 3.65, "Tail\n$C(d_{wz},\\cdot)$", ha="center", va="center", fontsize=6.7,
             color="#B24A00", fontweight="bold", bbox=lbl_bg, zorder=8)

    # Weak direct link u -> z
    ax1.annotate("", xy=(8.34, 1.56), xytext=(1.80, 2.58),
                 arrowprops=dict(arrowstyle="-|>,head_length=0.42,head_width=0.25", color="#64748B", lw=1.15, ls=(0, (3, 2))), zorder=3)
    ax1.text(4.65, 1.66, "Direct $D=\\sum_{i\\leq b} K_{uz}(i)$ (bypassed if weak)",
             ha="center", va="center", fontsize=6.6, color="#475569", bbox=lbl_bg, zorder=8)

    # Compact 2-line footer cleanly inside box
    ax1.text(5.00, 0.65, "Online replanning at each relay $v$ with fresh Mode 2 state;\npacket visited-set prevents routing loops",
             ha="center", va="center", fontsize=6.3, style="italic", color="#334155", linespacing=1.2)

    # --- Panel (b): Modular per-hop cross-layer pipeline ---
    ax2.set_xlim(0.0, 10.0)
    ax2.set_ylim(0.0, 6.6)
    ax2.axis("off")
    ax2.set_title("(b) Causal Observation Fusion & Scoring", pad=5, fontweight="bold", fontsize=8.4)

    boxes = [
        (0.08, 5.08, 9.84, 1.24, "#EFF6FF", "#0072B2",
         "1. Causal Inputs (5 Hz Beacon: $24{+}4n{+}14p \\leq 264$ B)\n"
         "RX SINR/decode $\\cdot$ Local ACK $\\cdot$ RLC $Q,H$ $\\cdot$ Mode 2 RA"),
        (0.08, 3.50, 9.84, 1.22, "#ECFDF5", "#009E73",
         "2. Exponential Aging & Service Kernel ($\\Delta{=}2$ ms)\n"
         "Decay to priors ($\\tau_{\\mathrm{rx}},\\tau_{\\mathrm{ra}},\\tau_{\\mathrm{tx}}$) $\\rightarrow$ $K_{uv}, K_{vw}$ ($A$ trials)"),
        (0.08, 1.88, 9.84, 1.26, "#FFF7ED", "#D55E00",
         "3. Two-Hop Convolution + Statistical Continuation\n"
         "$J(v)=\\max_{w\\in\\mathcal{W}_v}\\sum_{i+j\\leq b} K_{uv}(i)K_{vw}(j)C(d_{wz},h{-}2,b{-}i{-}j)$"),
        (0.08, 0.28, 9.84, 1.22, "#F8FAFC", "#334155",
         "4. Next-Hop Selection & Forwarding (Hdr: $38{+}2v$ B)\n"
         "$v^*=\\arg\\max_v J(v)$ (tie $10^{-9}$) $\\rightarrow$ Mode 2 MAC grant"),
    ]
    for x, y, w, h, fc, ec, txt in boxes:
        rect = FancyBboxPatch((x, y), w, h, boxstyle="round,pad=0.02,rounding_size=0.18",
                              fc=fc, ec=ec, lw=1.05, zorder=3)
        ax2.add_patch(rect)
        ax2.text(x + w / 2, y + h / 2, txt, ha="center", va="center", fontsize=6.75,
                 color="#0F172A", linespacing=1.35, zorder=4)

    for y_top, y_bot in [(5.04, 4.76), (3.46, 3.18), (1.84, 1.54)]:
        ax2.annotate("", xy=(5.0, y_bot), xytext=(5.0, y_top),
                     arrowprops=dict(arrowstyle="-|>,head_length=0.42,head_width=0.25", color="#475569", lw=1.2), zorder=5)

    save_fig(fig, "fig1_architecture")


# =============================================================================
# FIGURE 2: Real Unsmoothed Step-Function ECDFs (Equal-Weight Realizations)
# =============================================================================
def make_fig2():
    ecdfs = extract_equal_weighted_ecdfs()
    fig, axes = plt.subplots(2, 2, figsize=(7.16, 4.55), sharex=True, sharey=True)
    panels = [
        (axes[0, 0], "mod_main", "urban", "bg", "(a) Urban Moderate — BG Flows ($n=6, M=95$)"),
        (axes[0, 1], "stress_main", "urban", "bg", "(b) Urban Stress — BG Flows ($n=4, M=63$)"),
        (axes[1, 0], "stress_main", "urban", "fg", "(c) Urban Stress — FG Flows ($n=4, M=64$)"),
        (axes[1, 1], "stress_main", "highway", "bg", "(d) Highway Stress — BG Flows ($n=4, M=64$)"),
    ]
    order = ["BIRSR", "AMPAD", "ETX", "RA_SINR", "MINHOP", "GEO"]

    for ax, blk, env, cls, title in panels:
        ax.axhline(0.05, color="#94A3B8", ls=":", lw=0.85, zorder=1)
        ax.text(98.5, 0.068, "5th pct", ha="right", va="bottom", fontsize=7.2, color="#64748B")
        for m in order:
            xs, ys = ecdfs[blk][env][m][f"{cls}_xy"]
            lw = 1.9 if m == "BIRSR" else 1.25
            z = 6 if m == "BIRSR" else 3
            ax.step(xs, ys, where="post", color=COLORS[m], ls=LSTYLES[m], lw=lw, label=DISPLAY[m], zorder=z)
            for q in [0.15, 0.50, 0.85]:
                idx = int(np.searchsorted(ys, q))
                if 0 < idx < len(xs):
                    ax.plot(xs[idx], ys[idx], marker=MARKERS[m], ms=3.5, color=COLORS[m],
                            mfc="white" if m != "BIRSR" else COLORS[m], mew=0.9, zorder=z + 1)
        ax.set_title(title, pad=4, fontweight="bold")
        ax.set_xlim(0, 100)
        ax.set_ylim(0, 1.02)
        ax.grid(True, ls=":", lw=0.5, alpha=0.55)
        ax.spines["top"].set_visible(False)
        ax.spines["right"].set_visible(False)

    axes[1, 0].set_xlabel("Per-Flow Timely Delivery Ratio (%)")
    axes[1, 1].set_xlabel("Per-Flow Timely Delivery Ratio (%)")
    axes[0, 0].set_ylabel("Empirical CDF")
    axes[1, 0].set_ylabel("Empirical CDF")

    handles, labels = axes[0, 0].get_legend_handles_labels()
    fig.legend(handles, labels, loc="upper center", bbox_to_anchor=(0.5, 1.015),
               ncol=6, frameon=False, handlelength=2.2, columnspacing=1.2)
    fig.tight_layout(rect=[0, 0, 1, 0.94], h_pad=1.2, w_pad=0.9)
    save_fig(fig, "fig2_ecdf_flows")


# =============================================================================
# FIGURE 3: Paired FG Timely Differences vs. 2H-Ref and ETX-2H
# =============================================================================
def make_fig3():
    paired = load_csv("paired_tests_holm.csv")
    lookup = {(r["block"], r["env"], r["metric"], r["comparator"]): r for r in paired}

    regimes = [
        ("mod_main", "urban", "Urban Mod.\n($n=6$)"),
        ("mod_main", "highway", "Highway Mod.\n($n=6$)"),
        ("stress_main", "urban", "Urban Stress\n($n=4$)"),
        ("stress_main", "highway", "Highway Stress\n($n=4$)"),
    ]

    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(7.16, 3.10), sharey=True)
    panels = [
        (ax1, "AMPAD", "(a) Bi-RSR minus 2H-Ref (pp)"),
        (ax2, "ETX", "(b) Bi-RSR minus ETX-2H (pp)"),
    ]

    y_pos = np.arange(len(regimes))[::-1]
    for ax, comp, title in panels:
        ax.axvline(0.0, color="#64748B", ls="--", lw=0.9, zorder=1)
        for idx, (blk, env, _) in enumerate(regimes):
            y = y_pos[idx]
            r = lookup[(blk, env, "fg_timely", comp)]
            mean = float(r["diff_mean"])
            lo = float(r["ci95_lo"])
            hi = float(r["ci95_hi"])
            ph = float(r["p_holm"])
            pts = json.loads(r["per_realization_diffs"])
            col = COLORS[env]

            ax.plot([lo, hi], [y, y], color=col, lw=1.7, zorder=3)
            ax.plot([lo, lo], [y - 0.11, y + 0.11], color=col, lw=1.2, zorder=3)
            ax.plot([hi, hi], [y - 0.11, y + 0.11], color=col, lw=1.2, zorder=3)

            offsets = np.linspace(-0.15, 0.15, len(pts))
            for pt, dy in zip(pts, offsets):
                ax.scatter(pt, y + dy, s=22, color=col, alpha=0.58,
                           facecolors=col if env == "urban" else "white",
                           edgecolors=col, linewidths=0.95, zorder=4)

            ax.scatter(mean, y, marker="D", s=38, color=col, edgecolors="#0F172A", linewidths=0.8, zorder=5)

            if ph < 0.001:
                p_str = "$p_H<0.001^*$"
            elif ph < 0.05:
                p_str = f"$p_H={ph:.3f}^*$"
            else:
                p_str = f"$p_H={ph:.2f}$"
            ax.text(mean, y + 0.25, f"{mean:+.2f} pp ({p_str})",
                    ha="center", va="bottom", fontsize=7.3, color="#0F172A",
                    fontweight="bold" if ph < 0.05 else "normal")

        ax.set_title(title, pad=6, fontweight="bold")
        ax.set_xlabel("Paired Difference $\\Delta_{\\mathrm{FG}}$ (pp)")
        ax.grid(True, axis="x", ls=":", lw=0.5, alpha=0.6)
        ax.spines["top"].set_visible(False)
        ax.spines["right"].set_visible(False)
        ax.set_ylim(-0.55, len(regimes) - 0.22)

    ax1.set_xlim(-3.4, 8.6)
    ax2.set_xlim(-1.6, 8.6)
    ax1.set_yticks(y_pos)
    ax1.set_yticklabels([r[2] for r in regimes])

    leg_handles = [
        plt.Line2D([0], [0], marker="o", color="w", markerfacecolor=COLORS["urban"], markeredgecolor=COLORS["urban"], ms=5, label="Urban realization"),
        plt.Line2D([0], [0], marker="o", color="w", markerfacecolor="white", markeredgecolor=COLORS["highway"], ms=5, label="Highway realization"),
        plt.Line2D([0], [0], marker="D", color="w", markerfacecolor="#334155", markeredgecolor="#0F172A", ms=5.5, label="Paired mean + marginal 95% $t$-CI"),
    ]
    fig.legend(handles=leg_handles, loc="upper center", bbox_to_anchor=(0.5, 1.02), ncol=3, frameon=False)
    fig.tight_layout(rect=[0, 0, 1, 0.93], w_pad=1.2)
    save_fig(fig, "fig3_paired_gains")


# =============================================================================
# FIGURE 4: Stress Operating Trade-offs, Ablations, and Weak-Link Avoidance
# =============================================================================
def make_fig4():
    summ = load_csv("summary_tables.csv")
    paired = load_csv("paired_tests_holm.csv")
    weak = load_csv("weak_link_avoidance.csv")
    s_map = {(r["block"], r["env"], r["method"]): r for r in summ}
    p_map = {(r["block"], r["env"], r["metric"], r["comparator"]): r for r in paired}
    w_map = {(r["block"], r["env"], r["method"]): r for r in weak}

    fig = plt.figure(figsize=(7.16, 5.40))
    gs_top = fig.add_gridspec(1, 3, left=0.10, right=0.99, top=0.90, bottom=0.54, wspace=0.14)
    gs_bot = fig.add_gridspec(1, 2, left=0.10, right=0.99, top=0.41, bottom=0.09, wspace=0.34, width_ratios=[1.12, 1.0])

    ax_fg = fig.add_subplot(gs_top[0, 0])
    ax_bg = fig.add_subplot(gs_top[0, 1])
    ax_ld = fig.add_subplot(gs_top[0, 2])
    ax_ab = fig.add_subplot(gs_bot[0, 0])
    ax_wk = fig.add_subplot(gs_bot[0, 1])

    methods = ["BIRSR", "AMPAD", "ETX", "RA_SINR", "MINHOP", "GEO"]
    y_m = np.arange(len(methods))[::-1]

    top_specs = [
        (ax_fg, "fg_timely", "(a) Stress FG Timely (%)", (31, 64)),
        (ax_bg, "bg_min", "(b) Stress BG Worst-Flow (%)", (0, 36)),
        (ax_ld, "util_pct", "(c) Recorded Load (%)", (30, 73)),
    ]
    for ax, col_prefix, title, xlim in top_specs:
        ax.axhspan(len(methods) - 1.45, len(methods) - 0.55, color="#EFF6FF", zorder=0)
        for idx, m in enumerate(methods):
            y = y_m[idx]
            for env, dy, mkr, mfc in [("urban", 0.14, "o", COLORS["urban"]), ("highway", -0.14, "s", "white")]:
                r = s_map[("stress_main", env, m)]
                mu = float(r[f"{col_prefix}_mean"])
                sd = float(r[f"{col_prefix}_sd"])
                ax.errorbar(mu, y + dy, xerr=sd, fmt=mkr, ms=4.6, color=COLORS[env],
                            mfc=mfc, mec=COLORS[env], elinewidth=1.05, capsize=2.0, zorder=4)
        ax.set_yticks(y_m)
        ax.set_yticklabels([DISPLAY[m] for m in methods] if ax is ax_fg else [""] * len(methods))
        ax.set_xlim(*xlim)
        ax.set_ylim(-0.55, len(methods) - 0.45)
        ax.set_title(title, pad=5, fontweight="bold")
        ax.grid(True, axis="x", ls=":", lw=0.5, alpha=0.6)
        ax.spines["top"].set_visible(False)
        ax.spines["right"].set_visible(False)

    # Bottom-left (d): 8-World Ablation Effects (Variant - Bi-RSR)
    abls = ["BIRSR_NO_RX", "BIRSR_1HOP", "BIRSR_NO_RA", "BIRSR_NO_TX"]
    y_a = np.arange(len(abls))[::-1]
    ax_ab.axvline(0.0, color="#64748B", ls="--", lw=0.9, zorder=1)
    for idx, ab in enumerate(abls):
        y = y_a[idx]
        for env, dy, mkr, mfc in [("urban", 0.17, "o", COLORS["urban"]), ("highway", -0.17, "s", "white")]:
            r = p_map[("stress_abl", env, "fg_timely", ab)]
            pts = [-float(x) for x in json.loads(r["per_realization_diffs"])]
            mu = -float(r["diff_mean"])
            lo = -float(r["ci95_hi"])
            hi = -float(r["ci95_lo"])
            col = COLORS[env]
            ax_ab.plot([lo, hi], [y + dy, y + dy], color=col, lw=1.45, zorder=3)
            ax_ab.scatter(pts, [y + dy] * len(pts), s=18, marker=mkr, color=col,
                          facecolors=mfc, edgecolors=col, alpha=0.65, linewidths=0.85, zorder=4)
            ax_ab.scatter(mu, y + dy, marker="D", s=30, color=col, edgecolors="#0F172A", lw=0.7, zorder=5)
    ax_ab.set_yticks(y_a)
    ax_ab.set_yticklabels([DISPLAY[a] for a in abls])
    ax_ab.set_xlim(-28.5, 6.8)
    ax_ab.set_xlabel("$\\Delta_{\\mathrm{FG}}$ = Ablated $-$ Full Bi-RSR (pp, 95% $t$-CI)")
    ax_ab.set_title("(d) Component Ablations under Stress ($n=4$/env)", pad=5, fontweight="bold")
    ax_ab.grid(True, axis="x", ls=":", lw=0.5, alpha=0.6)
    ax_ab.spines["top"].set_visible(False)
    ax_ab.spines["right"].set_visible(False)

    # Bottom-right (e): Receiver-Assisted Weak-Link Avoidance (P_weak, 8/8 drop)
    x_no_rx, x_full = 0.0, 1.0
    for env, offset, mkr, mfc in [("urban", -0.025, "o", COLORS["urban"]), ("highway", 0.025, "s", "white")]:
        r_nrx = w_map[("stress_abl", env, "BIRSR_NO_RX")]
        r_ful = w_map[("stress_main", env, "BIRSR")]
        v_nrx = json.loads(r_nrx["p_weak_per_realization"])
        v_ful = json.loads(r_ful["p_weak_per_realization"])
        col = COLORS[env]
        for a, b in zip(v_nrx, v_ful):
            ax_wk.plot([x_no_rx + offset, x_full + offset], [a, b], color=col, lw=1.05, alpha=0.62, zorder=3)
            ax_wk.scatter([x_no_rx + offset, x_full + offset], [a, b], s=24, marker=mkr,
                          facecolors=mfc, edgecolors=col, linewidths=0.95, zorder=4)
        m_a, m_b = float(r_nrx["p_weak_mean_pct"]), float(r_ful["p_weak_mean_pct"])
        ax_wk.plot([x_no_rx + offset, x_full + offset], [m_a, m_b], color=col, lw=2.2, zorder=5)

    # Place mean annotations in clear whitespace away from slope lines
    ax_wk.text(0.98, 5.15, "Highway (4/4):\n5.08% $\\rightarrow$ 0.40%",
               ha="right", va="top", fontsize=7.6, color=COLORS["highway"], fontweight="bold",
               bbox=dict(fc="white", ec="#FED7AA", pad=2.2, alpha=0.92))
    ax_wk.text(0.02, 1.35, "Urban (4/4):\n3.61% $\\rightarrow$ 0.96%",
               ha="left", va="center", fontsize=7.6, color=COLORS["urban"], fontweight="bold",
               bbox=dict(fc="white", ec="#BFDBFE", pad=2.2, alpha=0.92))

    ax_wk.set_xticks([0.0, 1.0])
    ax_wk.set_xticklabels(["No RX Ablation", "Full Bi-RSR"])
    ax_wk.set_xlim(-0.18, 1.18)
    ax_wk.set_ylim(0.0, 5.85)
    ax_wk.set_ylabel("Weak-Hop Share $P_{\\mathrm{weak}}$ (% hops $<8$ dB)")
    ax_wk.set_title("(e) Receiver-Assisted Weak-Link Avoidance", pad=5, fontweight="bold")
    ax_wk.grid(True, axis="y", ls=":", lw=0.5, alpha=0.6)
    ax_wk.spines["top"].set_visible(False)
    ax_wk.spines["right"].set_visible(False)

    leg_handles = [
        plt.Line2D([0], [0], marker="o", color=COLORS["urban"], mfc=COLORS["urban"], ms=5, lw=1.2, label="Urban (a–c: mean $\\pm$ SD; d–e: $n=4$ realizations)"),
        plt.Line2D([0], [0], marker="s", color=COLORS["highway"], mfc="white", ms=5, lw=1.2, label="Highway (a–c: mean $\\pm$ SD; d–e: $n=4$ realizations)"),
    ]
    fig.legend(handles=leg_handles, loc="upper center", bbox_to_anchor=(0.54, 0.995), ncol=2, frameon=False)
    save_fig(fig, "fig4_stress_ablation")


# =============================================================================
# FIGURE 5: Matched 50 vs. 35 ms Deadline Tightening & Reporting Policies (n=2)
# =============================================================================
def make_fig5():
    world = load_csv("world_level_raw.csv")
    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(7.16, 3.00), gridspec_kw={"wspace": 0.28})

    w_idx = {(r["block"], r["realization_id"], r["method"], r["supp"]): r for r in world}
    common_ids = ["U1", "U2", "H1", "H2"]

    # --- Panel (a): Matched 50 ms vs. 35 ms at fixed 3x BG ---
    for m in ["BIRSR", "AMPAD", "ETX"]:
        col = COLORS[m]
        for rid in common_ids:
            y50 = float(w_idx[("stress_main", rid, m, "passive")]["fg_timely"])
            y35 = float(w_idx[("sens_35ms", rid, m, "passive")]["fg_timely"])
            is_u = rid.startswith("U")
            ax1.plot([0, 1], [y50, y35], color=col, ls="-" if is_u else "--", lw=1.15, alpha=0.60, zorder=2)
            ax1.scatter([0, 1], [y50, y35], s=26, marker=MARKERS[m],
                        facecolors=col if is_u else "white", edgecolors=col, lw=0.95, zorder=4)
        m50 = np.mean([float(w_idx[("stress_main", rid, m, "passive")]["fg_timely"]) for rid in common_ids])
        m35 = np.mean([float(w_idx[("sens_35ms", rid, m, "passive")]["fg_timely"]) for rid in common_ids])
        ax1.plot([0, 1], [m50, m35], color=col, lw=2.2, label=f"{DISPLAY[m]} (4-run mean)", zorder=5)

    ax1.set_xticks([0, 1])
    ax1.set_xticklabels(["50 ms ($3\\times$ BG)", "35 ms ($3\\times$ BG)"])
    ax1.set_xlim(-0.20, 1.20)
    ax1.set_ylim(34, 65)
    ax1.set_ylabel("FG Timely Delivery (%)")
    ax1.set_title("(a) Matched Deadline Tightening ($n=2$/env)", pad=5, fontweight="bold")
    ax1.grid(True, axis="y", ls=":", lw=0.5, alpha=0.6)
    ax1.spines["top"].set_visible(False)
    ax1.spines["right"].set_visible(False)
    ax1.legend(loc="lower left", frameon=True, framealpha=0.92, edgecolor="#E2E8F0", fontsize=7.2)
    ax1.text(1.16, 63.8, "Solid/filled: Urban (U1–U2)\nDashed/open: Highway (H1–H2)",
             ha="right", va="top", fontsize=6.9, color="#475569")

    # --- Panel (b): Supplementary reporting policies (discrete symbols only!) ---
    ax2.axhline(0.0, color="#64748B", ls="--", lw=0.9, zorder=1)
    arm_meta = [
        ("voi", "Gate (VoI)", "#0072B2", "o"),
        ("event", "Event", "#D55E00", "s"),
        ("random", "Random", "#009E73", "^"),
    ]
    # Exact non-overlapping text offsets (dx_factor, dy_pp) per (supp, rid)
    label_offsets = {
        ("voi", "U2"): (1.0, 0.45),
        ("voi", "H1"): (0.68, 0.28),
        ("voi", "U1"): (1.48, 0.05),
        ("voi", "H2"): (1.48, -0.10),
        ("event", "U2"): (1.0, 0.45),
        ("event", "H1"): (0.66, 0.12),
        ("event", "H2"): (1.46, 0.12),
        ("event", "U1"): (1.0, -0.52),
        ("random", "U2"): (0.68, 0.0),
        ("random", "U1"): (1.0, 0.48),
        ("random", "H1"): (1.0, 0.48),
        ("random", "H2"): (1.0, -0.52),
    }
    for supp, lbl, col, mkr in arm_meta:
        for rid in common_ids:
            base = float(w_idx[("stress_main", rid, "BIRSR", "passive")]["fg_timely"])
            row = w_idx[("voi_arms", rid, "BIRSR", supp)]
            dfg = float(row["fg_timely"]) - base
            extra = float(row["supp_sent"])
            is_u = rid.startswith("U")
            ax2.scatter(extra, dfg, s=36, marker=mkr,
                        facecolors=col if is_u else "white", edgecolors=col, lw=1.15,
                        label=lbl if rid == "U1" else None, zorder=4)
            fx, dy = label_offsets[(supp, rid)]
            ax2.text(extra * fx, dfg + dy, rid, ha="center", va="center", fontsize=6.9, color="#1E293B")

    ax2.set_xscale("log")
    ax2.set_xlim(12, 7500)
    ax2.set_ylim(-5.4, 4.45)
    ax2.set_xlabel("Additional Broadcasts per 20 s Run (log scale)")
    ax2.set_ylabel("$\\Delta_{\\mathrm{FG}}$ vs. Passive Bi-RSR (pp)")
    ax2.set_title("(b) Supplementary Reporting Policies ($n=2$/env)", pad=5, fontweight="bold")
    ax2.grid(True, ls=":", lw=0.5, alpha=0.6)
    ax2.spines["top"].set_visible(False)
    ax2.spines["right"].set_visible(False)
    ax2.legend(loc="lower left", frameon=True, framealpha=0.92, edgecolor="#E2E8F0", fontsize=7.1)
    ax2.text(300, 4.18, "Filled: Urban, Open: Highway  |  Passive = 0 extra (dashed)",
             ha="center", va="top", fontsize=6.7, color="#475569")

    fig.subplots_adjust(left=0.08, right=0.98, top=0.88, bottom=0.17, wspace=0.28)
    save_fig(fig, "fig5_sensitivity_reporting")


# =============================================================================
# FIGURE S1 (Supplement): Terminal FG Outcome Accounting under Stress
# =============================================================================
def make_figS1():
    acc = load_csv("delivery_accounting.csv")
    a_map = {(r["block"], r["env"], r["method"]): r for r in acc}
    methods = ["BIRSR", "AMPAD", "ETX", "RA_SINR", "MINHOP", "GEO"]
    y = np.arange(len(methods))[::-1]

    cats = [
        ("fg_timely_pct", "Timely", "#0072B2", None),
        ("fg_late_pct", "Late", "#E69F00", "///"),
        ("fg_expired_pct", "Expired", "#D55E00", "..."),
        ("fg_noroute_pct", "No Route", "#CC79A7", "xxx"),
        ("fg_residual_pct", "Residual Undelivered", "#CBD5E1", None),
    ]

    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(7.16, 3.35), sharey=True)
    for ax, env, title in [(ax1, "urban", "(a) Urban Stress ($n=4$)"), (ax2, "highway", "(b) Highway Stress ($n=4$)")]:
        left = np.zeros(len(methods))
        for key, lbl, col, hatch in cats:
            vals = np.array([float(a_map[("stress_main", env, m)][key]) for m in methods])
            ax.barh(y, vals, left=left, height=0.62, color=col, edgecolor="#1E293B", lw=0.6,
                    hatch=hatch, label=lbl)
            if key == "fg_timely_pct":
                for yi, v in zip(y, vals):
                    ax.text(v / 2, yi, f"{v:.1f}%", ha="center", va="center", fontsize=7.5, color="white", fontweight="bold")
            elif key == "fg_residual_pct":
                for yi, l, v in zip(y, left, vals):
                    ax.text(l + v / 2, yi, f"{v:.1f}%", ha="center", va="center", fontsize=7.5, color="#0F172A")
            left += vals
        ax.set_xlim(0, 100)
        ax.set_xlabel("Share of Generated FG Packets (%)")
        ax.set_title(title, pad=4, fontweight="bold")
        ax.spines["top"].set_visible(False)
        ax.spines["right"].set_visible(False)

    ax1.set_yticks(y)
    ax1.set_yticklabels([DISPLAY[m] for m in methods])
    handles, labels = ax1.get_legend_handles_labels()
    fig.legend(handles, labels, loc="upper center", bbox_to_anchor=(0.5, 1.03), ncol=5, frameon=False)
    fig.tight_layout(rect=[0, 0, 1, 0.93])
    save_fig(fig, "figS1_outcome_accounting")


def main():
    make_fig1()
    make_fig2()
    make_fig3()
    make_fig4()
    make_fig5()
    make_figS1()
    print("ALL 6 PUBLICATION FIGURES GENERATED SUCCESSFULLY.")


if __name__ == "__main__":
    main()

# Parameter Specification and Provenance Report

**Manuscript:** *Bi-RSR: Receiver-Informed Cross-Layer Routing for Deadline-Constrained Multihop NR-V2X Mode 2*
**Evaluated Source:** `src/birsr/examples/birsr-iotj-kernel.h` (SHA-256 `259a303d8a4d150e...`, unmodified)

---

## 1. Executive Summary of Provenance

Every numerical constant in the Bi-RSR forwarding kernel was audited directly against `birsr-iotj-kernel.h`, `birsr-iotj.cc`, `birsr-iotj-proto.h`, `configs/campaign_manifest.json`, `configs/dev_policy_search_r6.json`, and preserved development archives (`step2_smoke`: 14 runs; `step3_val`: 166 runs on excluded development seeds `63621` and `63622`).

- **Zero automated gradient optimization (e.g., Adam) or exhaustive grid search over kernel coefficients** was performed or claimed.
- **Discrete policy search record (`R6`):** `configs/dev_policy_search_r6.json` records an 18-budget discrete coordinate search on separate development seeds `63301`/`63302` covering high-level dissemination knobs (`N`, `H`, `f_top`, `f_info`, `beta`, `kappa`, `L`), not kernel scoring weights.
- **Empirical development-stage tuning (`step2_smoke` / `step3_val`):** Kernel scoring parameters (Group C below) were selected via empirical offline development-stage tuning on excluded development worlds (`63621` highway, `63622` urban) and held completely constant across all 192 evaluation runs.
- **Parent-trace calibration overlap disclosure:** Four of the 12 evaluation realizations (`U1/63602`, `U2/63604`, `H1/63601`, `H2/63603`) were remapped from larger $150$/$200$-UE parent SUMO traces that appeared in earlier awareness-calibration diagnostics; all 12 parent traces appeared in earlier SUMO feasibility checks. Removing `U1, U2, H1, H2` is explicitly quantified in `results/processed/calibration_overlap_sensitivity.csv` and Supplement Table S9.

---

## 2. Complete Four-Group Parameter Registry

### Group A — Simulator and Radio Configuration Parameters

| Symbol | Code Identifier | Value | Unit | Physical / Mathematical Meaning | Provenance |
| :--- | :--- | :--- | :--- | :--- | :--- |
| $\gamma_{\mathrm{th}}$ | `mcsThresholdDb(14)` | `9.15` | dB | 50%-BLER SINR threshold for MCS 14 | Exact `ns3::NrEesmIrT1` BLER table lookup in 5G-LENA (not a universal 3GPP closed-form formula) |
| $A$ | `cfg.maxAttempts` | `5` | attempts | Maximum PSSCH HARQ-IR transmissions | Simulation radio configuration (`birsr-iotj.cc:476`) |
| $H_{\mathrm{knee}}$ | `8.25` (line 260) | `8.25` | ms | Mode 2 selection-window HoL knee ($T_2$) | $T_2 = 33\text{ slots} \times 0.25\text{ ms/slot}$ at $\mu=2$ (`60 kHz` SCS) |
| $N_{\mathrm{RB}}$ | `GetRbNum()` / fallback | `53` (`50` usable) | RBs | Channel bandwidth RBs (`5 x 10` subchannels) | 5G-LENA PHY value (`<10` fallback to `53`); TS 38.101-1 Table 5.3.2-1 specifies `51` RBs for 40 MHz / 60 kHz |
| $P_{\mathrm{tx}}$ | `txPower` | `10.0` | dBm | UE sidelink transmit power | Simulation radio configuration (`birsr-iotj.cc:478`) |
| $B_{\mathrm{rlc}}$ | `rlcBuffer` | `65536` | B | Per-UE RLC UM TX buffer size | Simulation RLC configuration (`birsr-iotj.cc:476`) |
| $T_{\mathrm{reord}}$ | `reorderingTimerMs` | `20` (`100` sens.) | ms | `LteRlcUm::ReorderingTimer` | Primary override `20 ms`; `100 ms` matches `lte-rlc-um.cc:72-74` default (TS 36.322) |

### Group B — Model Design Parameters

| Symbol | Code Identifier | Value | Unit | Physical / Mathematical Meaning | Provenance |
| :--- | :--- | :--- | :--- | :--- | :--- |
| $\Delta$ | `BIN_MS` | `2.0` | ms | Discrete service-time PMF bin width | Model discretization design |
| $B_{\max}$ | `MAX_BINS` | `60` | bins | Horizon cap (`120 ms` max tracked slack) | Covers `100 ms` Moderate deadline + margin |
| $K_{\max}$ | `MAX_TAIL_HOPS` | `8` | hops | Precomputed $k$-fold convolution table depth | Covers multi-hop continuation up to hop cap `10` |
| $\Reff$ | `effectiveHopReach` | `95.0` (U) / `170.0` (H) | m | Nominal forward single-hop reach at `10 dBm`, MCS 14 | Predictor design parameter capped by `refRange = 200 m` |
| $Q_{\mathrm{tb}}$ | `480.0` (line 259) | `480` | B | Single-grant queue normalization scale | Matches `400 B` payload + `28 B` IPv4/UDP + `42–60 B` data header (`470–488 B`); predictor design scale, NOT a fixed 10-RB MCS 14 TBS |
| $\tau_{\mathrm{harq}}$ | `TAU_HARQ_MS` | `3.5` | ms | Modeled inter-attempt HARQ turnaround delay | Predictor design parameter reflecting PSFCH period (`4 slots = 1.0 ms`) + processing/reselection turnaround |
| $\gamma_{\mathrm{ref}}, \eta_{\mathrm{pl}}$ | `sinrPriorDb` | `11.0 / 3.0` (U), `16.0 / 2.2` (H) | dB / — | Distance-only SINR prior at $d_0=100$ m ($d_{\min}=10$ m) | Compact prior inspired by TR 37.885 V2V Urban/Highway profiles |
| $\rho_0, \lambda_{\mathrm{cap}}, \zeta_{\mathrm{tail}}$ | `TailTable::eval` / line 598 | `0.25`, `2.0`, `0.85` | — | Continuous hop-demand offset, hop-cap penalty, far-tail damping | Model design removing sub-reach flat floor |
| $\theta_{\mathrm{dir}}, \delta_{\mathrm{prog}}$ | lines 544, 556 | `1.8`, `1.0` | — / m | Terminal 2-hop eligibility multiple & strict progress threshold | Two-hop menu construction design |

### Group C — Empirically Selected / Development-Stage Tuned Parameters

| Symbol | Code Identifier | Selected Value | Unit | Meaning | Provenance |
| :--- | :--- | :--- | :--- | :--- | :--- |
| $q$ | `0.88` (line 228) | `0.88` | prob. | Baseline Mode 2 collision/half-duplex single-hop survival ceiling | Empirical development-stage tuning (`step2_smoke`/`step3_val`); implies structural relay ceiling $q^2 = 0.7744$ |
| $\kappa_{\mathrm{ra}}, \kappa_{\mathrm{busy}}$ | `RA_KNEE`, `BUSY_KNEE` | `0.55`, `0.35` | frac. | Mode 2 candidate-availability & SCI occupancy saturation knees | Empirical development-stage tuning (inspired by TS 38.214 Step-6 saturation onset, values are predictor design/tuned) |
| $c_1, c_2, c_3$ | line 228 | `0.35, 0.35, 0.25` | — | TX-RA, TX-busy, RX-busy survival penalty slopes | Empirical development-stage tuning |
| $\gamma_{\mathrm{vf}}, \omega_{\mathrm{vf}}$ | lines 178–179 | `14.5` (U) / `16.5` (H), `0.65` | dB / — | Virtual frontier nominal SINR and freshness weight | Empirical development-stage tuning to match healthy observed forward hops |
| $\tau_{\mathrm{rx}}, \tau_{\mathrm{ra}}, \tau_{\mathrm{tx}}$ | lines 161–163 | `500`, `300`, `250` | ms | Exponential freshness decay constants (RX, RA, TX queue) | Empirical development-stage tuning (`2.5x`, `1.5x`, `1.25x` of `200 ms` beacon period) |
| $\sigma_0, \sigma_{\mathrm{age}}, \eta_{\mathrm{ir}}$ | lines 164–166 | `3.8`, `2.8`, `0.70` | dB / dB / — | Base dispersion, aging dispersion inflation, HARQ-IR combining efficiency | Empirical development-stage tuning |
| $\delta_{\mathrm{asym}}, \zeta_{\mathrm{rev}}, \delta_{\mathrm{unv}}$ | lines 188–193 | `2.0`, `0.75`, `4.5` (U)/`0.5` (H) | dB / — / dB | Reciprocal asymmetry discount, reciprocal freshness factor, unverified hop-2 caution | Empirical development-stage tuning |
| $\bar{w}, w_{\mathrm{ack}}, \nu$ | lines 242–252 | `0.55/0.25/0.15`, `0.75`, `0.40/0.55` | — | Empirical ACK/beacon blend weights & HARQ lift slopes | Empirical development-stage tuning |
| $\tau_{\mathrm{ra},0..3}$ | line 269 | `2.5, 2.5, 4.0, 3.0` | ms | Mode 2 initial access delay linear coefficients | Empirical development-stage tuning |
| $\tau_{\mathrm{tb}}, c_{\mathrm{hol}}, \lambda_q, \lambda_h, \lambda_{\mathrm{tot}}$ | lines 262–264, 419 | `5.0`, `0.65`, `0.10`, `0.015`, `0.25` | ms/TB, —, 1/TB, 1/ms, — | RLC queue/HoL delay & survival penalty coefficients | Empirical development-stage tuning (Note: `No TX` ablation shows `-1.36 pp` Urban Stress adverse point effect, reported transparently) |

### Group D — Numerical and Computational Bounds

| Symbol | Code Identifier | Value | Meaning |
| :--- | :--- | :--- | :--- |
| $[s_{\min}, s_{\max}]$ | line 229, 285 | `[0.30, 0.90]` | Mode 2 survival & CDF upper clamp |
| $[\underline{p}, \overline{p}]$ | line 251 | `[0.02, 0.98]` | Clamped empirical probability prior to lift |
| $\tau_{\mathrm{tol}}$ | lines 141, 290, 507 | `1e-9` | Sparse PMF & tail zero-mass cutoff |
| $\tau_{\mathrm{tie}}, \tau_d$ | lines 878–881 | `1e-9`, `1e-6 m` | Numerical score & distance tie-breaking tolerances |
| $M_2$ | line 560 | `5` | Max explicit 2nd-hop non-destination relays per candidate |

---

## 3. Comparator Tuning Symmetry

All comparators (`GEO`, `MinHop`, `ETX-2H`, `RA-SINR`, `2H-Ref`) were evaluated in the same development validation stage (`step3_val`, 17 full runs per environment):
- `2H-Ref` shares Bi-RSR's exact tuned hop-1 kernel, tail table, and virtual frontier (isolating hop-2 RX, RA, and TX state under identical tuning).
- `ETX-2H` uses causal ACK/RX link probabilities with environment-matched reaches (`155 m` Urban / `215 m` Highway) and 2-hop destination extension.
- `RA-SINR` uses `1/p1 + 0.25*[gTh+4-sinr]_+` on both direct and relay branches plus `1.8*(1-ra) + 1.5*busy + 1.25*max(1, d/rEff)`.
- Because Bi-RSR has more tunable predictor coefficients (Group C) than `ETX-2H` or `RA-SINR`, its development tuning degrees of freedom are higher; this asymmetry is transparently acknowledged as a design/evaluation nuance.

---

## 4. Offline Kernel Analytical Sensitivity (Zero Network Simulation)

Executed via `python3 tests/kernel_sensitivity_offline.py` (`results/processed/offline_kernel_sensitivity.json`), matching the compiled C++ kernel to `< 1e-7`:
- Baseline canonical 3-node example (`u=0, v=75 m, z=200 m`, urban, `50 ms`): $D = 0.37328244$, $J_{\mathrm{term}} = 0.07108052$, $J_{\mathrm{full}} = 0.71166830$, margin $= +0.33838586$.
- Monotone deadline-budget response and strict adherence to $J_{\mathrm{full}} \le q^2$ hold across all tested sweeps (`q in [0.80, 0.90]`, `gamma_th in [7.5, 11.0] dB`, `rx_age in [0, 1000] ms`, `relay_q in [0, 9600] B`).
- **Scope notice:** This check evaluates analytical score behavior only and does not claim end-to-end network sensitivity.

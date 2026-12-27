# BiRSR-NR-V2X-Mode2

Reproducibility archive, source code, statistical analysis pipeline, mathematical verification suite, and manuscript sources for:

> **Bi-RSR: Receiver-Informed Cross-Layer Routing for Deadline-Constrained Multihop NR-V2X Mode 2**
> Vahid Fooladi, Department of Electrical and Computer Engineering, Tarbiat Modares University, Tehran 14116, Iran (`v.fooladi@modares.ac.ir`, ORCID: `0009-0005-5597-0041`)
> Repository URL: https://github.com/vfooladi93-del/BiRSR-NR-V2X-Mode2 

---

## Overview

Bidirectional Reception-State Routing (**Bi-RSR**) is a receiver-informed cross-layer forwarding framework for deadline-constrained multihop NR-V2X Mode 2 vehicular networks. It constructs a deadline-conditioned service model from asynchronous directional reception reports, local HARQ acknowledgments, queue dynamics, and Mode 2 resource-availability measurements, combining explicit two-hop planning with statistical continuation and virtual frontier handling under incomplete neighborhood knowledge.

This repository packages:
1. The **exact, unmodified C++ simulation sources** (`birsr-iotj-proto.h`, `birsr-iotj-kernel.h`, `birsr-iotj.cc`, `birsr-job-tag.{h,cc}`) used to generate all 192 evaluation runs.
2. The **exact upstream diffs** (`patches/ns3-lte-rlc-um.patch`, `patches/5glena-nr-sl-mode2.patch`) covering the 15 modified files shared identically across all evaluated methods on `ns-3.42` + `5G-LENA`.
3. All **12 SUMO mobility and traffic realization pairs** (`U1–U6`, `H1–H6`) and **all 192 original raw JSON outputs** with SHA-256 integrity digests.
4. Portable **statistical analysis, integrity verification, figure regeneration, and C++/Python mathematical unit-test scripts**.
5. Compilable **LaTeX sources and PDFs** for both the IEEE IoTJ manuscript and its Technical Supplement, plus full provenance and audit reports in `docs/`.

---

## Repository Structure

```text
BiRSR-NR-V2X-Mode2/
├── src/birsr/                  # Unmodified evaluated C++ module (examples/, model/, CMakeLists.txt)
├── patches/                    # Exact unified diffs against ns-3.42 & 5G-LENA + PATCH_PROVENANCE.md
├── scenarios/                  # 12 SUMO mobility/traffic realizations (urban/U1..U6, highway/H1..H6) + realization_key.csv
├── configs/                    # Campaign manifest, upstream verification record, dev R6 policy record, SHA-256 registry
├── results/
│   ├── raw/                    # All 192 original, untouched 20 s simulation summary JSON files + campaign_log.jsonl
│   └── processed/              # Regenerated summary tables, paired Holm/LOO/sign-flip tests, ECDF & weak-link datasets
├── scripts/
│   ├── verify_integrity.py     # SHA-256 verification of raw JSONs, C++ sources, and scenario files
│   ├── analyze_results.py      # Full statistical pipeline (paired t-CIs, Holm-Bonferroni, sign-flip, LOO, P_weak, ECDFs)
│   ├── generate_figures.py     # Publication-quality vector PDF/PNG figure generator (Figs. 1–5 + Fig. S1)
│   └── run_campaign.py         # Portable 192-run ns-3 orchestrator (safe --dry-run default)
├── tests/
│   ├── verify_math_checks.cpp  # Standalone C++17 unit test against birsr-iotj-{proto,kernel}.h (Prop. 1, Prop. 2, Cor. 1)
│   └── kernel_sensitivity_offline.py # Offline kernel/score analytical sensitivity check (zero network simulation)
├── figures/                    # Generated publication vector PDFs and inspection PNGs
├── manuscript/                 # IEEE IoTJ manuscript (paper.tex, references.bib, IEEEtran.cls, BiRSR_IEEE_IoTJ_Final.pdf)
├── supplement/                 # Technical Supplement (supplement.tex, IEEEtran.cls, BiRSR_IEEE_IoTJ_Supplement.pdf)
├── docs/                       # Provenance, Math Verification, Reviewer Resolution, Claim-Evidence, Editorial & Readiness reports
├── CITATION.cff
├── LICENSE                     # GPL-2.0-only (matching ns-3 & 5G-LENA; see third-party notices)
└── README.md
```

---

## Quick Verification (No ns-3 Simulation Required)

All data-integrity, statistical-reproduction, mathematical-proof, figure-generation, and dry-run orchestration checks run locally in under 15 seconds using Python 3 (`numpy`, `scipy`, `matplotlib`) and a C++17 compiler (`g++`):

```bash
# 1. Verify bit-for-bit integrity of all 192 original JSONs, 3 C++ files, and 12 scenarios
python3 scripts/verify_integrity.py

# 2. Regenerate all processed statistical tables, weak-link P_weak metrics, and ECDF data
python3 scripts/analyze_results.py

# 3. Compile and execute standalone C++17 mathematical verification (Prop. 1, Prop. 2, Cor. 1)
g++ -std=c++17 -O2 -Wall -Wextra -Isrc/birsr/examples tests/verify_math_checks.cpp -o /tmp/verify_math_checks
/tmp/verify_math_checks

# 4. Run offline analytical sensitivity check on the service kernel (no network simulation)
python3 tests/kernel_sensitivity_offline.py

# 5. Regenerate all manuscript and supplement vector figures
python3 scripts/generate_figures.py

# 6. Validate 192-job campaign plan without launching ns-3 (safe --dry-run default)
python3 scripts/run_campaign.py
```

---

## Rebuilding the Patched ns-3.42 / 5G-LENA Simulator (For Future Researchers)

To rebuild the simulator binary from scratch on Ubuntu 22.04 (or compatible Linux with CMake >= 3.16, GCC >= 11):

1. Check out the exact upstream revisions documented in `patches/PATCH_PROVENANCE.md`:
   - `ns-3.42`: commit `c90c13b8310a813cf4eaf67a2c90df497bbd1965`
   - `contrib/nr` (`5G-LENA`): commit `c379a4c25df4b18bb1beb63b2b3e81fb1b90c738`
2. Apply both patches cleanly:
   ```bash
   git -C /path/to/ns-3.42 apply /path/to/BiRSR-NR-V2X-Mode2/patches/ns3-lte-rlc-um.patch
   git -C /path/to/ns-3.42/contrib/nr apply /path/to/BiRSR-NR-V2X-Mode2/patches/5glena-nr-sl-mode2.patch
   ```
3. Copy `src/birsr/` into `/path/to/ns-3.42/contrib/birsr/` and configure/build `birsr-iotj`:
   ```bash
   cd /path/to/ns-3.42
   ./ns3 configure --enable-examples --build-profile=debug
   ./ns3 build birsr-iotj
   ```
4. To execute the 192-run campaign (requires approximately 60–75 single-core CPU-hours; supports automatic skip-existing resume):
   ```bash
   python3 scripts/run_campaign.py --execute --ns3-binary /path/to/ns-3.42/build/contrib/birsr/examples/ns3.42-birsr-iotj-debug
   ```

---

## Scope of Local Validation Performed

In strict accordance with our non-rerun evaluation freeze on the 192 archived simulation outputs, the following checks were directly executed and verified on this repository:
- SHA-256 verification of all 192 raw JSON outputs, all 3 evaluated C++ source files, and all 12 SUMO scenario pairs (`scripts/verify_integrity.py`).
- Complete regeneration of all processed CSV/JSON tables (`scripts/analyze_results.py`) and all vector figures (`scripts/generate_figures.py`).
- Clean compilation (`-std=c++17 -O2 -Wall -Wextra`, 0 warnings) and execution of `tests/verify_math_checks.cpp` directly against `src/birsr/examples/birsr-iotj-{proto,kernel}.h` (wire serialization checks, exact Proposition 1 & 3-node checks, and 1,000-trial Proposition 2 / Corollary 1 verification).
- Offline kernel sensitivity verification (`tests/kernel_sensitivity_offline.py`).
- Dry-run orchestration validation (`scripts/run_campaign.py`, verifying 192/192 job definitions, 0 missing scenario inputs, and 192/192 matched raw outputs).
- Clean LaTeX compilation of both `manuscript/paper.tex` and `supplement/supplement.tex` with MiKTeX (`pdflatex` + `bibtex`).

**Not executed in this packaging pass:** A fresh clean-room rebuild of `ns-3.42`/`5G-LENA` and a live re-execution of the 192 network simulations were intentionally not performed so as to preserve the exact original 192-run archive untouched.

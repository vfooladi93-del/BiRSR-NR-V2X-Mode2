# Bi-RSR: Bidirectional Reception-State Routing

**Bi-RSR: Bidirectional Reception-State Routing for Deadline-Constrained Multihop 5G NR-V2X Mode 2 Communications**

Vahid Fooladi  
Department of Electrical and Computer Engineering, Tarbiat Modares University, Tehran, Iran  
Email: [v.fooladi@modares.ac.ir](mailto:v.fooladi@modares.ac.ir) · [ORCID: 0009-0005-5597-0041](https://orcid.org/0009-0005-5597-0041)

## Overview

Bi-RSR is a cross-layer forwarding method for deadline-constrained multihop NR-V2X Mode 2 communications. It combines directional receiver reports, HARQ acknowledgments, RLC queue observations, and sidelink resource-availability measurements to estimate the distribution of successful link service over the remaining packet lifetime. The forwarder evaluates direct transmission and two-hop alternatives, using a statistical continuation model and a virtual frontier when downstream information is incomplete.

The service score is a local decision metric, not a guarantee of end-to-end delivery. Bi-RSR selects the next hop; resource allocation remains under the autonomous Mode 2 MAC scheduler.

This repository provides the simulation implementation, radio-stack patches, evaluation inputs, archived run summaries, and analysis tools associated with the manuscript and its Technical Supplement.

## Repository contents

| Path | Description |
| --- | --- |
| [`src/birsr/`](src/birsr/) | C++ forwarding methods and simulation driver |
| [`patches/`](patches/) | Upstream ns-3 and 5G-LENA patches and their provenance |
| [`scenarios/`](scenarios/) | SUMO-derived mobility and traffic inputs for 12 realizations; realization registry and input digests |
| [`configs/`](configs/) | Campaign manifest, parameter-selection records, and integrity registries |
| [`results.zip`](results.zip) | Compressed archive of simulation results; extract before running the analysis |
| [`results/processed/`](results/processed/) | Derived statistics and figure data |
| [`scripts/`](scripts/) | Integrity checks, statistical analysis, figure generation, and campaign orchestration |
| [`tests/`](tests/) | Standalone mathematical and numerical verification tools |
| [`figures/`](figures/) | Generated figures |
| [`docs/`](docs/) | Supporting technical documentation |
| [`CITATION.cff`](CITATION.cff) | Citation metadata |
| [`LICENSE`](LICENSE) | Licensing terms |

## Evaluation dataset

The dataset contains 192 simulation runs using 12 mobility and traffic realizations: six urban (U1–U6, 75 vehicles each) and six highway (H1–H6, 100 vehicles each). Each run lasts 20 s.

| Experimental block | Conditions | Runs |
| --- | --- | ---: |
| `mod_main` | Moderate load: 100 ms foreground deadline, baseline background traffic | 72 |
| `stress_main` | Stress: 50 ms foreground deadline, threefold background traffic | 48 |
| `stress_abl` | Component ablations under stress | 32 |
| `sens_35ms` | Foreground deadline reduced to 35 ms | 12 |
| `sens_t100` | RLC UM reordering timer increased to 100 ms | 16 |
| `voi_arms` | Additional reporting policies under stress | 12 |
| **Total** | | **192** |

The main comparisons include GEO, MinHop, ETX-2H, RA-SINR, 2H-Ref, and Bi-RSR. The ablations examine one-hop planning and the removal of receiver, resource-availability, or queue-state evidence. For compatibility with the archived data, the internal identifiers `AMPAD` and `ETX` correspond to the manuscript labels 2H-Ref and ETX-2H, respectively. The `AMPAD` identifier denotes a controlled reference, not a complete implementation of the published AMPAD protocol.

Statistical comparisons are paired by realization. The sample sizes per environment are six for moderate load and four for stress; the additional sensitivity and reporting experiments use two realizations per environment and are descriptive. Four realizations share parent trajectories with calibration diagnostics; the analysis includes a comparison excluding those realizations.

## Reproducing the archived analysis

The following workflow uses the archived JSON summaries rather than launching new network simulations. A Linux environment (including WSL) with Python 3, NumPy, SciPy, Matplotlib, Git, a ZIP extraction utility, and a C++17 compiler is recommended.

### 1. Obtain the repository and prepare the environment

```bash
git clone https://github.com/vfooladi93-del/BiRSR-NR-V2X-Mode2.git
cd BiRSR-NR-V2X-Mode2
python3 -m venv .venv
source .venv/bin/activate
python -m pip install numpy scipy matplotlib
```

Record the checked-out revision for reproducibility:

```bash
git rev-parse HEAD
```

### 2. Extract the archived results

Inspect the archive structure first:

```bash
unzip -l results.zip
```

Extract the archive so that the original run summaries are located under `results/raw/`. If the archive contains a top-level `results/` directory, extract it from the repository root. If it contains a top-level `raw/` directory, extract it into `results/`. Do not introduce an additional nested `results/` directory.

The expected layout is:

```text
results/
  raw/
    mod_main/
    stress_main/
    stress_abl/
    sens_35ms/
    sens_t100/
    voi_arms/
  processed/
```

The integrity checker validates the exact expected file paths and hashes. Keep the archived JSON files unchanged.

### 3. Verify the inputs and reproduce the statistics

Run all commands from the repository root:

```bash
python3 scripts/verify_integrity.py
python3 scripts/analyze_results.py
```

The first command checks registered SHA-256 digests for evaluation inputs, designated C++ sources, and all 192 archived run summaries. The second recalculates the derived statistics, including paired comparisons, confidence intervals, Holm-adjusted p-values, sign-flip tests, and leave-one-out summaries.

### 4. Run standalone mathematical checks

```bash
g++ -std=c++17 -O2 -Wall -Wextra \
  -Isrc/birsr/examples \
  tests/verify_math_checks.cpp \
  -o /tmp/verify_math_checks
/tmp/verify_math_checks

python3 tests/kernel_sensitivity_offline.py
```

These checks exercise the service kernel, score properties, perturbation bounds, and offline sensitivity calculations without requiring an ns-3 build. Numerical tests complement the analytical proofs; they do not establish the validity of the radio model independently.

### 5. Regenerate figures and inspect the campaign plan

```bash
python3 scripts/generate_figures.py
python3 scripts/run_campaign.py
```

The figure-generation script writes derived graphics to `figures/`. The campaign script runs in dry-run mode by default: it constructs the 192-job plan, checks the scenario paths, and reports existing outputs without invoking the simulator. With the archive extracted correctly, it should report 192 planned jobs, zero missing scenario inputs, and 192 existing run summaries.

For the additional decision-example and supplement-table checks described in Section IX of the Technical Supplement, use the manuscript-matched versions of `tests/check_decision_example.cpp` and `scripts/build_supplement.py`. Verify that the latter implements a non-writing `--check` mode before running it. The supplement generator in earlier repository revisions writes a LaTeX file and should not be treated as a read-only consistency check. The figure generator must likewise correspond to the submitted manuscript revision when verifying individual figure numbers and layouts.

## Simulation implementation and upstream patches

All evaluated methods use the same patched ns-3.42/5G-LENA sidelink stack. This is not an unmodified upstream installation. The patches cover 15 upstream files and address shared simulation-stack behavior and measurement interfaces, including RLC admission, sidelink HARQ, concurrent destination handling, Mode 2 scheduling, and PHY reception behavior.

The upstream revisions documented in [`patches/PATCH_PROVENANCE.md`](patches/PATCH_PROVENANCE.md) are:

| Component | Git commit |
| --- | --- |
| ns-3.42 | `c90c13b8310a813cf4eaf67a2c90df497bbd1965` |
| 5G-LENA NR module | `c379a4c25df4b18bb1beb63b2b3e81fb1b90c738` |

The complete modifications are recorded in `patches/ns3-lte-rlc-um.patch` and `patches/5glena-nr-sl-mode2.patch`. Consult the provenance document for the file-level inventory and rationale.

### Optional: rebuild the simulator

A compatible Linux development environment with CMake and a C++ compiler is required. Install the ns-3/5G-LENA dependencies and obtain the two upstream source trees at the exact revisions listed above, with the NR module located at `contrib/nr/`.

From the Bi-RSR repository root, set the following paths (replace `/path/to/ns-3.42` with your local installation):

```bash
REPO="$(pwd)"
NS3="/path/to/ns-3.42"

git -C "$NS3" rev-parse HEAD
git -C "$NS3/contrib/nr" rev-parse HEAD

git -C "$NS3" apply --check "$REPO/patches/ns3-lte-rlc-um.patch"
git -C "$NS3/contrib/nr" apply --check "$REPO/patches/5glena-nr-sl-mode2.patch"

git -C "$NS3" apply "$REPO/patches/ns3-lte-rlc-um.patch"
git -C "$NS3/contrib/nr" apply "$REPO/patches/5glena-nr-sl-mode2.patch"
cp -r "$REPO/src/birsr" "$NS3/contrib/"

cd "$NS3"
./ns3 configure --enable-examples --build-profile=debug
./ns3 build birsr-iotj
```

Apply the patches to a clean checkout, not to an installation that has already been patched. Confirm the actual binary location after compilation.

### Optional: execute new simulations

Use a separate working copy so that the archived evaluation results remain intact. The orchestrator writes to `results/raw/` beneath its repository root and skips jobs with existing output summaries unless explicitly instructed otherwise.

In a separate copy with the scenario inputs and scripts present, and with no archived raw outputs in its `results/raw/` directory, run:

```bash
python3 scripts/run_campaign.py --execute \
  --ns3-binary /absolute/path/to/ns3.42-birsr-iotj-debug
```

A full execution is computationally expensive. It is not required to recompute the statistics from the archived results. Do not use `--overwrite` against the original results archive.

## Verification scope and interpretation

The reproducibility workflow distinguishes three tasks:

1. **Artifact integrity:** checking the archived inputs, source fingerprints, and run summaries against the supplied SHA-256 registries.
2. **Numerical reproduction:** recomputing statistics and figures and exercising the standalone mathematical checks using the supplied artifacts.
3. **Independent simulation replication:** rebuilding the patched radio stack and executing the network campaign in a separate working copy.

The archived evaluation results are the basis of the manuscript. A fresh end-to-end rebuild and rerun of the complete network campaign was not performed during final packaging. Successful integrity and offline checks should not be interpreted as evidence of an independent full simulation replication.

The evaluation is specific to the documented traffic, mobility, propagation, and radio configurations. The reporting policies and service-model coefficients were selected using development scenarios. The manuscript and Technical Supplement discuss the parameter settings, calibration overlap, and limitations of the comparisons. In particular, recorded transmission load counts PSCCH and PSSCH allocations per transmitter and excludes PSFCH feedback; it is not a direct measurement of channel occupancy.

## Citation

If you use the implementation, dataset, or analysis tools, please cite the accompanying manuscript and identify the repository revision used in your work.

> V. Fooladi, "Bi-RSR: Bidirectional Reception-State Routing for Deadline-Constrained Multihop 5G NR-V2X Mode 2 Communications," manuscript.

Repository: <https://github.com/vfooladi93-del/BiRSR-NR-V2X-Mode2>

Machine-readable citation metadata is available in [`CITATION.cff`](CITATION.cff).

## License and contact

See [`LICENSE`](LICENSE) for the repository license (GPL-2.0-only) and the applicable upstream and third-party terms. For questions about the implementation or evaluation artifacts, contact [Vahid Fooladi](mailto:v.fooladi@modares.ac.ir) or open an issue in the repository.

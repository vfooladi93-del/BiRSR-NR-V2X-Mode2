# Final Independent Multi-Reviewer Editorial Assessment

**Target Venue:** *IEEE Internet of Things Journal (IEEE IoTJ)*
**Audited Deliverables:** `manuscript/BiRSR_IEEE_IoTJ_Final.pdf` (15 pages), `supplement/BiRSR_IEEE_IoTJ_Supplement.pdf` (9 pages), `figures/fig1..5` + `figS1`, `BiRSR-NR-V2X-Mode2` repository

---

## 1. IEEE IoTJ Associate Editor Perspective

- **Positioning & Scope Fit:** Strong fit for IEEE IoTJ. The revised title (*"Bi-RSR: Receiver-Informed Cross-Layer Routing for Deadline-Constrained Multihop NR-V2X Mode 2"*) and scientific framing clearly distinguish forwarding-layer receiver-informed cross-layer design from MAC grant scheduling, removing the earlier title/authority overclaim (`N01`).
- **Editorial Integrity & Transparency:** All previously flagged editorial red flags (`C01–C07`) have been corrected or properly bounded without fabricating data or rerunning simulations. Negative/nuanced results (Highway Stress `GEO` reversal, Urban `No TX` ablation, zero Moderate deadline misses, non-positive supplementary reporting arms, and 4-realization parent-trace calibration overlap) are presented openly and constructively.
- **Action Required from Author Before Submission:** Confirm and personalize the IEEE PSPB AI-disclosure Acknowledgment draft (`C07`), replace `[GitHub repository URL]` once the repository is made public, and confirm IEEE IoTJ overlength page-charge preferences (current clean 15-page layout preserves 8–9 pt print figures and all 41 verified references; IEEE IoTJ accepts overlength submissions with standard per-page fees after page 13, or minor whitespace trimming if preferred).
- **Assessment:** **Ready for external peer review** upon author confirmation of the 3 checklist items.

---

## 2. Wireless Communications and NR-V2X Reviewer Perspective

- **Standards & Radio Fidelity:** Physical-layer and Mode 2 descriptions are now technically accurate: `9.15 dB` is correctly attributed to `ns3::NrEesmIrT1` rather than a generic 3GPP closed-form law; the `53` simulator RBs (`50` usable) versus 3GPP TS 38.101-1 Table 5.3.2-1 (`51` RBs) discrepancy is explicitly disclosed; `LteRlcUm` (`20 vs 100 ms` reordering timer) is cleanly distinguished from NR TS 38.322 `t-Reassembly`; and TR 37.885 statistical Urban/Highway propagation (`ShadowingEnabled=false`, no explicit building polygons) is stated accurately with zero building-corner overclaiming.
- **Related Work Positioning:** Section II and Table I now directly and accurately situate Bi-RSR alongside `ETX`, `Four-Bit`, `TFOR`, `Brand/Samaranayake`, `AMPAD/Sepúlveda`, `Fu & Liu (ToN 2024)`, `Seifhashemi et al. (IEEE Access 2025)`, and `Nikooroo et al. (WONS 2026)`, with every cell attribute verified against the published works.
- **Substantive Technical Insight:** The new existing-data diagnostic $P_{\mathrm{weak}}$ (`3.61% -> 0.96%` Urban, `5.08% -> 0.40%` Highway across 8/8 paired stress realizations with 100% hop-SINR coverage) materially strengthens the wireless mechanism connecting reverse RX testimony to weak-link avoidance.
- **Remaining Technical Limitation (Noted Openly):** Lack of explicit building shadowing and absence of an adaptive load-control mechanism under severe $3\times$ highway congestion remain clear limitations appropriately left to future work.

---

## 3. Mathematical Modeling Reviewer Perspective

- **Parametric Clarity:** Equations (1)–(16) now present a clean, general symbolic formulation with explicit domains and units, separating structural modeling from Table II's four-group numerical provenance (`Groups A–D`).
- **Rigor of Propositions 1 & 2 and Corollary 1:** All prior proof errors (`C01`, `M01`) are eliminated:
  - Proposition 1 correctly qualifies fixed-kernel monotonicity (noting the truncated-mean shift in Remark 1), exact strict sub-reach decrease on $0 < d < (1-\rho_0)\Reff$, minimum-support infeasibility $b < a_{uv}+a_v$, virtual frontier participation, and general score ceiling $J(v) \le q\sum_{i\le b-a_v} K_{uv}(i) \le q^2$ (`0.7744` at `q=0.88`).
  - Proposition 2 provides a clean, non-trivial, tight Abel-summation proof of $|J(v)-J'(v)| \le q(\epsilon_{1,v}+\epsilon_{2,v}) + q^2\epsilon_{C,v}$ (and sharper $\ECDF$ version), directly illuminating why sub-probability contraction $q^2 < q < 1$ attenuates downstream tail error relative to committed first-hop RX error.
  - Corollary 1 gives an actionable tie-safe ranking stability guarantee covering both direct and relay branches, verified both on a worked 3-node example and across 1,000 random trials (`0` violations, max tightness `0.9613`, `548/548` decisive pairs) compiled directly against the unmodified C++ kernel header.
- **Assessment:** **Mathematically sound, self-contained, and independently verified.**

---

## 4. Simulation and Statistical Validation Reviewer Perspective

- **Integrity & Non-Alteration:** All 192 original JSON files, 12 SUMO scenario pairs, and 3 evaluated C++ sources passed SHA-256 bit-for-bit verification (`scripts/verify_integrity.py`). Zero new simulations or synthetic extrapolations were introduced.
- **Statistical Rigor:** Realization-level pairing ($n=6$ Moderate, $n=4$ Stress/Ablation) is respected consistently; Holm--Bonferroni correction across 108 predefined families, exact sign-flip tests, Cohen's $d_z$, and leave-one-realization-out checks are reported completely (Supplement Tables S4–S8). Marginal 95% $t$-CIs are cleanly distinguished from adjusted $p_H$, equal-realization-weighted step ECDFs avoid artificial smoothing and correlated-flow inference errors, and all $n=2$ blocks (`35 ms`, `100 ms` RLC, supplementary reporting) remain strictly descriptive.
- **Transparency:** The 15-file upstream diff (`patches/*.patch`), 4-realization calibration-overlap sensitivity (`Table S9`), `One hop` interpolation confound, and non-execution of a fresh clean-room ns-3 rerun are documented transparently.

---

## 5. Scientific Writing and Presentation Reviewer Perspective

- **Prose Quality:** Natural, restrained, IEEE-standard technical English throughout. Regex verification confirms **zero** occurrences of internal software-log jargon (`freeze`, `frozen`, `unseen`, `dominant pillar`, `cherry-picking`, `dual physics`, raw seeds `63601..63624`, or fabricated optimizer claims).
- **Typography & Visual Polish:** Both PDFs compile cleanly (`0` errors, `0` warnings, `0` undefined citations/references; `0` overfull hboxes in `BiRSR_IEEE_IoTJ_Final.pdf`). Every page of the manuscript (15/15) and Supplement (9/9) plus all 6 vector figures (`fig1..5`, `figS1`) were visually inspected at print scale: 8–9 pt effective print fonts, Okabe–Ito colorblind-safe and grayscale-distinguishable styling, crisp inline equation numbers, balanced final bibliography page, and all 41 bibliography entries verified (`Bazzi` byline fixed, `Nikooroo` pp. 45–52, `TS 136 322 V16.0.0`, proper diacritics).
- **Assessment:** **Publication-ready visual and editorial presentation.**

# Upstream ns-3.42 / 5G-LENA Patch Provenance

All 192 simulation runs in this study were executed using a single shared, project-maintained build of `ns-3.42` with the `5G-LENA` NR sidelink module (`contrib/nr`). All routing methods (`GEO`, `MinHop`, `ETX-2H`, `RA-SINR`, `2H-Ref`, `Bi-RSR`, and all ablation/sensitivity variants) ran on the **exact same compiled stack**. Routing decisions operate strictly at the network/forwarding layer (selecting the next-hop UE) and do not override NR-V2X Mode 2 MAC resource selection.

## Base Upstream Commits

- **ns-3 (`src/lte`)**: `c90c13b8310a813cf4eaf67a2c90df497bbd1965` (`ns-3.42`)
- **5G-LENA (`contrib/nr`)**: `c379a4c25df4b18bb1beb63b2b3e81fb1b90c738`
- **Modified files total**: **15 files** (`2` in `ns-3`, `13` in `contrib/nr`), captured verbatim in the two unified diff patches in this directory (`ns3-lte-rlc-um.patch` and `5glena-nr-sl-mode2.patch`).

## Inventory of the 15 Modified Files

### 1. `ns3-lte-rlc-um.patch` (2 files in `src/lte/model/`)

| File | Diff Size | Role |
| :--- | :--- | :--- |
| `src/lte/model/lte-rlc-um.h` | +5 / -0 | Declares passive static trace callback `m_birsrSlAdmission` on NR SL UM PDU admission. |
| `src/lte/model/lte-rlc-um.cc` | +6 / -1 | Emits `m_birsrSlAdmission(p, m_srcL2Id, m_dstL2Id, admitted, m_txBufferSize)` in `DoTransmitNrSlPdcpPdu` without altering UM buffering or reordering logic (`ReorderingTimer` default remains 100 ms; overridden to 20 ms via ns-3 attribute in primary runs). |

### 2. `5glena-nr-sl-mode2.patch` (13 files in `contrib/nr/model/`)

| File | Diff Size | Role |
| :--- | :--- | :--- |
| `model/nr-phy-mac-common.h` | +1 / -0 | Carries sidelink auxiliary metadata between PHY and MAC structures. |
| `model/nr-phy.cc` | +11 / -1 | Guards slot/subframe scheduling boundary handling for NR sidelink operations. |
| `model/nr-sl-phy-mac-common.h` | +1 / -0 | Extends sidelink PHY/MAC common descriptor fields. |
| `model/nr-sl-ue-mac-harq.h` | +8 / -0 | Declares passive HARQ buffer flush trace callback (`BirSrFlush`). |
| `model/nr-sl-ue-mac-harq.cc` | +57 / -30 | Fixes sidelink HARQ process retention/flush lifecycle and fires `BirSrFlush` trace hook. |
| `model/nr-sl-ue-mac-scheduler-fixed-mcs.h` | +5 / -1 | Declares pending-grant tracking helpers (`TrackPending`, `PrunePending`, `FilterTxOpportunities`). |
| `model/nr-sl-ue-mac-scheduler-fixed-mcs.cc` | +157 / -374 | Stabilizes Mode 2 dynamic fixed-MCS resource grant allocation and avoids conflicting overlapping pending grants across concurrent sidelink destinations. |
| `model/nr-sl-ue-mac.h` | +14 / -0 | Declares Mode 2 passive observability trace hooks (`BirSrReservation`, `BirSrFeedbackDecision`, `BirSrGrantIssued`, `BirSrSensingRx`, `BirSrBsr`, `BirSrHarqEnqueue`). |
| `model/nr-sl-ue-mac.cc` | +190 / -126 | Maintains Mode 2 sensing/grant/PSFCH/HARQ state consistency across multi-destination unicast + broadcast traffic and exports the six passive trace sources. |
| `model/nr-spectrum-phy.h` | +12 / -1 | Declares RF/control/feedback transmission and RX eligibility trace sources (`BirSrSlRfTx`, `BirSrSlCtrlTx`, `BirSrSlFeedbackTx`, `BirSrRxEligibility`). |
| `model/nr-spectrum-phy.cc` | +162 / -21 | Fixes sidelink half-duplex / multi-signal reception edge cases and emits passive RF/control/PSFCH TX and RX eligibility telemetry (`BirSrSlFeedbackTx` is exported but not subscribed to by the driver's PSCCH+PSSCH utilization accounting). |
| `model/nr-ue-phy.h` | +3 / -1 | Adjusts sidelink UE PHY state/helper interface. |
| `model/nr-ue-phy.cc` | +64 / -63 | Aligns NR sidelink UE PHY transmission/reception scheduling and PSCCH/PSSCH/PSFCH slot handling. |

## Important Qualification

- Do not describe this simulator as an "unmodified stock `ns-3`/`5G-LENA`" build. It is a **project-maintained `ns-3.42`/`5G-LENA` Mode 2 sidelink stack** in which all 15 modified files are shared identically by every routing method and ablation variant.
- Applying these patches requires checking out the exact upstream commits listed above:
  ```bash
  git -C /path/to/ns-3.42 apply /path/to/BiRSR-NR-V2X-Mode2/patches/ns3-lte-rlc-um.patch
  git -C /path/to/ns-3.42/contrib/nr apply /path/to/BiRSR-NR-V2X-Mode2/patches/5glena-nr-sl-mode2.patch
  ```

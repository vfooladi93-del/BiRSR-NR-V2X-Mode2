// SPDX-License-Identifier: GPL-2.0-only
// Strictly causal Bi-RSR 2-hop receding-horizon service kernel and matched baselines
// for 3GPP 5G NR-V2X Mode 2 multihop V2X evaluation.
#pragma once

#include "birsr-iotj-proto.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace birsriotj {

struct KernelConfig {
    bool urban = false;
    uint32_t mcs = 14;
    uint32_t maxAttempts = 5;
    double refRange = 200.0;
    TimeNs linkTtlNs = 1000 * MS;
    TimeNs destTtlNs = 4000 * MS;
    TimeNs serviceTtlNs = 1000 * MS;
    bool extrapolateDest = true;
    bool allowNegProgress = true;
};

struct OwnServiceSnapshot {
    uint64_t totalQueueBytes = 0;
    uint32_t maxHolMs = 0;
    double raFrac = -1.0;
    double busyFrac = 0.0;
};

struct RoutingDecision {
    std::optional<NodeId> nextHop;
    bool hadDestPos = false;
    bool directDstEligible = false;
    bool choseDirectDst = false;
    bool bypassedWeakDirect = false;
    size_t eligibleNbrs = 0;
    size_t poolSize = 0;
    // Menu contrast diagnostics (computed outside pure routing timer if desired)
    double sinrSpreadDb = -1.0;
    double queueSpreadBytes = -1.0;
    double holSpreadMs = -1.0;
    double raSpread = -1.0;
    bool hasQueueContrast = false;
};

// Discrete service-time PMF grid: Delta = 2.0 ms, up to 60 bins (120 ms)
constexpr double BIN_MS = 2.0;
constexpr int MAX_BINS = 60;
constexpr int MAX_TAIL_HOPS = 8;
constexpr int MAX_SPARSE_BINS = 16;

inline double normCdf(double z) {
    return 0.5 * (1.0 + std::erf(z * 0.70710678118654752440));
}

// 3GPP NR Table 1 (NrEesmIrT1) 50%-BLER SINR threshold (exact 9.15 dB at MCS 14)
inline double mcsThresholdDb(uint32_t mcs) {
    if (mcs == 14) return 9.15;
    return -4.5 + 0.975 * double(mcs);
}

// 3GPP TR 37.885 V2V distance-based SINR prior (10 dBm TX, 5.89 GHz)
inline double sinrPriorDb(double distM, bool urban) {
    double d = std::max(distM, 10.0);
    double gRef = urban ? 11.0 : 16.0;
    double eta = urban ? 3.0 : 2.2;
    return gRef - 10.0 * eta * std::log10(d / 100.0);
}

inline double expAge(double ageMs, double tauMs) {
    if (ageMs <= 0.0) return 1.0;
    return std::exp(-ageMs / tauMs);
}

inline double effectiveHopReach(bool urban, double refRange) {
    // True effective forward hop reach under 5G NR-V2X Mode 2 (10 dBm, MCS 14)
    double r = urban ? 95.0 : 170.0;
    return std::min(r, refRange);
}

struct HopParams {
    double distM = 100.0;
    // RX testimony (forward or reciprocal)
    bool hasFwdSinr = false;
    double fwdSinrDb = 0.0;
    double fwdRxOk = -1.0;
    double rxAgeMs = 1000.0;
    bool hasRevSinr = false;
    double revSinrDb = 0.0;
    double revRxOk = -1.0;
    // Sender PSFCH HARQ ACK observation (hop 1)
    bool hasAck = false;
    double ackEwma = -1.0;
    double ackAgeMs = 1000.0;
    // Transmitter-side TX queue & HoL
    bool hasTxState = false;
    double txQueueBytes = 0.0;
    double txHolMs = 0.0;
    double txAgeMs = 1000.0;
    // Transmitter-side Mode 2 RA sensing
    bool hasTxRa = false;
    double txRaFrac = 0.80;
    double txBusyFrac = 0.15;
    double txRaAgeMs = 1000.0;
    // Receiver-side Mode 2 local interference / occupancy
    bool hasRxBusy = false;
    double rxBusyFrac = 0.15;
    double rxBusyAgeMs = 1000.0;
    // Uncertified-ACK retained retry contention from preceding hop
    double extraRetryBusy = 0.0;
    // Feature toggles for exact ceteris-paribus ablations & AMPAD
    bool useRxTestimony = true;
    bool useRaState = true;
    bool useTxState = true;
    bool useAckObs = true;
    bool isHop2 = false;
    bool isVirtualFrontier = false;
};

struct HopKernelOut {
    std::array<std::pair<int, double>, MAX_SPARSE_BINS> nz{};
    int nnz = 0;
    double totalProb = 0.0;
    double firstAttemptProb = 0.0;
    double expectedDelayMs = 20.0;

    inline void addMass(int bin, double w) {
        if (w <= 1e-9) return;
        for (int i = 0; i < nnz; ++i) {
            if (nz[size_t(i)].first == bin) {
                nz[size_t(i)].second += w;
                return;
            }
        }
        if (nnz < MAX_SPARSE_BINS) {
            nz[size_t(nnz++)] = {bin, w};
        }
    }
};

// Closed-form quasi-static 3GPP NrEesmIrT1 HARQ-IR + Mode 2 RA + RLC TX sparse hop PMF
inline HopKernelOut computeHopPmf(const HopParams& hp, double extraAgeMs,
                                  int budgetBins, const KernelConfig& cfg) {
    HopKernelOut out{};
    if (budgetBins < 0) return out;
    int B = std::min(MAX_BINS, budgetBins);

    constexpr double TAU_RX_MS = 500.0;
    constexpr double TAU_RA_MS = 300.0;
    constexpr double TAU_TX_MS = 250.0;
    constexpr double SIGMA_0 = 3.8;      // 3GPP NrEesmIrT1 fading+interference dispersion (dB)
    constexpr double SIGMA_AGE = 2.8;    // Aging uncertainty spread (dB)
    constexpr double ETA_IR = 0.70;      // HARQ-IR combining efficiency
    constexpr double NOM_RA = 0.80;      // Prior Mode 2 candidate fraction
    constexpr double NOM_BUSY = 0.15;    // Prior local SCI occupancy

    double priorDb = sinrPriorDb(hp.distM, cfg.urban);
    double effSinrDb = priorDb;
    double rxFresh = 0.0;
    double obsRxOk = -1.0;

    if (hp.isVirtualFrontier) {
        // Match healthy nominal forward hop so long-progress relays beyond u's hearing edge
        // are not artificially handicapped against short relays with overheard 2nd hops
        effSinrDb = cfg.urban ? 14.5 : 16.5;
        rxFresh = 0.65;
    } else if (hp.useRxTestimony) {
        double aRx = expAge(hp.rxAgeMs + extraAgeMs, TAU_RX_MS);
        if (hp.hasFwdSinr) {
            effSinrDb = aRx * hp.fwdSinrDb + (1.0 - aRx) * priorDb;
            rxFresh = aRx;
            obsRxOk = hp.fwdRxOk;
        } else if (hp.hasRevSinr) {
            // Reciprocal large-scale LOS/NLOS visibility, discounted 2 dB for RX-side asymmetry
            effSinrDb = aRx * (hp.revSinrDb - 2.0) + (1.0 - aRx) * priorDb;
            rxFresh = 0.75 * aRx;
            obsRxOk = hp.revRxOk;
        } else {
            // Unverified 2nd-hop link (urban canyon NLOS caution vs open highway round-robin)
            effSinrDb = priorDb - (cfg.urban ? 4.5 : 0.5);
            rxFresh = 0.0;
        }
    }

    double sigmaEff = std::sqrt(SIGMA_0 * SIGMA_0 + (1.0 - rxFresh) * SIGMA_AGE * SIGMA_AGE);
    double gTh = mcsThresholdDb(cfg.mcs);

    // Transmitter-side & receiver-side Mode 2 RA sensing state
    double txRa = NOM_RA;
    double txBusy = NOM_BUSY;
    double rxBusy = NOM_BUSY;
    if (hp.useRaState) {
        if (hp.hasTxRa) {
            double aRa = expAge(hp.txRaAgeMs + extraAgeMs, TAU_RA_MS);
            if (hp.txRaFrac >= 0.0) txRa = aRa * hp.txRaFrac + (1.0 - aRa) * NOM_RA;
            if (hp.txBusyFrac >= 0.0) txBusy = aRa * hp.txBusyFrac + (1.0 - aRa) * NOM_BUSY;
        }
        if (hp.hasRxBusy && hp.rxBusyFrac >= 0.0) {
            double aRb = expAge(hp.rxBusyAgeMs + extraAgeMs, TAU_RA_MS);
            rxBusy = aRb * hp.rxBusyFrac + (1.0 - aRb) * NOM_BUSY;
        }
    }
    if (hp.useTxState && hp.extraRetryBusy > 0.0) {
        txBusy = std::min(1.0, txBusy + hp.extraRetryBusy);
    }

    // 3GPP TS 38.214 Step-6 Mode 2 saturation knee (zero reliability tax when clean resources >> X=20%)
    constexpr double RA_KNEE = 0.55;
    constexpr double BUSY_KNEE = 0.35;
    double eTxRa = (txRa < RA_KNEE) ? ((RA_KNEE - txRa) / RA_KNEE) : 0.0;
    double eTxBusy = (txBusy > BUSY_KNEE) ? ((txBusy - BUSY_KNEE) / (1.0 - BUSY_KNEE)) : 0.0;
    double eRxBusy = (rxBusy > BUSY_KNEE) ? ((rxBusy - BUSY_KNEE) / (1.0 - BUSY_KNEE)) : 0.0;

    // Correlated Mode 2 collision / half-duplex survival ceiling (0.88 baseline, TS 38.214 Step-6 knee)
    double sRa = 0.88 * (1.0 - 0.35 * eTxRa - 0.35 * eTxBusy) * (1.0 - 0.25 * eRxBusy);
    sRa = std::clamp(sRa, 0.30, 0.90);

    // Causal empirical observation: separate unicast PSFCH ACK (direct HARQ reliability)
    // from broadcast-beacon rxOk (un-HARQ'd 1-attempt decode, lifted across HARQ-IR retries)
    double empVal = -1.0;
    double empAlpha = 0.0;
    bool fromUnicastAck = false;
    if (hp.useAckObs && hp.hasAck && hp.ackEwma >= 0.0) {
        double aAck = expAge(hp.ackAgeMs + extraAgeMs, TAU_RX_MS);
        empVal = hp.ackEwma;
        empAlpha = aAck;
        fromUnicastAck = true;
        if (hp.useRxTestimony && obsRxOk >= 0.0) {
            empVal = 0.75 * hp.ackEwma + 0.25 * obsRxOk;
            empAlpha = std::max(aAck, rxFresh);
        }
    } else if (hp.useRxTestimony && obsRxOk >= 0.0) {
        empVal = obsRxOk;
        empAlpha = rxFresh;
    }
    double baseEmpW = fromUnicastAck ? 0.55 : (hp.isHop2 ? 0.15 : 0.25);
    double wEmp = (empVal >= 0.0 && empAlpha > 0.01) ? (baseEmpW * empAlpha) : 0.0;
    double empClamped = std::clamp(empVal, 0.02, 0.98);
    double liftSlope = fromUnicastAck ? 0.40 : 0.55;

    // Transmitter-side multi-TB RLC backlog + excess HoL beyond T2=8.25ms (1 TB = 480 B drains in 1 grant)
    double dTxMs = 0.0;
    double sTx = 1.0;
    if (hp.useTxState && hp.hasTxState) {
        double aTx = expAge(hp.txAgeMs + extraAgeMs, TAU_TX_MS);
        double qExcess = std::max(0.0, aTx * hp.txQueueBytes - 480.0);
        double hExcess = std::max(0.0, aTx * hp.txHolMs - 8.25);
        double extraTbs = qExcess / 480.0;
        dTxMs = extraTbs * 5.0 + 0.65 * hExcess;
        if (extraTbs > 0.0 || hExcess > 0.0) {
            sTx = 1.0 / (1.0 + 0.10 * extraTbs + 0.015 * hExcess);
        }
    }

    // Mode 2 initial access delay in [T1, T2] = [0.5, 8.25] ms
    double dRaMs = 2.5 + 2.5 * (1.0 - txRa) + 4.0 * eTxRa + 3.0 * eTxBusy;
    constexpr double TAU_HARQ_MS = 3.5;

    // Quasi-static HARQ-IR cumulative delivery over m = 1..A
    uint32_t A = std::max<uint32_t>(1, cfg.maxAttempts);
    double prevF = 0.0;
    double delayNum = 0.0;
    double totMass = 0.0;
    for (uint32_t m = 1; m <= A; ++m) {
        double irGain = ETA_IR * 10.0 * std::log10(double(m));
        double fPhy = normCdf((effSinrDb + irGain - gTh) / sigmaEff);
        double pBlend = fPhy;
        if (wEmp > 0.0) {
            double fEmp = 1.0 - std::pow(1.0 - empClamped, 1.0 + liftSlope * double(m - 1));
            pBlend = (1.0 - wEmp) * fPhy + wEmp * fEmp;
        }
        double curF = std::min(0.90, pBlend * sRa * sTx);
        if (curF < prevF) curF = prevF;
        double piM = curF - prevF;
        prevF = curF;
        if (m == 1) out.firstAttemptProb = piM;
        if (piM <= 1e-9) continue;

        double dm = dTxMs + dRaMs + double(m - 1) * TAU_HARQ_MS;
        double fBin = dm / BIN_MS;
        int bLo = int(std::floor(fBin));
        double frac = fBin - double(bLo);
        if (bLo <= B) {
            if (bLo >= 0) {
                double wLo = piM * (1.0 - frac);
                out.addMass(bLo, wLo);
                totMass += wLo;
                delayNum += wLo * dm;
            }
            if (bLo + 1 <= B && bLo + 1 >= 0 && frac > 1e-9) {
                double wHi = piM * frac;
                out.addMass(bLo + 1, wHi);
                totMass += wHi;
                delayNum += wHi * dm;
            }
        }
    }
    out.totalProb = totMass;
    out.expectedDelayMs = (totMass > 1e-9) ? (delayNum / totMass) : (double(B + 1) * BIN_MS);
    return out;
}

// Precomputed k-fold discrete convolution continuation table C_tab[k][u]
struct TailTable {
    std::array<std::array<double, MAX_BINS + 1>, MAX_TAIL_HOPS + 1> c{};
    double rEff = 150.0;
    bool initialized = false;

    void init(const KernelConfig& cfg) {
        rEff = effectiveHopReach(cfg.urban, cfg.refRange);
        HopParams typ{};
        typ.distM = 0.75 * rEff;
        typ.hasFwdSinr = true;
        typ.fwdSinrDb = cfg.urban ? 13.5 : 15.5;
        typ.rxAgeMs = 100.0;
        typ.hasTxRa = true;
        typ.txRaFrac = 0.80;
        typ.txBusyFrac = 0.15;
        typ.txRaAgeMs = 100.0;
        typ.hasRxBusy = true;
        typ.rxBusyFrac = 0.15;
        typ.rxBusyAgeMs = 100.0;
        typ.useRxTestimony = true;
        typ.useRaState = true;
        typ.useTxState = false;
        typ.useAckObs = false;
        auto hk = computeHopPmf(typ, 0.0, MAX_BINS, cfg);

        for (int u = 0; u <= MAX_BINS; ++u) c[0][size_t(u)] = 1.0;
        for (int k = 1; k <= MAX_TAIL_HOPS; ++k) {
            for (int u = 0; u <= MAX_BINS; ++u) {
                double s = 0.0;
                for (int i = 0; i < hk.nnz; ++i) {
                    int j = hk.nz[size_t(i)].first;
                    if (j <= u) s += hk.nz[size_t(i)].second * c[size_t(k - 1)][size_t(u - j)];
                }
                c[size_t(k)][size_t(u)] = s;
            }
        }
        initialized = true;
    }

    // Smooth monotonic continuous-progress continuation probability from non-destination node w
    // Continuous slope 1/rEff everywhere (zero flat floor for d < rEff!) and exact deadline cutoff
    inline double eval(double distRemM, int remHops, int remBins) const {
        if (remBins < 0 || remHops <= 0) return 0.0;
        int u = std::min(MAX_BINS, remBins);
        double r = 0.25 + distRemM / rEff;
        double capFactor = 1.0;
        if (r > double(remHops)) {
            capFactor = std::exp(-2.0 * (r - double(remHops)));
        }
        if (r < 1.0) {
            double c1 = c[1][size_t(u)];
            if (c1 <= 1e-9) return 0.0;
            return capFactor * std::pow(c1, r);
        }
        int k0 = std::min(MAX_TAIL_HOPS - 1, int(std::floor(r)));
        int k1 = std::min(MAX_TAIL_HOPS, k0 + 1);
        double f = std::clamp(r - double(k0), 0.0, 1.0);
        double c0 = c[size_t(k0)][size_t(u)];
        double c1 = c[size_t(k1)][size_t(u)];
        if (c0 <= 1e-9 || c1 <= 1e-9) return capFactor * ((1.0 - f) * c0 + f * c1);
        double val = std::exp((1.0 - f) * std::log(c0) + f * std::log(c1));
        if (r > double(MAX_TAIL_HOPS)) {
            val *= std::pow(0.85, r - double(MAX_TAIL_HOPS));
        }
        return capFactor * val;
    }
};

// Build HopParams for direct hop (u -> peer) using strictly causal local knowledge at u
inline HopParams buildHop1Params(NodeId peer, double distUV,
                                 const LocalKnowledge& k, const OwnServiceSnapshot& own,
                                 uint64_t ownDestQBytes, TimeNs nowNs,
                                 const KernelConfig& cfg,
                                 bool useRx, bool useRa, bool useTx, bool useAck) {
    HopParams hp{};
    hp.distM = distUV;
    hp.useRxTestimony = useRx;
    hp.useRaState = useRa;
    hp.useTxState = useTx;
    hp.useAckObs = useAck;

    auto itO = k.outLinks.find(peer);
    if (itO != k.outLinks.end()) {
        const auto& o = itO->second;
        if (o.lastTestimonyNs >= 0 && nowNs - o.lastTestimonyNs <= cfg.linkTtlNs && o.rxSinrDb > -900.0) {
            hp.hasFwdSinr = true;
            hp.fwdSinrDb = o.rxSinrDb;
            hp.fwdRxOk = o.rxOk;
            hp.rxAgeMs = double(nowNs - o.lastTestimonyNs) * 1e-6;
        }
        if (o.ackStampNs >= 0 && nowNs - o.ackStampNs <= cfg.serviceTtlNs && o.ackEwma >= 0.0) {
            hp.hasAck = true;
            hp.ackEwma = o.ackEwma;
            hp.ackAgeMs = double(nowNs - o.ackStampNs) * 1e-6;
        }
        if (o.serviceStampNs >= 0 && nowNs - o.serviceStampNs <= cfg.serviceTtlNs && o.busyFrac >= 0.0) {
            hp.hasRxBusy = true;
            hp.rxBusyFrac = o.busyFrac;
            hp.rxBusyAgeMs = double(nowNs - o.serviceStampNs) * 1e-6;
        }
    }
    hp.hasTxState = true;
    hp.txQueueBytes = double(ownDestQBytes) + 0.25 * double(own.totalQueueBytes);
    hp.txHolMs = double(own.maxHolMs);
    hp.txAgeMs = 0.0;
    hp.hasTxRa = (own.raFrac >= 0.0);
    hp.txRaFrac = own.raFrac;
    hp.txBusyFrac = own.busyFrac;
    hp.txRaAgeMs = 0.0;
    return hp;
}

// Build HopParams for 2nd hop (v -> w) strictly from u's local causal knowledge
inline HopParams buildHop2Params(NodeId v, NodeId w, double distVW,
                                 const LocalKnowledge& k, TimeNs nowNs,
                                 const KernelConfig& cfg, double retryContention,
                                 bool useRx, bool useRa, bool useTx, bool isVirtual) {
    HopParams hp{};
    hp.distM = distVW;
    hp.useRxTestimony = useRx;
    hp.useRaState = useRa;
    hp.useTxState = useTx;
    hp.useAckObs = false;
    hp.isHop2 = true;
    hp.extraRetryBusy = retryContention;
    hp.isVirtualFrontier = isVirtual;

    auto itV = k.outLinks.find(v);
    if (itV != k.outLinks.end()) {
        const auto& ov = itV->second;
        if (ov.serviceStampNs >= 0 && nowNs - ov.serviceStampNs <= cfg.serviceTtlNs) {
            double svcAgeMs = double(nowNs - ov.serviceStampNs) * 1e-6;
            hp.hasTxState = true;
            hp.txQueueBytes = double(ov.queueBytes);
            hp.txHolMs = double(ov.holMs);
            hp.txAgeMs = svcAgeMs;
            hp.hasTxRa = true;
            hp.txRaFrac = ov.raFrac;
            hp.txBusyFrac = ov.busyFrac;
            hp.txRaAgeMs = svcAgeMs;
        }
    }

    if (!isVirtual) {
        auto itFwd = k.directedEdges.find({v, w});
        if (itFwd != k.directedEdges.end() && nowNs - itFwd->second.stampNs <= cfg.linkTtlNs &&
            itFwd->second.rxSinrDb > -900.0) {
            hp.hasFwdSinr = true;
            hp.fwdSinrDb = itFwd->second.rxSinrDb;
            hp.fwdRxOk = itFwd->second.rxOk;
            hp.rxAgeMs = double(nowNs - itFwd->second.stampNs) * 1e-6;
        }
        auto itRev = k.directedEdges.find({w, v});
        if (itRev != k.directedEdges.end() && nowNs - itRev->second.stampNs <= cfg.linkTtlNs &&
            itRev->second.rxSinrDb > -900.0) {
            hp.hasRevSinr = true;
            hp.revSinrDb = itRev->second.rxSinrDb;
            hp.revRxOk = itRev->second.rxOk;
            if (!hp.hasFwdSinr) hp.rxAgeMs = double(nowNs - itRev->second.stampNs) * 1e-6;
        }
        auto itW = k.outLinks.find(w);
        if (itW != k.outLinks.end() && itW->second.serviceStampNs >= 0 &&
            nowNs - itW->second.serviceStampNs <= cfg.serviceTtlNs &&
            itW->second.busyFrac >= 0.0) {
            hp.hasRxBusy = true;
            hp.rxBusyFrac = itW->second.busyFrac;
            hp.rxBusyAgeMs = double(nowNs - itW->second.serviceStampNs) * 1e-6;
        }
    }
    return hp;
}

// Evaluate 2-hop receding-horizon timely-delivery probability for candidate next hop v
// Uses sparse PMF convolution (<= 10x10 ops) and pre-indexed adjacency for sub-slot speed!
inline double evaluateRhrCandidate(NodeId u, NodeId v, NodeId dst,
                                   double ownX, double ownY, double vX, double vY,
                                   double dstX, double dstY, double distVDst,
                                   int remHops, int budgetBins,
                                   const std::set<NodeId>& visited,
                                   const LocalKnowledge& k,
                                   const std::vector<std::vector<NodeId>>& freshAdj,
                                   const OwnServiceSnapshot& own,
                                   uint64_t ownDestQBytes, TimeNs nowNs,
                                   const KernelConfig& cfg, const TailTable& tail,
                                   bool use2Hop, bool useRxHop1, bool useRxHop2,
                                   bool useRa, bool useTx, bool useAck) {
    double distUV = std::hypot(ownX - vX, ownY - vY);
    auto hp1 = buildHop1Params(v, distUV, k, own, ownDestQBytes, nowNs, cfg,
                               useRxHop1, useRa, useTx, useAck);
    auto h1 = computeHopPmf(hp1, 0.0, budgetBins, cfg);
    if (h1.totalProb <= 1e-9) return 0.0;

    if (v == dst) return h1.totalProb;

    int remAfter1 = remHops - 1;
    if (remAfter1 <= 0) return 0.0;

    if (!use2Hop) {
        double val = 0.0;
        for (int i = 0; i < h1.nnz; ++i) {
            int j = h1.nz[size_t(i)].first;
            val += h1.nz[size_t(i)].second * tail.eval(distVDst, remAfter1, budgetBins - j);
        }
        return val;
    }

    // Pre-hoist tail geometry for fast inner convolution (no artificial retry tax on empty relays)
    double retryContention = 0.0;

    struct Hop2Cand {
        NodeId w;
        double distVW;
        double distWDst;
        bool isDst;
        bool isVirtual;
    };
    std::vector<Hop2Cand> h2List;
    h2List.reserve(8);
    double rEff = tail.rEff;

    bool hasEdgeVD = false;
    const bool hasAdj = (v < freshAdj.size() && !freshAdj[v].empty());
    if (hasAdj) {
        for (NodeId nb : freshAdj[v]) {
            if (nb == dst) { hasEdgeVD = true; break; }
        }
    }
    if (hasEdgeVD || distVDst <= 1.8 * rEff || remAfter1 == 1) {
        h2List.push_back({dst, distVDst, 0.0, true, false});
    }

    if (remAfter1 >= 2 && hasAdj) {
        std::vector<std::pair<double, Hop2Cand>> candW;
        candW.reserve(freshAdj[v].size());
        for (NodeId w : freshAdj[v]) {
            if (w == u || w == v || w == dst || visited.count(w)) continue;
            auto wPos = k.estPos(w, nowNs, cfg.linkTtlNs, cfg.extrapolateDest);
            if (!wPos) continue;
            double dWDst = std::hypot(wPos->first - dstX, wPos->second - dstY);
            if (dWDst >= distVDst - 1.0) continue;
            double dVW = std::hypot(vX - wPos->first, vY - wPos->second);
            candW.push_back({dWDst, Hop2Cand{w, dVW, dWDst, false, false}});
        }
        size_t keep = std::min<size_t>(5, candW.size());
        if (candW.size() > keep) {
            std::partial_sort(candW.begin(), candW.begin() + ptrdiff_t(keep), candW.end(),
                              [](const auto& a, const auto& b) { return a.first < b.first; });
        }
        for (size_t i = 0; i < keep; ++i) {
            h2List.push_back(candW[i].second);
        }
    }

    // Consistent frontier virtual 2nd hop strictly when dst is > 1 nominal hop beyond v
    if (remAfter1 >= 2 && distVDst > rEff) {
        h2List.push_back({v, rEff, distVDst - rEff, false, true});
    }

    double meanArrMs = h1.expectedDelayMs;
    double bestJ2 = 0.0;
    int remAfter2 = remAfter1 - 1;

    for (const auto& c2 : h2List) {
        auto hp2 = buildHop2Params(v, c2.w, c2.distVW, k, nowNs, cfg, retryContention,
                                   useRxHop2, useRa, useTx, c2.isVirtual);
        auto h2 = computeHopPmf(hp2, meanArrMs, budgetBins, cfg);
        if (h2.totalProb <= 1e-9) continue;

        double j2 = 0.0;
        if (c2.isDst) {
            for (int i = 0; i < h1.nnz; ++i) {
                int b1 = h1.nz[size_t(i)].first;
                double p1 = h1.nz[size_t(i)].second;
                for (int q = 0; q < h2.nnz; ++q) {
                    if (b1 + h2.nz[size_t(q)].first <= budgetBins) {
                        j2 += p1 * h2.nz[size_t(q)].second;
                    }
                }
            }
        } else {
            // Pre-hoist continuous remaining-hop demand r = 0.25 + d/rEff (zero flat floor!)
            double r = 0.25 + c2.distWDst / rEff;
            double scale = (r > double(remAfter2)) ? std::exp(-2.0 * (r - double(remAfter2))) : 1.0;
            if (r > double(MAX_TAIL_HOPS)) scale *= std::pow(0.85, r - double(MAX_TAIL_HOPS));
            if (r < 1.0) {
                const auto& row1 = tail.c[1];
                for (int i = 0; i < h1.nnz; ++i) {
                    int b1 = h1.nz[size_t(i)].first;
                    double p1 = h1.nz[size_t(i)].second;
                    for (int q = 0; q < h2.nnz; ++q) {
                        int bSum = b1 + h2.nz[size_t(q)].first;
                        if (bSum > budgetBins) continue;
                        int uRem = std::min(MAX_BINS, budgetBins - bSum);
                        double c1 = row1[size_t(uRem)];
                        if (c1 > 1e-9) {
                            j2 += p1 * h2.nz[size_t(q)].second * scale * std::pow(c1, r);
                        }
                    }
                }
            } else {
                int k0 = std::min(MAX_TAIL_HOPS - 1, int(std::floor(r)));
                int k1 = std::min(MAX_TAIL_HOPS, k0 + 1);
                double f = std::clamp(r - double(k0), 0.0, 1.0);
                const auto& row0 = tail.c[size_t(k0)];
                const auto& row1 = tail.c[size_t(k1)];
                for (int i = 0; i < h1.nnz; ++i) {
                    int b1 = h1.nz[size_t(i)].first;
                    double p1 = h1.nz[size_t(i)].second;
                    for (int q = 0; q < h2.nnz; ++q) {
                        int bSum = b1 + h2.nz[size_t(q)].first;
                        if (bSum > budgetBins) continue;
                        int uRem = std::min(MAX_BINS, budgetBins - bSum);
                        double tVal = scale * ((1.0 - f) * row0[size_t(uRem)] + f * row1[size_t(uRem)]);
                        j2 += p1 * h2.nz[size_t(q)].second * tVal;
                    }
                }
            }
        }
        if (j2 > bestJ2) bestJ2 = j2;
    }

    return bestJ2;
}

inline double causalEtxProb(const OutLinkInfo& o, double distM, TimeNs nowNs,
                            const KernelConfig& cfg) {
    double priorP = normCdf((sinrPriorDb(distM, cfg.urban) + 3.5 - mcsThresholdDb(cfg.mcs)) / 4.2);
    if (o.ackEwma >= 0.0 && o.ackStampNs >= 0 && nowNs - o.ackStampNs <= cfg.serviceTtlNs) {
        return std::clamp(o.ackEwma, 0.08, 0.98);
    }
    if (o.rxOk >= 0.0 && o.lastTestimonyNs >= 0 && nowNs - o.lastTestimonyNs <= cfg.linkTtlNs) {
        double p = std::max(o.rxOk, 1.0 - std::pow(1.0 - std::clamp(o.rxOk, 0.02, 0.98), 2.5));
        if (o.rxSinrDb > -900.0) {
            double ps = normCdf((o.rxSinrDb + 3.5 - mcsThresholdDb(cfg.mcs)) / 4.2);
            p = 0.5 * p + 0.5 * ps;
        }
        return std::clamp(p, 0.08, 0.98);
    }
    if (o.rxSinrDb > -900.0 && o.lastTestimonyNs >= 0 && nowNs - o.lastTestimonyNs <= cfg.linkTtlNs) {
        double ps = normCdf((o.rxSinrDb + 3.5 - mcsThresholdDb(cfg.mcs)) / 4.2);
        return std::clamp(ps, 0.08, 0.98);
    }
    return std::clamp(priorP, 0.08, 0.95);
}

inline double causalEdgeEtxProb(NodeId a, NodeId b, double distM, const LocalKnowledge& k,
                                TimeNs nowNs, const KernelConfig& cfg) {
    auto itF = k.directedEdges.find({a, b});
    if (itF != k.directedEdges.end() && nowNs - itF->second.stampNs <= cfg.linkTtlNs &&
        itF->second.rxSinrDb > -900.0) {
        double ps = normCdf((itF->second.rxSinrDb + 3.5 - mcsThresholdDb(cfg.mcs)) / 4.2);
        if (itF->second.rxOk >= 0.0) {
            double po = 1.0 - std::pow(1.0 - std::clamp(itF->second.rxOk, 0.02, 0.98), 2.5);
            return std::clamp(0.5 * ps + 0.5 * po, 0.08, 0.98);
        }
        return std::clamp(ps, 0.08, 0.98);
    }
    auto itR = k.directedEdges.find({b, a});
    if (itR != k.directedEdges.end() && nowNs - itR->second.stampNs <= cfg.linkTtlNs &&
        itR->second.rxSinrDb > -900.0) {
        double ps = normCdf((itR->second.rxSinrDb - 2.0 + 3.5 - mcsThresholdDb(cfg.mcs)) / 4.2);
        return std::clamp(ps, 0.08, 0.96);
    }
    double priorP = normCdf((sinrPriorDb(distM, cfg.urban) - 2.0 + 3.5 - mcsThresholdDb(cfg.mcs)) / 4.2);
    return std::clamp(priorP, 0.08, 0.90);
}

// Main strictly causal routing decision function (shared across all 10 methods)
inline RoutingDecision selectNextHop(const std::string& method,
                                     NodeId u, const DataHeader& hdr,
                                     double ownX, double ownY, TimeNs nowNs,
                                     const LocalKnowledge& k,
                                     const OwnServiceSnapshot& own,
                                     const std::function<uint64_t(NodeId)>& getDestQBytes,
                                     bool requireMutual,
                                     const KernelConfig& cfg,
                                     const TailTable& tail) {
    RoutingDecision res{};
    std::set<NodeId> visited(hdr.visited.begin(), hdr.visited.end());
    auto dstPosOpt = k.estPos(hdr.dst, nowNs, cfg.destTtlNs, cfg.extrapolateDest);
    res.hadDestPos = dstPosOpt.has_value();

    std::vector<NodeId> cands;
    cands.reserve(k.outLinks.size());
    for (const auto& [peer, o] : k.outLinks) {
        if (peer == u || visited.count(peer)) continue;
        bool ok = requireMutual
                      ? (o.lastTestimonyNs >= 0 && nowNs - o.lastTestimonyNs <= cfg.linkTtlNs)
                      : (o.lastDirectBeaconNs >= 0 && nowNs - o.lastDirectBeaconNs <= cfg.linkTtlNs);
        if (!ok) continue;
        if (hdr.remaining == 1 && peer != hdr.dst) continue;
        cands.push_back(peer);
    }
    res.eligibleNbrs = cands.size();
    if (cands.empty()) return res;

    bool dstInCands = (std::find(cands.begin(), cands.end(), hdr.dst) != cands.end());
    res.directDstEligible = dstInCands;

    if (!dstPosOpt) {
        if (dstInCands) {
            res.nextHop = hdr.dst;
            res.choseDirectDst = true;
            res.poolSize = 1;
        }
        return res;
    }

    double dstX = dstPosOpt->first, dstY = dstPosOpt->second;
    double selfDist = std::hypot(ownX - dstX, ownY - dstY);

    bool isRhrFamily = (method == "BIRSR" || method == "BIRSR_1HOP" || method == "BIRSR_NO_RX" ||
                        method == "BIRSR_NO_RA" || method == "BIRSR_NO_TX" || method == "AMPAD");

    // Pre-index fresh 2-hop adjacency ONCE into flat vector (for RHR 2-hop lookahead or MINHOP BFS)
    std::vector<std::vector<NodeId>> freshAdj;
    std::map<NodeId, uint32_t> bfsDist;
    if (method == "MINHOP") {
        std::map<NodeId, std::vector<NodeId>> revAdj;
        for (const auto& [edge, de] : k.directedEdges) {
            if (nowNs - de.stampNs <= cfg.linkTtlNs) revAdj[edge.second].push_back(edge.first);
        }
        std::queue<NodeId> q;
        bfsDist[hdr.dst] = 0;
        q.push(hdr.dst);
        while (!q.empty()) {
            NodeId cur = q.front();
            q.pop();
            uint32_t d = bfsDist[cur];
            if (d >= hdr.remaining) continue;
            auto itR = revAdj.find(cur);
            if (itR == revAdj.end()) continue;
            for (NodeId prev : itR->second) {
                if (visited.count(prev) || bfsDist.count(prev)) continue;
                bfsDist[prev] = d + 1;
                q.push(prev);
            }
        }
    } else if (isRhrFamily && method != "BIRSR_1HOP") {
        NodeId maxId = std::max(u, hdr.dst);
        for (NodeId peer : cands) maxId = std::max(maxId, peer);
        for (const auto& [edge, de] : k.directedEdges) {
            maxId = std::max({maxId, edge.first, edge.second});
        }
        freshAdj.resize(size_t(maxId) + 1);
        for (const auto& [edge, de] : k.directedEdges) {
            if (nowNs - de.stampNs > cfg.linkTtlNs) continue;
            freshAdj[edge.first].push_back(edge.second);
            freshAdj[edge.second].push_back(edge.first);
        }
        for (NodeId peer : cands) {
            auto& vec = freshAdj[peer];
            if (vec.size() > 1) {
                std::sort(vec.begin(), vec.end());
                vec.erase(std::unique(vec.begin(), vec.end()), vec.end());
            }
        }
    }

    struct CandInfo {
        NodeId id;
        double x, y;
        double distUV;
        double distToDst;
        double progress;
        double rxSinrDb;
        double linkProb;
        uint32_t qBytes;
        uint32_t holMs;
        double raFrac;
        double busyFrac;
        bool hasService;
        bool hasVerified2HopToDst;
        uint32_t bfsHops;
    };

    std::vector<CandInfo> posCands, allCands;
    posCands.reserve(cands.size());
    allCands.reserve(cands.size());
    for (NodeId peer : cands) {
        auto pPos = k.estPos(peer, nowNs, cfg.linkTtlNs, cfg.extrapolateDest);
        if (!pPos) {
            if (peer == hdr.dst) pPos = dstPosOpt;
            else continue;
        }
        double px = pPos->first, py = pPos->second;
        double dUV = std::hypot(ownX - px, ownY - py);
        double dRem = (peer == hdr.dst) ? 0.0 : std::hypot(px - dstX, py - dstY);
        double prog = selfDist - dRem;
        const auto& o = k.outLinks.at(peer);
        bool hasSvc = (o.serviceStampNs >= 0 && nowNs - o.serviceStampNs <= cfg.serviceTtlNs);
        double lp = causalEtxProb(o, dUV, nowNs, cfg);
        bool v2d = false;
        if (peer != hdr.dst && hdr.remaining >= 2) {
            auto itF = k.directedEdges.find({peer, hdr.dst});
            auto itR = k.directedEdges.find({hdr.dst, peer});
            if ((itF != k.directedEdges.end() && nowNs - itF->second.stampNs <= cfg.linkTtlNs) ||
                (itR != k.directedEdges.end() && nowNs - itR->second.stampNs <= cfg.linkTtlNs)) {
                v2d = true;
            }
        }
        uint32_t bh = (peer == hdr.dst) ? 0u : (bfsDist.count(peer) ? bfsDist[peer] : 999u);
        CandInfo ci{peer, px, py, dUV, dRem, prog, o.rxSinrDb, lp,
                    hasSvc ? o.queueBytes : 0u,
                    hasSvc ? o.holMs : 0u,
                    hasSvc ? o.raFrac : -1.0,
                    hasSvc ? o.busyFrac : -1.0,
                    hasSvc, v2d, bh};
        allCands.push_back(ci);
        if (peer == hdr.dst || prog > 0.0 || v2d) posCands.push_back(ci);
    }

    auto& poolCands = !posCands.empty() ? posCands : (cfg.allowNegProgress ? allCands : posCands);
    res.poolSize = poolCands.size();
    if (poolCands.empty()) return res;

    // Regime contrast diagnostics across competing candidates
    if (poolCands.size() >= 2) {
        double minS = 1e9, maxS = -1e9, minR = 1e9, maxR = -1e9;
        uint32_t minQ = UINT32_MAX, maxQ = 0, minH = UINT32_MAX, maxH = 0;
        int nS = 0, nQ = 0, nR = 0;
        for (const auto& c : poolCands) {
            if (c.rxSinrDb > -900.0) { minS = std::min(minS, c.rxSinrDb); maxS = std::max(maxS, c.rxSinrDb); nS++; }
            if (c.hasService) {
                minQ = std::min(minQ, c.qBytes); maxQ = std::max(maxQ, c.qBytes);
                minH = std::min(minH, c.holMs); maxH = std::max(maxH, c.holMs);
                nQ++;
                if (c.raFrac >= 0.0) { minR = std::min(minR, c.raFrac); maxR = std::max(maxR, c.raFrac); nR++; }
            }
        }
        if (nS >= 2) res.sinrSpreadDb = maxS - minS;
        if (nQ >= 2) {
            res.queueSpreadBytes = double(maxQ - minQ);
            res.holSpreadMs = double(maxH - minH);
            res.hasQueueContrast = (minQ == 0 && maxQ > 0);
        }
        if (nR >= 2) res.raSpread = maxR - minR;
    }

    double budgetMs = double(hdr.deadlineNs - nowNs) * 1e-6;
    int budgetBins = std::clamp(int(std::floor(budgetMs / BIN_MS)), 0, MAX_BINS);
    double rEff = tail.rEff;

    NodeId bestNode = poolCands[0].id;
    if (isRhrFamily) {
        bool use2Hop = (method != "BIRSR_1HOP");
        // AMPAD (Becker et al., T-ITS 2025): full-strength 2-hop deadline DP using 1-hop link
        // reliability + local ACK, WITHOUT relay Mode 2 RA, relay TX queues, or 2nd-hop RX SINR!
        bool useRxHop1 = (method != "BIRSR_NO_RX");
        bool useRxHop2 = (method != "BIRSR_NO_RX" && method != "AMPAD");
        bool useRa = (method != "BIRSR_NO_RA" && method != "AMPAD");
        bool useTx = (method != "BIRSR_NO_TX" && method != "AMPAD");
        bool useAck = true;

        double bestJ = -1.0;
        double bestTieDist = std::numeric_limits<double>::infinity();
        for (const auto& c : poolCands) {
            double jVal = evaluateRhrCandidate(
                u, c.id, hdr.dst, ownX, ownY, c.x, c.y, dstX, dstY, c.distToDst,
                int(hdr.remaining), budgetBins, visited, k, freshAdj, own, getDestQBytes(c.id),
                nowNs, cfg, tail, use2Hop, useRxHop1, useRxHop2, useRa, useTx, useAck);
            if (jVal > bestJ + 1e-9 ||
                (std::abs(jVal - bestJ) <= 1e-9 &&
                 (c.distToDst < bestTieDist - 1e-6 ||
                  (std::abs(c.distToDst - bestTieDist) <= 1e-6 && c.id < bestNode)))) {
                bestJ = jVal;
                bestTieDist = c.distToDst;
                bestNode = c.id;
            }
        }
    } else {
        double bestScore = std::numeric_limits<double>::infinity();
        for (const auto& c : poolCands) {
            double score = c.distToDst; // GEO
            if (method == "MINHOP") {
                double estH = (c.id == hdr.dst)
                                  ? 1.0
                                  : ((c.bfsHops < 999u) ? double(c.bfsHops + 1)
                                                        : (1.0 + std::ceil(c.distToDst / rEff)));
                score = estH * 1000.0 + c.distToDst * 0.01;
            } else if (method == "ETX") {
                double etxReach = cfg.urban ? 155.0 : 215.0;
                double etx1 = 1.0 / c.linkProb;
                if (c.id == hdr.dst) {
                    score = etx1;
                } else {
                    double remEtx = (c.distToDst / etxReach) * 1.15;
                    if (hdr.remaining >= 2 && (c.hasVerified2HopToDst || c.distToDst <= 1.6 * etxReach)) {
                        double p2 = causalEdgeEtxProb(c.id, hdr.dst, c.distToDst, k, nowNs, cfg);
                        remEtx = std::min(remEtx + 1.05, 1.0 / p2);
                    } else {
                        remEtx = std::max(1.10, remEtx);
                    }
                    score = etx1 + remEtx;
                }
            } else if (method == "RA_SINR") {
                double gTh = mcsThresholdDb(cfg.mcs);
                double sinr = (c.rxSinrDb > -900.0) ? c.rxSinrDb : sinrPriorDb(c.distUV, cfg.urban);
                double sinrDeficit = std::max(0.0, (gTh + 4.0) - sinr);
                double linkPen = 1.0 / c.linkProb + 0.25 * sinrDeficit;
                if (c.id == hdr.dst) {
                    score = linkPen;
                } else {
                    double ra = (c.raFrac >= 0.0) ? c.raFrac : 0.75;
                    double busy = (c.busyFrac >= 0.0) ? c.busyFrac : 0.15;
                    double raPen = 1.8 * (1.0 - ra) + 1.5 * busy;
                    double remPen = std::max(1.0, c.distToDst / rEff) * 1.25;
                    score = linkPen + raPen + remPen;
                }
            } else if (method == "CL_BASIC") {
                double estRemHops = (c.id == hdr.dst) ? 0.0 : (c.distToDst / cfg.refRange);
                double qPen = (c.id == hdr.dst) ? 0.0 : (double(c.qBytes) / 400.0 * 4.0 + double(c.holMs) * 0.5);
                double raPen = (c.id == hdr.dst) ? 0.0 : ((c.raFrac >= 0.0) ? (1.0 - c.raFrac) * 15.0 : 5.0);
                double rxPen = (1.0 / c.linkProb - 1.0) * 12.0;
                score = estRemHops * 10.0 + qPen + raPen + rxPen;
            }
            if (score < bestScore || (score == bestScore && c.id < bestNode)) {
                bestScore = score;
                bestNode = c.id;
            }
        }
    }

    res.nextHop = bestNode;
    res.choseDirectDst = (bestNode == hdr.dst);
    res.bypassedWeakDirect = (dstInCands && bestNode != hdr.dst);
    return res;
}

} // namespace birsriotj

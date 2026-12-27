// SPDX-License-Identifier: GPL-2.0-only
// Standalone offline mathematical and serialization unit verification for Bi-RSR.
// Links directly against the unmodified src/birsr/examples/birsr-iotj-{proto,kernel}.h.
// Executes ZERO network simulations.

#include "birsr-iotj-kernel.h"
#include "birsr-iotj-proto.h"

#include <cassert>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <random>
#include <vector>

using namespace birsriotj;

static double evalDensePmfBin(const HopKernelOut& k, int bin) {
    for (int i = 0; i < k.nnz; ++i) {
        if (k.nz[size_t(i)].first == bin) return k.nz[size_t(i)].second;
    }
    return 0.0;
}

static double cdfDiscrepancy(const HopKernelOut& a, const HopKernelOut& b, int B) {
    double cumA = 0.0, cumB = 0.0, maxDiff = 0.0;
    for (int j = 0; j <= B; ++j) {
        cumA += evalDensePmfBin(a, j);
        cumB += evalDensePmfBin(b, j);
        maxDiff = std::max(maxDiff, std::abs(cumA - cumB));
    }
    return maxDiff;
}

static double l1Discrepancy(const HopKernelOut& a, const HopKernelOut& b, int B) {
    double s = 0.0;
    for (int j = 0; j <= B; ++j) {
        s += std::abs(evalDensePmfBin(a, j) - evalDensePmfBin(b, j));
    }
    return s;
}

static int minSupportBin(const HopKernelOut& k) {
    int m = 1000000;
    for (int i = 0; i < k.nnz; ++i) {
        if (k.nz[size_t(i)].second > 0.0) m = std::min(m, k.nz[size_t(i)].first);
    }
    return m;
}

int main() {
    std::cout << std::fixed << std::setprecision(8);
    KernelConfig cfg{};
    cfg.urban = true;
    cfg.mcs = 14;
    cfg.maxAttempts = 5;
    cfg.refRange = 200.0;

    TailTable tail;
    tail.init(cfg);
    constexpr double Q_BOUND = 0.88;
    constexpr double TIE_TOL = 1e-9;

    // 1. Wire serialization byte-length & sentinel verification
    {
        WireBeacon wb{};
        wb.sender = 7; wb.stampMs = 12345;
        wb.xQ = qPos(123.5); wb.yQ = qPos(-45.25);
        wb.vxQ = qVel(12.35); wb.vyQ = qVel(-3.10);
        wb.flags = 1; wb.qBytes16 = uint16_t((480ULL + 8ULL) / 16ULL);
        wb.holMs = 15; wb.raPct = 255; wb.busyPct = qPct(0.24);
        wb.nbrs.push_back({11, qSinr(std::numeric_limits<double>::quiet_NaN()), 255});
        wb.nbrs.push_back({12, qSinr(14.5), qPct(0.92)});
        wb.pos.push_back({20, qPos(200.0), qPos(100.0), qVel(5.0), qVel(0.0), 150, 2, 1});
        auto enc = encodeBeacon(wb, true);
        assert(enc.size() == 24 + 4 * wb.nbrs.size() + 14 * wb.pos.size());
        auto dec = decodeBeacon(enc);
        assert(dec.has_value() && dec->nbrs[0].sinrQ == int8_t(-128) && dec->raPct == 255);

        DataHeader dh{};
        dh.packetId = 42; dh.generatedNs = 3000 * MS; dh.deadlineNs = 3050 * MS;
        dh.src = 1; dh.dst = 9; dh.prevHop = 1; dh.nextHop = 3;
        dh.hopCap = 10; dh.remaining = 9; dh.fg = 1;
        dh.visited = {1, 3};
        auto denc = encodeDataHeader(dh);
        assert(denc.size() == 38 + 2 * dh.visited.size());
        auto ddec = decodeDataHeader(denc);
        assert(ddec.has_value() && ddec->second == denc.size());
        std::cout << "[PASS 1] Wire formats exact: beacon=24+4n+14p (" << enc.size()
                  << " B), data_hdr=38+2v (" << denc.size() << " B), sentinels=-128/255.\n";
    }

    // 2. Proposition 1: fractional interpolation, truncated-mean shift, strict sub-reach decrease,
    //    exact ceiling q^2 = 0.7744, and 3-node frontier reversal example
    {
        HopParams hp1{};
        hp1.distM = 75.0; hp1.hasFwdSinr = true; hp1.fwdSinrDb = 16.0; hp1.fwdRxOk = 0.95; hp1.rxAgeMs = 10.0;
        hp1.hasTxRa = true; hp1.txRaFrac = 0.80; hp1.txBusyFrac = 0.15; hp1.txRaAgeMs = 0.0;
        hp1.hasRxBusy = true; hp1.rxBusyFrac = 0.15; hp1.rxBusyAgeMs = 0.0;
        HopParams hp2 = hp1;
        hp2.isHop2 = true;

        auto h1_b2 = computeHopPmf(hp1, 0.0, 2, cfg);
        auto h2_b2 = computeHopPmf(hp2, 0.0, 2, cfg);
        assert(minSupportBin(h1_b2) == 1 && minSupportBin(h2_b2) == 1);
        double conv_b2 = 0.0;
        for (int i = 0; i < h1_b2.nnz; ++i)
            for (int q = 0; q < h2_b2.nnz; ++q)
                if (h1_b2.nz[size_t(i)].first + h2_b2.nz[size_t(q)].first <= 2)
                    conv_b2 += h1_b2.nz[size_t(i)].second * h2_b2.nz[size_t(q)].second;
        assert(conv_b2 > 0.17 && conv_b2 < 0.18);

        auto h1_b3 = computeHopPmf(hp1, 0.0, 3, cfg);
        auto h1_b4 = computeHopPmf(hp1, 0.0, 4, cfg);
        assert(h1_b4.expectedDelayMs > h1_b3.expectedDelayMs);

        int sTest = 20;
        double prevC = 2.0;
        for (double d = 1.0; d < tail.rEff; d += 2.0) {
            double r = 0.25 + d / tail.rEff;
            double curC = (r < 1.0)
                ? std::pow(tail.c[1][size_t(sTest)], r)
                : ((1.0 - (r - std::floor(r))) * tail.c[size_t(std::floor(r))][size_t(sTest)]
                   + (r - std::floor(r)) * tail.c[size_t(std::floor(r) + 1)][size_t(sTest)]);
            assert(curC < prevC);
            prevC = curC;
        }
        double d15 = (1.5 - 0.25) * tail.rEff;
        double c_geom = tail.eval(d15, 8, 20);
        double c_arith = 0.5 * tail.c[1][20] + 0.5 * tail.c[2][20];
        assert(c_geom < c_arith);

        LocalKnowledge k{};
        k.self = 0;
        TimeNs nowNs = 5000 * MS;
        k.updateOwnPos(0.0, 0.0, 0.0, 0.0, nowNs, false);
        k.installPos(1, 75.0, 0.0, 0.0, 0.0, nowNs - 10 * MS, nowNs, 1, false, 6);
        k.installPos(2, 200.0, 0.0, 0.0, 0.0, nowNs - 10 * MS, nowNs, 1, true, 6);
        k.outLinks[1].lastTestimonyNs = nowNs - 10 * MS; k.outLinks[1].rxSinrDb = 16.0; k.outLinks[1].rxOk = 0.95;
        k.outLinks[2].lastTestimonyNs = nowNs - 10 * MS; k.outLinks[2].rxSinrDb = 4.0; k.outLinks[2].rxOk = 0.10;
        k.directedEdges[{1, 2}] = DirEdge{nowNs - 10 * MS, -2.0, 0.10};

        std::vector<std::vector<NodeId>> adj(3);
        adj[1] = {2}; adj[2] = {1};
        OwnServiceSnapshot own{}; own.raFrac = -1.0;
        std::set<NodeId> vis{0};

        double scoreDirect = evaluateRhrCandidate(0, 2, 2, 0, 0, 200, 0, 200, 0, 0.0, 10, 50,
                                                  vis, k, adj, own, 0, nowNs, cfg, tail,
                                                  true, true, true, true, true, true);
        double scoreRelayTerm = evaluateRhrCandidate(0, 1, 2, 0, 0, 75, 0, 200, 0, 125.0, 2, 50,
                                                     vis, k, adj, own, 0, nowNs, cfg, tail,
                                                     true, true, true, true, true, true);
        double scoreRelayFull = evaluateRhrCandidate(0, 1, 2, 0, 0, 75, 0, 200, 0, 125.0, 10, 50,
                                                     vis, k, adj, own, 0, nowNs, cfg, tail,
                                                     true, true, true, true, true, true);
        assert(scoreRelayTerm < scoreDirect && scoreRelayFull > scoreDirect && scoreRelayFull <= Q_BOUND * Q_BOUND + 1e-12);

        // Verify Corollary 1 margin on this exact 3-node example:
        // Margin J_full - D = 0.71166830 - 0.37328244 = 0.33838586.
        // With unchanged tail (eps_C = 0) and common link discrepancy eps <= 0.12:
        // Delta_relay + Delta_direct + tau_tie = 2*0.88*0.12 + 0.12 + 1e-9 = 0.331200001 < 0.33838586.
        double margin = scoreRelayFull - scoreDirect;
        double epsEx = 0.12;
        assert(margin > (2.0 * Q_BOUND + 1.0) * epsEx + TIE_TOL);

        std::cout << "[PASS 2] Prop. 1 checks: conv(3ms,3ms,b=2)=" << conv_b2
                  << ", mean(b=3/4)=" << h1_b3.expectedDelayMs << "/" << h1_b4.expectedDelayMs
                  << ", C_arith/C_geom(r=1.5)=" << c_arith << "/" << c_geom << "\n"
                  << "         3-node example: D=" << scoreDirect
                  << ", J_term=" << scoreRelayTerm
                  << ", J_full=" << scoreRelayFull
                  << ", margin=" << margin << " (> (1+2q)*0.12=" << (1.0 + 2.0 * Q_BOUND) * epsEx << ")\n";
    }

    // 3. Proposition 2 (CDF & L1 perturbation stability) & Corollary 1 across 1,000 random trials
    {
        std::mt19937_64 rng(20261227ULL);
        std::uniform_real_distribution<double> uSinr(-4.0, 22.0), uFrac(0.05, 0.98), uAge(0.0, 400.0);
        std::uniform_real_distribution<double> uQ(0.0, 2500.0), uH(0.0, 35.0), uDist(25.0, 190.0), uPert(-3.5, 3.5);
        std::uniform_int_distribution<int> uB(6, 55), uOpts(1, 7);

        auto evalFixedMenu = [&](const HopKernelOut& k1, const std::vector<HopKernelOut>& k2s,
                                 const std::vector<std::vector<double>>& tails, int B) {
            double best = 0.0;
            for (size_t m = 0; m < k2s.size(); ++m) {
                double s = 0.0;
                for (int i = 0; i < k1.nnz; ++i) {
                    int b1 = k1.nz[size_t(i)].first;
                    double p1 = k1.nz[size_t(i)].second;
                    for (int q = 0; q < k2s[m].nnz; ++q) {
                        int bSum = b1 + k2s[m].nz[size_t(q)].first;
                        if (bSum <= B) s += p1 * k2s[m].nz[size_t(q)].second * tails[m][size_t(B - bSum)];
                    }
                }
                best = std::max(best, s);
            }
            return best;
        };

        auto makeTailVec = [&](double distM, int remH, int B, bool isDst, double pertScale) {
            std::vector<double> v(size_t(B + 1), 0.0);
            if (isDst) { std::fill(v.begin(), v.end(), 1.0); return v; }
            double r = 0.25 + distM / tail.rEff;
            double sc = (r > double(remH)) ? std::exp(-2.0 * (r - double(remH))) : 1.0;
            if (r > double(MAX_TAIL_HOPS)) sc *= std::pow(0.85, r - double(MAX_TAIL_HOPS));
            for (int u = 0; u <= B; ++u) {
                double val = 0.0;
                if (r < 1.0) {
                    double c1 = tail.c[1][size_t(u)];
                    val = (c1 > 1e-9) ? sc * std::pow(c1, r) : 0.0;
                } else {
                    int k0 = std::min(MAX_TAIL_HOPS - 1, int(std::floor(r)));
                    int k1 = std::min(MAX_TAIL_HOPS, k0 + 1);
                    double f = std::clamp(r - double(k0), 0.0, 1.0);
                    val = sc * ((1.0 - f) * tail.c[size_t(k0)][size_t(u)] + f * tail.c[size_t(k1)][size_t(u)]);
                }
                v[size_t(u)] = std::clamp(val * pertScale, 0.0, 1.0);
            }
            return v;
        };

        double maxRatioCdf = 0.0, maxRatioL1 = 0.0;
        int corChecks = 0;
        for (int trial = 0; trial < 1000; ++trial) {
            int B = uB(rng), M = uOpts(rng);
            HopParams hp1{};
            hp1.distM = uDist(rng); hp1.hasFwdSinr = true; hp1.fwdSinrDb = uSinr(rng);
            hp1.fwdRxOk = uFrac(rng); hp1.rxAgeMs = uAge(rng);
            hp1.hasTxRa = true; hp1.txRaFrac = uFrac(rng); hp1.txBusyFrac = uFrac(rng) * 0.6;
            hp1.hasTxState = true; hp1.txQueueBytes = uQ(rng); hp1.txHolMs = uH(rng);
            auto k1 = computeHopPmf(hp1, 0.0, B, cfg);

            HopParams hp1p = hp1;
            hp1p.fwdSinrDb += uPert(rng);
            hp1p.txQueueBytes = std::max(0.0, hp1.txQueueBytes + uPert(rng) * 200.0);
            hp1p.txRaFrac = std::clamp(hp1.txRaFrac + uPert(rng) * 0.05, 0.05, 0.99);
            auto k1p = computeHopPmf(hp1p, 0.0, B, cfg);

            std::vector<HopKernelOut> k2s, k2ps;
            std::vector<std::vector<double>> ts, tps;
            double eps2_cdf = 0.0, eps2_l1 = 0.0, epsC = 0.0;
            for (int m = 0; m < M; ++m) {
                HopParams hp2{};
                hp2.distM = uDist(rng); hp2.hasFwdSinr = true; hp2.fwdSinrDb = uSinr(rng);
                hp2.fwdRxOk = uFrac(rng); hp2.rxAgeMs = uAge(rng); hp2.isHop2 = true;
                hp2.hasTxRa = true; hp2.txRaFrac = uFrac(rng); hp2.txBusyFrac = uFrac(rng) * 0.6;
                hp2.hasTxState = true; hp2.txQueueBytes = uQ(rng); hp2.txHolMs = uH(rng);
                auto k2 = computeHopPmf(hp2, k1.expectedDelayMs, B, cfg);

                HopParams hp2p = hp2;
                hp2p.fwdSinrDb += uPert(rng);
                hp2p.txBusyFrac = std::clamp(hp2.txBusyFrac + uPert(rng) * 0.05, 0.0, 0.99);
                auto k2p = computeHopPmf(hp2p, k1p.expectedDelayMs, B, cfg);

                eps2_cdf = std::max(eps2_cdf, cdfDiscrepancy(k2, k2p, B));
                eps2_l1 = std::max(eps2_l1, l1Discrepancy(k2, k2p, B));
                k2s.push_back(k2); k2ps.push_back(k2p);

                bool isDst = (m == 0);
                double dRem = isDst ? 0.0 : uDist(rng);
                double scPert = isDst ? 1.0 : std::clamp(1.0 + uPert(rng) * 0.04, 0.7, 1.3);
                auto tv = makeTailVec(dRem, 6, B, isDst, 1.0);
                auto tvp = makeTailVec(dRem, 6, B, isDst, scPert);
                for (int u = 0; u <= B; ++u) epsC = std::max(epsC, std::abs(tv[size_t(u)] - tvp[size_t(u)]));
                ts.push_back(tv); tps.push_back(tvp);
            }

            double J = evalFixedMenu(k1, k2s, ts, B);
            double Jp = evalFixedMenu(k1p, k2ps, tps, B);
            double diff = std::abs(J - Jp);

            double eps1_cdf = cdfDiscrepancy(k1, k1p, B);
            double eps1_l1 = l1Discrepancy(k1, k1p, B);
            double bndCdf = Q_BOUND * (eps1_cdf + eps2_cdf) + Q_BOUND * Q_BOUND * epsC;
            double bndL1 = Q_BOUND * (eps1_l1 + eps2_l1) + Q_BOUND * Q_BOUND * epsC;
            assert(eps1_cdf <= eps1_l1 + 1e-12 && diff <= bndCdf + 1e-12 && diff <= bndL1 + 1e-12);
            if (bndCdf > 1e-9) maxRatioCdf = std::max(maxRatioCdf, diff / bndCdf);
            if (bndL1 > 1e-9) maxRatioL1 = std::max(maxRatioL1, diff / bndL1);

            HopParams hpd{}; hpd.distM = uDist(rng); hpd.hasFwdSinr = true; hpd.fwdSinrDb = uSinr(rng);
            auto kd = computeHopPmf(hpd, 0.0, B, cfg);
            HopParams hpdp = hpd; hpdp.fwdSinrDb += uPert(rng);
            auto kdp = computeHopPmf(hpdp, 0.0, B, cfg);
            double D = kd.totalProb, Dp = kdp.totalProb, bndD = cdfDiscrepancy(kd, kdp, B);
            if (J - D > bndCdf + bndD + TIE_TOL) { assert(Jp - Dp > TIE_TOL); corChecks++; }
            else if (D - J > bndCdf + bndD + TIE_TOL) { assert(Dp - Jp > TIE_TOL); corChecks++; }
        }
        std::cout << "[PASS 3] Prop. 2 & Cor. 1 verified over 1,000 random trials: 0 violations "
                  << "(max |dJ|/bnd_CDF=" << maxRatioCdf << ", max |dJ|/bnd_L1=" << maxRatioL1
                  << ", " << corChecks << " decisive Cor. 1 pairs).\n";
    }
    std::cout << "ALL UNIT CHECKS PASSED.\n";
    return 0;
}

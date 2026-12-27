// SPDX-License-Identifier: GPL-2.0-only
// Clean, strictly causal 3GPP 5G NR-V2X Mode 2 multihop evaluation driver (Bi-RSR IoTJ v2).
// Preserves all 15 R5 upstream NR-V2X/RLC patches verbatim; zero oracle access.
#include "birsr-iotj-kernel.h"
#include "birsr-iotj-proto.h"
#include "ns3/birsr-job-tag.h"
#include "ns3/boolean.h"
#include "ns3/buildings-helper.h"
#include "ns3/cc-bwp-helper.h"
#include "ns3/command-line.h"
#include "ns3/config.h"
#include "ns3/double.h"
#include "ns3/enum.h"
#include "ns3/inet-socket-address.h"
#include "ns3/internet-stack-helper.h"
#include "ns3/ipv4-interface-container.h"
#include "ns3/ipv4-static-routing-helper.h"
#include "ns3/isotropic-antenna-model.h"
#include "ns3/lte-rlc-um.h"
#include "ns3/lte-sl-tft.h"
#include "ns3/lte-ue-rrc.h"
#include "ns3/mobility-building-info.h"
#include "ns3/mobility-helper.h"
#include "ns3/mobility-model.h"
#include "ns3/node-container.h"
#include "ns3/nr-amc.h"
#include "ns3/nr-helper.h"
#include "ns3/nr-point-to-point-epc-helper.h"
#include "ns3/nr-sl-comm-resource-pool-factory.h"
#include "ns3/nr-sl-helper.h"
#include "ns3/nr-sl-ue-mac-harq.h"
#include "ns3/nr-sl-ue-mac-scheduler-fixed-mcs.h"
#include "ns3/nr-sl-ue-mac.h"
#include "ns3/nr-spectrum-phy.h"
#include "ns3/nr-ue-net-device.h"
#include "ns3/nr-ue-phy.h"
#include "ns3/pointer.h"
#include "ns3/position-allocator.h"
#include "ns3/rng-seed-manager.h"
#include "ns3/simulator.h"
#include "ns3/udp-socket-factory.h"
#include "ns3/udp-socket.h"
#include "ns3/uinteger.h"
#include "ns3/waypoint-mobility-model.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <numeric>
#include <queue>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace ns3;
using namespace birsriotj;

namespace {

struct MobSample {
    int64_t t;
    uint32_t node;
    double x, y;
};

struct TrafficRow {
    int64_t t, deadline;
    uint64_t packet;
    uint32_t src, dst, bytes;
    int fg;
};

template <class T>
std::vector<T> ReadRows(const std::string& file) {
    std::vector<T> r;
    std::ifstream in(file);
    NS_ABORT_MSG_IF(!in, "cannot read " << file);
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream s(line);
        T v{};
        if constexpr (std::is_same_v<T, MobSample>) s >> v.t >> v.node >> v.x >> v.y;
        if constexpr (std::is_same_v<T, TrafficRow>)
            s >> v.t >> v.deadline >> v.packet >> v.src >> v.dst >> v.bytes >> v.fg;
        NS_ABORT_MSG_IF(!s, "malformed input " << file << ": " << line);
        r.push_back(v);
    }
    return r;
}

inline TimeNs NowNs() { return Simulator::Now().GetNanoSeconds(); }

struct PacketState {
    uint64_t id = 0;
    NodeId src = 0, dst = 0;
    bool fg = true;
    TimeNs genNs = 0, deadlineNs = 0;
    TimeNs deliveredNs = -1;
    uint32_t hops = 0;
    std::string terminalCause = "phy_harq_drop"; // Updated deterministically on drop/delivery
    bool finalized = false;
    std::set<NodeId> receivedAt; // Duplicate suppression per node
};

struct HopAttemptDiag {
    uint64_t packetId = 0;
    uint16_t hop = 0;
    bool fg = true;
    NodeId tx = 0, rx = 0;
    TimeNs offerNs = 0;
    TimeNs rxNs = -1;
    bool rlcAccepted = false;
    uint32_t estRelayQBytes = 0;
    uint32_t estRelayHolMs = 0;
    double estRxSinrDb = -999.0;
    double estRelayRa = -1.0;
};

struct PendingRlcJob {
    uint32_t dstL2 = 0;
    uint64_t bytes = 0;
    TimeNs admitNs = 0;
};

struct LocalRadioState {
    // Strictly local causal measurements from MAC/PHY/RLC callbacks
    std::map<std::pair<uint32_t, uint8_t>, uint32_t> lcidQueueBytes;
    std::map<std::pair<uint32_t, uint8_t>, uint32_t> lcidHolMs;
    uint64_t totalQueueBytes = 0;
    uint64_t exactQueueBytes = 0;
    uint32_t maxHolMs = 0;
    std::map<uint32_t, uint64_t> exactDestQueueBytes;
    std::map<BirSrJobKey, PendingRlcJob> pendingRlcJobs;
    double candidateFraction = -1.0;
    TimeNs candidateTimeNs = -1;
    std::deque<std::pair<TimeNs, uint32_t>> recentSensedSubch; // (timeNs, subchLen) in last 100ms
    uint32_t sensedSubchSum = 0;
    // Causal own kinematics from past local position readings
    bool hasLastPos = false;
    double lastX = 0, lastY = 0, vx = 0, vy = 0;
    TimeNs lastPosNs = -1;
    TimeNs lastDestRxNs = -10000000000LL;
    TimeNs lastDataActivityNs = -10000000000LL;
    uint64_t lastAdvQBytes = 0;
    double lastAdvRaFrac = -1.0;
    double lastAdvBusyFrac = 0.0;
};

struct RadioLedger {
    std::map<uint32_t, NodeId> l2ToNode;
    std::map<NodeId, uint32_t> nodeToL2;
    std::vector<LocalRadioState> local;
    std::vector<LocalKnowledge> know;
    std::map<NodeId, SlPsschUeMacStatParameters> latestPssch;
    std::map<NodeId, uint64_t> pendingCtrlRbNs;
    uint32_t infoL2 = 60000;
    uint32_t numSubch = 5;
    uint64_t slotNs = 250000;

    // Packet & job tracking (offline metrics only — never read by routers!)
    std::map<uint64_t, PacketState> packets;
    std::map<BirSrJobKey, HopAttemptDiag> dataJobs;
    std::set<uint64_t> beaconJobIds;

    // Aggregate radio accounting
    uint64_t beaconRbNs = 0, dataFgRbNs = 0, dataBgRbNs = 0;
    uint64_t beaconTxCount = 0, beaconRxPairs = 0;
    uint64_t dataRfAttempts = 0, psschRxTotal = 0, psschRxOk = 0;
    uint64_t harqAckTotal = 0, harqAckOk = 0;
    uint64_t totalScheduledRbs = 0, totalScheduledTx = 0;
    uint64_t rlcDataAccepted = 0, rlcDataRejected = 0;
    uint64_t rlcBeaconAccepted = 0, rlcBeaconRejected = 0;
    uint64_t harqEnqJobs = 0, rfSentJobs = 0, unicastRxOk = 0, unicastRxCorrupt = 0, unicastRxSci2Corrupt = 0;
    std::map<uint8_t, uint64_t> rxEligReasons;
    std::set<BirSrJobKey> enqSet, rfSet;

    void init(uint32_t n, uint32_t infoGroupL2, uint32_t nSubch, uint64_t sNs) {
        local.resize(n);
        know.resize(n);
        for (uint32_t i = 0; i < n; ++i) know[i].self = NodeId(i);
        infoL2 = infoGroupL2;
        numSubch = std::max<uint32_t>(1, nSubch);
        slotNs = sNs;
    }

    void updateOwnKinematics(NodeId n, double x, double y, TimeNs t) {
        auto& l = local[n];
        if (l.hasLastPos && t > l.lastPosNs) {
            double dt = double(t - l.lastPosNs) * 1e-9;
            if (dt >= 0.01) {
                double nvx = (x - l.lastX) / dt;
                double nvy = (y - l.lastY) / dt;
                l.vx = 0.5 * l.vx + 0.5 * nvx;
                l.vy = 0.5 * l.vy + 0.5 * nvy;
                l.lastX = x;
                l.lastY = y;
                l.lastPosNs = t;
            }
        } else if (!l.hasLastPos) {
            l.hasLastPos = true;
            l.lastX = x;
            l.lastY = y;
            l.lastPosNs = t;
        }
    }

    double localBusyFrac(NodeId n, TimeNs t) {
        auto& l = local[n];
        while (!l.recentSensedSubch.empty() && t - l.recentSensedSubch.front().first > 100 * MS) {
            l.sensedSubchSum -= l.recentSensedSubch.front().second;
            l.recentSensedSubch.pop_front();
        }
        // In 100 ms: (100ms / slotNs / 20) * 9 SL slots * numSubch subchannel-slots
        double cap = double((100 * MS) / slotNs / 20) * 9.0 * double(numSubch);
        return cap > 0 ? std::clamp(double(l.sensedSubchSum) / cap, 0.0, 1.0) : 0.0;
    }

    uint64_t localDestQueueBytes(NodeId n, NodeId peer) const {
        auto itL2 = nodeToL2.find(peer);
        if (itL2 == nodeToL2.end()) return 0;
        auto itQ = local[n].exactDestQueueBytes.find(itL2->second);
        return (itQ != local[n].exactDestQueueBytes.end()) ? itQ->second : 0ULL;
    }

    void Connect(Ptr<NrUeNetDevice> dev, NodeId n) {
        uint32_t l2 = dev->GetRrc()->GetSourceL2Id();
        l2ToNode[l2] = n;
        nodeToL2[n] = l2;
        auto mac = DynamicCast<NrSlUeMac>(dev->GetMac(0));
        auto phy = dev->GetPhy(0)->GetSpectrumPhy();
        PointerValue pv;
        mac->GetAttribute("NrSlUeMacHarq", pv);
        auto harq = pv.Get<NrSlUeMacHarq>();
        NS_ABORT_MSG_UNLESS(mac && phy && harq, "missing NR-SL device objects");

        NS_ABORT_MSG_UNLESS(mac->TraceConnectWithoutContext("BirSrBsr", MakeCallback(&RadioLedger::OnBsr, this, n)), "BirSrBsr");
        NS_ABORT_MSG_UNLESS(mac->TraceConnectWithoutContext("BirSrHarqEnqueue", MakeCallback(&RadioLedger::OnHarqEnq, this, n)), "BirSrHarqEnqueue");
        NS_ABORT_MSG_UNLESS(mac->TraceConnectWithoutContext("SensingAlgorithm", MakeCallback(&RadioLedger::OnSensing, this, n)), "SensingAlgorithm");
        NS_ABORT_MSG_UNLESS(mac->TraceConnectWithoutContext("BirSrSensingRx", MakeCallback(&RadioLedger::OnSenseRx, this, n)), "BirSrSensingRx");
        NS_ABORT_MSG_UNLESS(mac->TraceConnectWithoutContext("SlPsschScheduling", MakeCallback(&RadioLedger::OnPssch, this, n)), "SlPsschScheduling");
        NS_ABORT_MSG_UNLESS(phy->TraceConnectWithoutContext("BirSrSlRfTx", MakeCallback(&RadioLedger::OnRfTx, this, n)), "BirSrSlRfTx");
        NS_ABORT_MSG_UNLESS(phy->TraceConnectWithoutContext("BirSrSlCtrlTx", MakeCallback(&RadioLedger::OnCtrlTx, this, n)), "BirSrSlCtrlTx");
        NS_ABORT_MSG_UNLESS(phy->TraceConnectWithoutContext("BirSrRxEligibility", MakeCallback(&RadioLedger::OnRxElig, this, n)), "BirSrRxEligibility");
        NS_ABORT_MSG_UNLESS(phy->TraceConnectWithoutContext("RxPsschTraceUe", MakeCallback(&RadioLedger::OnRxData, this, n)), "RxPsschTraceUe");
        NS_ABORT_MSG_UNLESS(harq->TraceConnectWithoutContext("RxHarqFeedback", MakeCallback(&RadioLedger::OnHarqFb, this, n)), "RxHarqFeedback");
    }

    void ConnectAdmission() {
        LteRlcUm::m_birsrSlAdmission.ConnectWithoutContext(MakeCallback(&RadioLedger::OnAdmission, this));
    }
    void DisconnectAdmission() {
        LteRlcUm::m_birsrSlAdmission.DisconnectWithoutContext(MakeCallback(&RadioLedger::OnAdmission, this));
    }

    void OnBsr(NodeId n, const NrSlMacSapProvider::NrSlReportBufferStatusParameters& p) {
        auto& l = local[n];
        auto key = std::make_pair(p.dstL2Id, p.lcid);
        uint32_t old = l.lcidQueueBytes[key];
        l.totalQueueBytes = (l.totalQueueBytes >= old) ? (l.totalQueueBytes - old + p.txQueueSize) : p.txQueueSize;
        l.lcidQueueBytes[key] = p.txQueueSize;
        if (p.txQueueSize > 0) l.lcidHolMs[key] = p.txQueueHolDelay;
        else l.lcidHolMs.erase(key);
        uint32_t mh = 0;
        for (const auto& [k, h] : l.lcidHolMs) mh = std::max(mh, h);
        l.maxHolMs = mh;
    }

    void OnSensing(NodeId n, const NrSlUeMac::SensingTraceReport& r,
                   const std::list<SlResourceInfo>& c,
                   const std::list<SensingData>&,
                   const std::list<SfnSf>&) {
        auto& l = local[n];
        l.candidateTimeNs = NowNs();
        l.candidateFraction = r.m_initialCandidateResourcesSize
                                  ? double(c.size()) / double(r.m_initialCandidateResourcesSize)
                                  : -1.0;
    }

    void OnSenseRx(NodeId n, const SensingData& p) {
        auto& l = local[n];
        TimeNs t = NowNs();
        uint32_t len = std::max<uint32_t>(1, p.sbChLength);
        l.recentSensedSubch.emplace_back(t, len);
        l.sensedSubchSum += len;
        while (!l.recentSensedSubch.empty() && t - l.recentSensedSubch.front().first > 100 * MS) {
            l.sensedSubchSum -= l.recentSensedSubch.front().second;
            l.recentSensedSubch.pop_front();
        }
    }

    void OnPssch(NodeId n, SlPsschUeMacStatParameters p) {
        latestPssch[n] = p;
        totalScheduledRbs += p.rbLength;
        totalScheduledTx++;
    }

    void OnCtrlTx(NodeId n, ns3::Time dur, uint32_t bins) {
        pendingCtrlRbNs[n] += uint64_t(bins) * uint64_t(dur.GetNanoSeconds());
    }

    void OnHarqEnq(NodeId n, Ptr<const Packet> p, uint32_t, uint8_t) {
        auto& l = local[n];
        for (const auto& [k, bytes] : BirSrBytes(p)) {
            if ((k.first >> 63) == 0 && enqSet.insert(k).second) harqEnqJobs++;
            auto it = l.pendingRlcJobs.find(k);
            if (it != l.pendingRlcJobs.end()) {
                uint64_t dec = std::min(it->second.bytes, bytes);
                uint32_t dL2 = it->second.dstL2;
                l.exactQueueBytes = (l.exactQueueBytes >= dec) ? (l.exactQueueBytes - dec) : 0;
                auto itD = l.exactDestQueueBytes.find(dL2);
                if (itD != l.exactDestQueueBytes.end()) {
                    if (itD->second <= dec) l.exactDestQueueBytes.erase(itD);
                    else itD->second -= dec;
                }
                if (it->second.bytes <= bytes) l.pendingRlcJobs.erase(it);
                else it->second.bytes -= bytes;
            }
        }
    }

    uint32_t exactHolMs(NodeId n, TimeNs nowNs) {
        auto& l = local[n];
        uint32_t best = 0;
        for (auto it = l.pendingRlcJobs.begin(); it != l.pendingRlcJobs.end();) {
            TimeNs age = nowNs - it->second.admitNs;
            if (age > 600 * MS) {
                uint64_t dec = it->second.bytes;
                uint32_t dL2 = it->second.dstL2;
                l.exactQueueBytes = (l.exactQueueBytes >= dec) ? (l.exactQueueBytes - dec) : 0;
                auto itD = l.exactDestQueueBytes.find(dL2);
                if (itD != l.exactDestQueueBytes.end()) {
                    if (itD->second <= dec) l.exactDestQueueBytes.erase(itD);
                    else itD->second -= dec;
                }
                it = l.pendingRlcJobs.erase(it);
            } else {
                if (age > 0) best = std::max(best, uint32_t(age / MS));
                ++it;
            }
        }
        return best;
    }

    void OnRxElig(NodeId, uint16_t, uint32_t dst, uint64_t, uint8_t reason) {
        if (dst != infoL2) rxEligReasons[reason]++;
    }

    void OnRfTx(NodeId n, Ptr<const PacketBurst> pb, ns3::Time dur) {
        auto m = BirSrBytes(pb);
        auto itP = latestPssch.find(n);
        if (itP == latestPssch.end()) return;
        uint64_t dataNs = uint64_t(itP->second.rbLength) * uint64_t(dur.GetNanoSeconds());
        uint64_t ctrlNs = pendingCtrlRbNs[n];
        pendingCtrlRbNs[n] = 0;
        uint64_t totalNs = dataNs + ctrlNs;
        uint64_t totBytes = 0;
        for (const auto& [k, b] : m) totBytes += b;
        if (!totBytes) {
            beaconRbNs += totalNs;
            return;
        }
        uint64_t alloc = 0;
        size_t idx = 0;
        for (const auto& [k, b] : m) {
            uint64_t share = (++idx == m.size()) ? (totalNs - alloc) : (totalNs * b / totBytes);
            alloc += share;
            if ((k.first >> 63) != 0) {
                beaconRbNs += share;
            } else {
                dataRfAttempts++;
                if (rfSet.insert(k).second) rfSentJobs++;
                auto itPkt = packets.find(k.first);
                if (itPkt != packets.end() && itPkt->second.fg) dataFgRbNs += share;
                else dataBgRbNs += share;
            }
        }
    }

    void OnRxData(NodeId n, SlRxDataPacketTraceParams p) {
        psschRxTotal++;
        if (!p.m_corrupt) psschRxOk++;
        auto itDst = l2ToNode.find(p.m_dstL2Id);
        if (itDst != l2ToNode.end() && itDst->second == n) {
            if (p.m_sci2Corrupted) unicastRxSci2Corrupt++;
            else if (p.m_corrupt) unicastRxCorrupt++;
            else unicastRxOk++;
        }
        auto it = l2ToNode.find(p.m_srcL2Id);
        if (!p.m_sci2Corrupted && it != l2ToNode.end() && it->second != n && std::isfinite(p.m_sinr) && p.m_sinr > 0.0) {
            know[n].recordPhyRx(it->second, 10.0 * std::log10(p.m_sinr), !p.m_corrupt, NowNs());
        }
    }

    void OnHarqFb(NodeId n, const SlHarqInfo& f) {
        harqAckTotal++;
        if (f.IsReceivedOk()) harqAckOk++;
        auto it = l2ToNode.find(f.m_dstL2Id);
        if (it != l2ToNode.end()) {
            know[n].recordHarqAck(it->second, f.IsReceivedOk(), NowNs());
        }
    }

    void OnAdmission(Ptr<const Packet> p, uint32_t src, uint32_t dst, bool accepted, uint32_t) {
        auto itSrc = l2ToNode.find(src);
        TimeNs now = NowNs();
        for (const auto& [k, bytes] : BirSrBytes(p)) {
            if (accepted && itSrc != l2ToNode.end()) {
                auto& l = local[itSrc->second];
                l.exactQueueBytes += bytes;
                l.exactDestQueueBytes[dst] += bytes;
                auto it = l.pendingRlcJobs.find(k);
                if (it == l.pendingRlcJobs.end()) l.pendingRlcJobs[k] = PendingRlcJob{dst, bytes, now};
                else it->second.bytes += bytes;
            }
            if ((k.first >> 63) != 0) {
                if (accepted) rlcBeaconAccepted++;
                else rlcBeaconRejected++;
            } else {
                if (accepted) rlcDataAccepted++;
                else rlcDataRejected++;
                auto itJ = dataJobs.find(k);
                if (itJ != dataJobs.end()) itJ->second.rlcAccepted = accepted;
                if (!accepted) {
                    auto itP = packets.find(k.first);
                    if (itP != packets.end() && !itP->second.finalized) {
                        itP->second.terminalCause = "rlc_rejected";
                        itP->second.finalized = true;
                    }
                }
            }
        }
    }
};

struct RegimeDiag {
    uint64_t fgDecisions = 0, fgNoRoute = 0, fgDirectEligible = 0, fgDirectChosen = 0, fgWeakDirectBypassed = 0;
    uint64_t fgMultihopDec = 0, fgGe2Cand = 0;
    uint64_t fgNoDestPos = 0, fgHasDestPosNoCand = 0;
    uint64_t menuWithSinrContrast = 0, menuWithQueueContrast = 0, menuWithRaContrast = 0;
    double sinrSpreadSum = 0.0, queueSpreadSum = 0.0, holSpreadSum = 0.0, raSpreadSum = 0.0;
    uint64_t sinrSpreadN = 0, queueSpreadN = 0, raSpreadN = 0;
    uint64_t totalEligibleNbrsSum = 0;
    std::vector<double> decisionUs;
};

double quantile(std::vector<double> v, double q) {
    if (v.empty()) return -1.0;
    std::sort(v.begin(), v.end());
    if (v.size() == 1 || q <= 0.0) return v.front();
    if (q >= 1.0) return v.back();
    double pos = q * double(v.size() - 1);
    size_t lo = size_t(std::floor(pos));
    size_t hi = std::min(v.size() - 1, lo + 1);
    double frac = pos - double(lo);
    return v[lo] + frac * (v[hi] - v[lo]);
}

double meanVec(const std::vector<double>& v) {
    if (v.empty()) return -1.0;
    return std::accumulate(v.begin(), v.end(), 0.0) / double(v.size());
}

} // namespace

int main(int argc, char** argv) {
    uint32_t ueNum = 100, seed = 63621, run = 1, hopCap = 10;
    uint32_t rlcBuffer = 65536, mcs = 14, psfchPeriod = 4, t1 = 2, t2 = 33, maxAttempts = 5;
    uint32_t subchSize = 10, pscchRbs = 10;
    double txPower = 10.0, duration = 20.0, beaconHz = 5.0;
    uint32_t linkTtlMs = 1000, destTtlMs = 4000, serviceTtlMs = 1000;
    uint32_t maxNbr = 32, maxPos = 8, topoDepth = 6;
    bool urban = false, sensing = true, harqEnabled = true, dynamic = true;
    bool carryService = true, extrapolateDest = true, requireMutual = true, allowNegProgress = true;
    bool staggerFlows = true;
    uint32_t staggerSpanMs = 100;
    double refRange = 200.0;
    double deadlineScale = 1.0;
    double bgRateScale = 1.0;
    uint32_t reorderingTimerMs = 100;
    bool traceDiag = false;
    std::string suppMode = "passive"; // passive, event, random, voi
    std::string mobilityPath, trafficPath, method = "GEO", summaryPath = "summary.json";

    CommandLine cmd(__FILE__);
    cmd.AddValue("nodes", "Number of UEs", ueNum);
    cmd.AddValue("seed", "RNG seed", seed);
    cmd.AddValue("run", "RNG run", run);
    cmd.AddValue("duration", "Duration (s)", duration);
    cmd.AddValue("urban", "Urban V2V channel + buildings", urban);
    cmd.AddValue("mobility", "SUMO mobility waypoints file", mobilityPath);
    cmd.AddValue("traffic", "Traffic obligations file", trafficPath);
    cmd.AddValue("method", "Routing method: GEO, MINHOP, ETX, RA_SINR, AMPAD, BIRSR, BIRSR_1HOP, BIRSR_NO_RX, BIRSR_NO_RA, BIRSR_NO_TX, CL_BASIC", method);
    cmd.AddValue("summary", "Output summary JSON path", summaryPath);
    cmd.AddValue("txPower", "TX power (dBm)", txPower);
    cmd.AddValue("mcs", "Fixed sidelink MCS", mcs);
    cmd.AddValue("subchSize", "Subchannel size in RBs (10,15,20,25,50)", subchSize);
    cmd.AddValue("pscchRbs", "PSCCH RBs (<= subchSize)", pscchRbs);
    cmd.AddValue("maxAttempts", "Max PSSCH HARQ tx attempts", maxAttempts);
    cmd.AddValue("psfchPeriod", "PSFCH period in slots", psfchPeriod);
    cmd.AddValue("rlcBuffer", "RLC UM max buffer bytes", rlcBuffer);
    cmd.AddValue("hops", "Hop cap", hopCap);
    cmd.AddValue("beaconHz", "Periodic V2X beacon frequency (Hz)", beaconHz);
    cmd.AddValue("linkTtlMs", "Direct neighbor validity TTL (ms)", linkTtlMs);
    cmd.AddValue("destTtlMs", "Destination steering memory TTL (ms)", destTtlMs);
    cmd.AddValue("serviceTtlMs", "Service state freshness TTL (ms)", serviceTtlMs);
    cmd.AddValue("maxNbr", "Max heard neighbors per beacon", maxNbr);
    cmd.AddValue("maxPos", "Max forwarded remote positions per beacon", maxPos);
    cmd.AddValue("topoDepth", "Max position dissemination hops", topoDepth);
    cmd.AddValue("carryService", "Include 5-byte service state in beacons", carryService);
    cmd.AddValue("extrapolateDest", "Velocity-extrapolate destination fix", extrapolateDest);
    cmd.AddValue("requireMutual", "Require directed testimony (nbr echoed self) for next hop", requireMutual);
    cmd.AddValue("allowNegProgress", "Allow non-positive progress relay if no positive exists", allowNegProgress);
    cmd.AddValue("staggerFlows", "Apply deterministic per-flow initial phase offset (3GPP TR 37.885)", staggerFlows);
    cmd.AddValue("staggerSpanMs", "Phase stagger range in ms", staggerSpanMs);
    cmd.AddValue("refRange", "Reference hop range (m) for ETX/tail", refRange);
    cmd.AddValue("deadlineScale", "Scale FG deadline budget (1.0=frozen, 0.5=tight 50ms)", deadlineScale);
    cmd.AddValue("bgRateScale", "Integer BG flow rate multiplier (1.0=frozen, 2.0=2x congested)", bgRateScale);
    cmd.AddValue("reorderingTimerMs", "RLC UM t-Reordering timer in ms (ns-3 default 100)", reorderingTimerMs);
    cmd.AddValue("suppMode", "Supplementary awareness mode: passive, event, random, voi", suppMode);
    cmd.AddValue("traceDiag", "Print forensic expired/hop trajectory summary", traceDiag);
    cmd.Parse(argc, argv);

    NS_ABORT_MSG_IF(mobilityPath.empty() || trafficPath.empty(), "Specify --mobility and --traffic");
    NS_ABORT_MSG_IF(pscchRbs > subchSize, "pscchRbs must be <= subchSize");

    RngSeedManager::SetSeed(seed);
    RngSeedManager::SetRun(run);
    Config::SetDefault("ns3::LteRlcUm::MaxTxBufferSize", UintegerValue(rlcBuffer));
    if (reorderingTimerMs != 100) {
        Config::SetDefault("ns3::LteRlcUm::ReorderingTimer", TimeValue(MilliSeconds(reorderingTimerMs)));
    }

    NodeContainer ues;
    ues.Create(ueNum);
    MobilityHelper mobility;
    mobility.SetMobilityModel("ns3::WaypointMobilityModel");
    mobility.Install(ues);
    std::vector<int64_t> lastT(ueNum, -1), firstT(ueNum, -1);
    for (const auto& a : ReadRows<MobSample>(mobilityPath)) {
        NS_ABORT_MSG_IF(a.node >= ueNum || a.t <= lastT[a.node] || a.t < 0, "bad mobility row");
        if (firstT[a.node] < 0) firstT[a.node] = a.t;
        lastT[a.node] = a.t;
        ues.Get(a.node)->GetObject<WaypointMobilityModel>()->AddWaypoint(
            Waypoint(NanoSeconds(a.t), Vector(a.x, a.y, 1.5)));
    }
    for (uint32_t n = 0; n < ueNum; ++n) {
        NS_ABORT_MSG_IF(firstT[n] != 0 || lastT[n] < Seconds(duration).GetNanoSeconds(),
                        "mobility must cover full duration for node " << n);
    }
    if (urban) {
        BuildingsHelper::Install(ues);
    }

    // 3GPP 5G NR-V2X Mode 2 stack (identical upstream stack to birsr-scientific.cc, fixed subchSize!)
    uint16_t numerologyBwpSl = 2; // 60 kHz SCS -> 0.25 ms slot
    uint16_t bandwidthBandSl = 400; // 40 MHz -> 53 RBs
    double centralFreq = 5.89e9;

    Ptr<NrPointToPointEpcHelper> epcHelper = CreateObject<NrPointToPointEpcHelper>();
    Ptr<NrHelper> nrHelper = CreateObject<NrHelper>();
    nrHelper->SetEpcHelper(epcHelper);

    CcBwpCreator ccBwpCreator;
    CcBwpCreator::SimpleOperationBandConf bandConfSl(
        centralFreq, bandwidthBandSl, 1,
        urban ? BandwidthPartInfo::V2V_Urban : BandwidthPartInfo::V2V_Highway);
    OperationBandInfo bandSl = ccBwpCreator.CreateOperationBandContiguousCc(bandConfSl);

    Config::SetDefault("ns3::ThreeGppChannelModel::UpdatePeriod", TimeValue(MilliSeconds(100)));
    nrHelper->SetChannelConditionModelAttribute("UpdatePeriod", TimeValue(MilliSeconds(0)));
    nrHelper->SetPathlossAttribute("ShadowingEnabled", BooleanValue(false));
    nrHelper->InitializeOperationBand(&bandSl);
    BandwidthPartInfoPtrVector allBwps = CcBwpCreator::GetAllBwps({bandSl});

    Packet::EnableChecking();
    epcHelper->SetAttribute("S1uLinkDelay", TimeValue(MilliSeconds(0)));
    nrHelper->SetUeAntennaAttribute("NumRows", UintegerValue(1));
    nrHelper->SetUeAntennaAttribute("NumColumns", UintegerValue(2));
    nrHelper->SetUeAntennaAttribute("AntennaElement", PointerValue(CreateObject<IsotropicAntennaModel>()));
    nrHelper->SetUePhyAttribute("TxPower", DoubleValue(txPower));

    nrHelper->SetUeMacTypeId(NrSlUeMac::GetTypeId());
    nrHelper->SetUeMacAttribute("EnableSensing", BooleanValue(sensing));
    nrHelper->SetUeMacAttribute("T1", UintegerValue(t1));
    nrHelper->SetUeMacAttribute("T2", UintegerValue(t2));
    nrHelper->SetUeMacAttribute("ActivePoolId", UintegerValue(0));

    uint8_t bwpId = 0;
    nrHelper->SetBwpManagerTypeId(TypeId::LookupByName("ns3::NrSlBwpManagerUe"));
    nrHelper->SetUeBwpManagerAlgorithmAttribute("GBR_MC_PUSH_TO_TALK", UintegerValue(bwpId));
    std::set<uint8_t> bwpIdContainer = {bwpId};

    NetDeviceContainer ueDevs = nrHelper->InstallUeDevice(ues, allBwps);
    for (auto it = ueDevs.Begin(); it != ueDevs.End(); ++it) {
        DynamicCast<NrUeNetDevice>(*it)->UpdateConfig();
    }

    Ptr<NrSlHelper> nrSlHelper = CreateObject<NrSlHelper>();
    nrSlHelper->SetEpcHelper(epcHelper);
    nrSlHelper->SetSlErrorModel("ns3::NrEesmIrT1");
    nrSlHelper->SetUeSlAmcAttribute("AmcModel", EnumValue(NrAmc::ErrorModel));
    nrSlHelper->SetNrSlSchedulerTypeId(NrSlUeMacSchedulerFixedMcs::GetTypeId());
    nrSlHelper->SetUeSlSchedulerAttribute("Mcs", UintegerValue(mcs));
    nrSlHelper->PrepareUeForSidelink(ueDevs, bwpIdContainer);

    Ptr<NrSlCommResourcePoolFactory> ptrFactory = Create<NrSlCommResourcePoolFactory>();
    std::vector<std::bitset<1>> slBitmap = {1, 1, 1, 1, 1, 1, 0, 0, 0, 1, 1, 1};
    ptrFactory->SetSlTimeResources(slBitmap);
    ptrFactory->SetSlSensingWindow(100);
    ptrFactory->SetSlSelectionWindow(5);
    ptrFactory->SetSlFreqResourcePscch(pscchRbs);
    ptrFactory->SetSlSubchannelSize(subchSize);
    ptrFactory->SetSlMaxNumPerReserve(3);
    ptrFactory->SetSlPsfchPeriod(psfchPeriod);
    ptrFactory->SetSlMinTimeGapPsfch(3);
    std::list<uint16_t> rrpList = {0, 100};
    ptrFactory->SetSlResourceReservePeriodList(rrpList);
    LteRrcSap::SlResourcePoolNr pool = ptrFactory->CreatePool();

    LteRrcSap::SlResourcePoolConfigNr slresoPoolConfigNr;
    slresoPoolConfigNr.haveSlResourcePoolConfigNr = true;
    slresoPoolConfigNr.slResourcePoolId.id = 0;
    slresoPoolConfigNr.slResourcePool = pool;

    LteRrcSap::SlBwpPoolConfigCommonNr slBwpPoolConfigCommonNr;
    slBwpPoolConfigCommonNr.slTxPoolSelectedNormal[0] = slresoPoolConfigNr;

    LteRrcSap::Bwp bwp;
    bwp.numerology = numerologyBwpSl;
    bwp.symbolsPerSlots = 14;
    bwp.rbPerRbg = 1;
    bwp.bandwidth = bandwidthBandSl;

    LteRrcSap::SlBwpGeneric slBwpGeneric;
    slBwpGeneric.bwp = bwp;
    slBwpGeneric.slLengthSymbols = LteRrcSap::GetSlLengthSymbolsEnum(14);
    slBwpGeneric.slStartSymbol = LteRrcSap::GetSlStartSymbolEnum(0);

    LteRrcSap::SlBwpConfigCommonNr slBwpConfigCommonNr;
    slBwpConfigCommonNr.haveSlBwpGeneric = true;
    slBwpConfigCommonNr.slBwpGeneric = slBwpGeneric;
    slBwpConfigCommonNr.haveSlBwpPoolConfigCommonNr = true;
    slBwpConfigCommonNr.slBwpPoolConfigCommonNr = slBwpPoolConfigCommonNr;

    LteRrcSap::SlFreqConfigCommonNr slFreConfigCommonNr;
    slFreConfigCommonNr.slBwpList[bwpId] = slBwpConfigCommonNr;

    LteRrcSap::TddUlDlConfigCommon tddUlDlConfigCommon;
    tddUlDlConfigCommon.tddPattern = "DL|DL|DL|F|UL|UL|UL|UL|UL|UL|";

    LteRrcSap::SlPreconfigGeneralNr slPreconfigGeneralNr;
    slPreconfigGeneralNr.slTddConfig = tddUlDlConfigCommon;

    LteRrcSap::SlUeSelectedConfig slUeSelectedPreConfig;
    slUeSelectedPreConfig.slProbResourceKeep = 0;
    LteRrcSap::SlPsschTxParameters psschParams;
    psschParams.slMaxTxTransNumPssch = maxAttempts;
    slUeSelectedPreConfig.slPsschTxConfigList.slPsschTxParameters[0] = psschParams;

    LteRrcSap::SidelinkPreconfigNr slPreConfigNr;
    slPreConfigNr.slPreconfigGeneral = slPreconfigGeneralNr;
    slPreConfigNr.slUeSelectedPreConfig = slUeSelectedPreConfig;
    slPreConfigNr.slPreconfigFreqInfoList[0] = slFreConfigCommonNr;
    nrSlHelper->InstallNrSlPreConfiguration(ueDevs, slPreConfigNr);

    int64_t stream = 1;
    stream += nrHelper->AssignStreams(ueDevs, stream);
    stream += nrSlHelper->AssignStreams(ueDevs, stream);

    InternetStackHelper internet;
    internet.Install(ues);
    stream += internet.AssignStreams(ues, stream);

    Ipv4InterfaceContainer ip = epcHelper->AssignUeIpv4Address(ueDevs);
    Ipv4StaticRoutingHelper rt;
    for (uint32_t n = 0; n < ueNum; ++n) {
        rt.GetStaticRouting(ues.Get(n)->GetObject<Ipv4>())
            ->SetDefaultRoute(epcHelper->GetUeDefaultGatewayAddress(), 1);
    }

    for (uint32_t j = 0; j < ueNum; ++j) {
        auto dev = DynamicCast<NrUeNetDevice>(ueDevs.Get(j));
        SidelinkInfo sl{};
        sl.m_castType = SidelinkInfo::CastType::Unicast;
        sl.m_harqEnabled = harqEnabled;
        sl.m_dstL2Id = dev->GetRrc()->GetSourceL2Id();
        sl.m_dynamic = dynamic;
        sl.m_rri = dynamic ? MilliSeconds(0) : MilliSeconds(100);
        sl.m_pdb = MilliSeconds(0);
        NetDeviceContainer rx, tx;
        rx.Add(ueDevs.Get(j));
        for (uint32_t i = 0; i < ueNum; ++i) if (i != j) tx.Add(ueDevs.Get(i));
        nrSlHelper->ActivateNrSlBearer(MilliSeconds(200), rx, Create<LteSlTft>(LteSlTft::Direction::RECEIVE, ip.GetAddress(j), sl));
        nrSlHelper->ActivateNrSlBearer(MilliSeconds(200), tx, Create<LteSlTft>(LteSlTft::Direction::TRANSMIT, ip.GetAddress(j), sl));
    }

    constexpr uint32_t infoL2 = 60000;
    constexpr uint16_t dataPort = 8000, beaconPort = 8001;
    Ipv4Address group("225.0.0.0");
    SidelinkInfo bInfo{};
    bInfo.m_castType = SidelinkInfo::CastType::Broadcast;
    bInfo.m_harqEnabled = false;
    bInfo.m_dstL2Id = infoL2;
    bInfo.m_dynamic = true;
    bInfo.m_rri = MilliSeconds(0);
    bInfo.m_pdb = MilliSeconds(0);
    nrSlHelper->ActivateNrSlBearer(MilliSeconds(200), ueDevs, Create<LteSlTft>(LteSlTft::Direction::BIDIRECTIONAL, group, bInfo));

    uint64_t slotNs = 1000000ULL / (1u << numerologyBwpSl);
    uint32_t rbCount = DynamicCast<NrUeNetDevice>(ueDevs.Get(0))->GetPhy(0)->GetRbNum();
    if (rbCount < subchSize) rbCount = 53;
    uint32_t numSubch = rbCount / subchSize;
    uint32_t usableRbs = numSubch * subchSize;
    uint64_t poolRbNs = uint64_t(Seconds(duration).GetNanoSeconds() / int64_t(slotNs) / 20) * 9ULL * usableRbs * slotNs;

    RadioLedger ledger;
    ledger.init(ueNum, infoL2, numSubch, slotNs);
    for (uint32_t n = 0; n < ueNum; ++n) ledger.Connect(DynamicCast<NrUeNetDevice>(ueDevs.Get(n)), NodeId(n));
    ledger.ConnectAdmission();

    std::map<uint32_t, NodeId> ipToNode;
    for (uint32_t n = 0; n < ueNum; ++n) ipToNode[ip.GetAddress(n).Get()] = NodeId(n);

    TimeNs linkTtlNs = TimeNs(linkTtlMs) * MS;
    TimeNs destTtlNs = TimeNs(destTtlMs) * MS;
    TimeNs serviceTtlNs = TimeNs(serviceTtlMs) * MS;
    KernelConfig kcfg;
    kcfg.urban = urban;
    kcfg.mcs = mcs;
    kcfg.maxAttempts = maxAttempts;
    kcfg.refRange = refRange;
    kcfg.linkTtlNs = linkTtlNs;
    kcfg.destTtlNs = destTtlNs;
    kcfg.serviceTtlNs = serviceTtlNs;
    kcfg.extrapolateDest = extrapolateDest;
    kcfg.allowNegProgress = allowNegProgress;
    TailTable tailTable;
    tailTable.init(kcfg);
    RegimeDiag diag;

    // Sockets
    std::vector<Ptr<Socket>> dataSocks(ueNum), beaconSocks(ueNum);
    std::vector<uint64_t> beaconSeq(ueNum, 0);

    // Forward declaration of routing + forwarding function
    std::function<void(NodeId, DataHeader, uint32_t)> forwardPacket;

    // Causal candidate selection and routing decision (cleanly timed)
    auto chooseNextHop = [&](NodeId u, const DataHeader& hdr, TimeNs nowNs) -> std::optional<NodeId> {
        auto& k = ledger.know[u];
        Vector ownV = ues.Get(u)->GetObject<MobilityModel>()->GetPosition();
        ledger.updateOwnKinematics(u, ownV.x, ownV.y, nowNs);
        k.updateOwnPos(ownV.x, ownV.y, ledger.local[u].vx, ledger.local[u].vy, nowNs,
                       (nowNs - ledger.local[u].lastDestRxNs) <= 3000 * MS);

        const auto& lu = ledger.local[u];
        OwnServiceSnapshot ownSnap;
        ownSnap.totalQueueBytes = lu.exactQueueBytes;
        ownSnap.maxHolMs = ledger.exactHolMs(u, nowNs);
        ownSnap.raFrac = (lu.candidateTimeNs >= 0 && nowNs - lu.candidateTimeNs <= 200 * MS)
                             ? lu.candidateFraction
                             : -1.0;
        ownSnap.busyFrac = ledger.localBusyFrac(u, nowNs);
        auto getDestQ = [&](NodeId peer) -> uint64_t { return ledger.localDestQueueBytes(u, peer); };

        auto t0 = std::chrono::steady_clock::now();
        RoutingDecision dec = selectNextHop(
            method, u, hdr, ownV.x, ownV.y, nowNs, k, ownSnap, getDestQ,
            requireMutual, kcfg, tailTable);
        auto t1 = std::chrono::steady_clock::now();
        double us = std::chrono::duration<double, std::micro>(t1 - t0).count();
        diag.decisionUs.push_back(us);

        if (hdr.fg) {
            diag.fgDecisions++;
            diag.totalEligibleNbrsSum += dec.eligibleNbrs;
            if (dec.directDstEligible) diag.fgDirectEligible++;
            if (dec.choseDirectDst) diag.fgDirectChosen++;
            if (dec.bypassedWeakDirect) diag.fgWeakDirectBypassed++;
            if (!dec.nextHop) {
                diag.fgNoRoute++;
                if (!dec.hadDestPos) diag.fgNoDestPos++;
                else diag.fgHasDestPosNoCand++;
            } else {
                if (!dec.choseDirectDst) diag.fgMultihopDec++;
                if (dec.poolSize >= 2) {
                    diag.fgGe2Cand++;
                    if (dec.sinrSpreadDb >= 0.0) {
                        diag.sinrSpreadSum += dec.sinrSpreadDb;
                        diag.sinrSpreadN++;
                        if (dec.sinrSpreadDb >= 3.0) diag.menuWithSinrContrast++;
                    }
                    if (dec.queueSpreadBytes >= 0.0) {
                        diag.queueSpreadSum += dec.queueSpreadBytes;
                        diag.holSpreadSum += dec.holSpreadMs;
                        diag.queueSpreadN++;
                        if (dec.hasQueueContrast) diag.menuWithQueueContrast++;
                    }
                    if (dec.raSpread >= 0.0) {
                        diag.raSpreadSum += dec.raSpread;
                        diag.raSpreadN++;
                        if (dec.raSpread >= 0.10) diag.menuWithRaContrast++;
                    }
                }
            }
        }
        return dec.nextHop;
    };

    forwardPacket = [&](NodeId u, DataHeader hdr, uint32_t payloadBytes) {
        TimeNs t = NowNs();
        auto& ps = ledger.packets.at(hdr.packetId);
        if (u == hdr.dst) {
            if (!ps.finalized) {
                ps.deliveredNs = t;
                ps.hops = uint32_t(hdr.hopCap - hdr.remaining);
                ps.terminalCause = (t <= hdr.deadlineNs) ? "delivered_timely" : "delivered_late";
                ps.finalized = true;
            }
            ledger.local[u].lastDestRxNs = t;
            return;
        }
        if (t >= hdr.deadlineNs) {
            if (!ps.finalized) { ps.terminalCause = "expired"; ps.finalized = true; }
            return;
        }
        if (hdr.remaining == 0) {
            if (!ps.finalized) { ps.terminalCause = "hop_cap"; ps.finalized = true; }
            return;
        }
        auto nextOpt = chooseNextHop(u, hdr, t);
        if (!nextOpt) {
            if (!ps.finalized) { ps.terminalCause = "no_route"; ps.finalized = true; }
            return;
        }
        NodeId nxt = *nextOpt;
        ledger.local[u].lastDataActivityNs = t;
        DataHeader outHdr = hdr;
        outHdr.prevHop = u;
        outHdr.nextHop = nxt;
        outHdr.remaining--;
        outHdr.visited.push_back(nxt);

        uint16_t hopNum = uint16_t(outHdr.hopCap - outHdr.remaining);
        auto hBytes = encodeDataHeader(outHdr);
        Ptr<Packet> pkt = Create<Packet>(hBytes.data(), uint32_t(hBytes.size()));
        pkt->AddAtEnd(Create<Packet>(payloadBytes));
        pkt->RemoveAllByteTags();
        BirSrJobTag tag;
        tag.packet = outHdr.packetId;
        tag.hop = hopNum;
        pkt->AddByteTag(tag);

        HopAttemptDiag hd;
        hd.packetId = outHdr.packetId;
        hd.hop = hopNum;
        hd.fg = (outHdr.fg != 0);
        hd.tx = u;
        hd.rx = nxt;
        hd.offerNs = t;
        auto itO = ledger.know[u].outLinks.find(nxt);
        if (itO != ledger.know[u].outLinks.end()) {
            hd.estRxSinrDb = itO->second.rxSinrDb;
            if (itO->second.serviceStampNs >= 0 && t - itO->second.serviceStampNs <= serviceTtlNs) {
                hd.estRelayQBytes = itO->second.queueBytes;
                hd.estRelayHolMs = itO->second.holMs;
                hd.estRelayRa = itO->second.raFrac;
            }
        }
        ledger.dataJobs[{outHdr.packetId, hopNum}] = hd;

        int sent = dataSocks[u]->SendTo(pkt, 0, InetSocketAddress(ip.GetAddress(nxt), dataPort));
        if (sent < 0 && !ps.finalized) {
            ps.terminalCause = "socket_rejected";
            ps.finalized = true;
        }
    };

    // Socket callbacks
    struct SockHandler {
        RadioLedger* ledger;
        std::map<uint32_t, NodeId>* ipToNode;
        std::function<void(NodeId, DataHeader, uint32_t)>* fwd;
        uint8_t topoDepth;

        void OnDataRx(NodeId n, Ptr<Socket> s) {
            Address from;
            while (auto frame = s->RecvFrom(from)) {
                std::vector<uint8_t> buf(frame->GetSize());
                frame->CopyData(buf.data(), uint32_t(buf.size()));
                auto dec = decodeDataHeader(buf);
                if (!dec) continue;
                DataHeader hdr = dec->first;
                uint32_t payloadBytes = uint32_t(buf.size() - dec->second);
                if (hdr.nextHop != n) continue;
                TimeNs t = NowNs();
                uint16_t hopNum = uint16_t(hdr.hopCap - hdr.remaining);
                auto itJ = ledger->dataJobs.find({hdr.packetId, hopNum});
                if (itJ != ledger->dataJobs.end() && itJ->second.rxNs < 0) itJ->second.rxNs = t;
                auto itP = ledger->packets.find(hdr.packetId);
                if (itP == ledger->packets.end()) continue;
                if (!itP->second.receivedAt.insert(n).second) continue; // Duplicate suppression
                if (n == hdr.dst) {
                    (*fwd)(n, hdr, payloadBytes);
                } else {
                    // Schedule forwarding at +1ns outside PHY/RLC callback
                    Simulator::Schedule(NanoSeconds(1), [this, n, hdr, payloadBytes]() {
                        (*fwd)(n, hdr, payloadBytes);
                    });
                }
            }
        }

        void OnBeaconRx(NodeId n, Ptr<Socket> s) {
            Address from;
            while (auto frame = s->RecvFrom(from)) {
                if (!InetSocketAddress::IsMatchingType(from)) continue;
                auto it = ipToNode->find(InetSocketAddress::ConvertFrom(from).GetIpv4().Get());
                if (it == ipToNode->end() || it->second == n) continue;
                std::vector<uint8_t> buf(frame->GetSize());
                frame->CopyData(buf.data(), uint32_t(buf.size()));
                auto wb = decodeBeacon(buf);
                if (!wb || wb->sender != it->second) continue;
                ledger->beaconRxPairs++;
                ledger->know[n].receiveBeacon(*wb, NowNs(), topoDepth);
            }
        }
    } handler{&ledger, &ipToNode, &forwardPacket, uint8_t(topoDepth)};

    for (uint32_t n = 0; n < ueNum; ++n) {
        auto ds = Socket::CreateSocket(ues.Get(n), UdpSocketFactory::GetTypeId());
        ds->BindToNetDevice(ueDevs.Get(n));
        NS_ABORT_MSG_IF(ds->Bind(InetSocketAddress(Ipv4Address::GetAny(), dataPort)) != 0, "data bind");
        ds->SetRecvCallback(MakeCallback(&SockHandler::OnDataRx, &handler, NodeId(n)));
        dataSocks[n] = ds;

        auto bs = Socket::CreateSocket(ues.Get(n), UdpSocketFactory::GetTypeId());
        bs->BindToNetDevice(ueDevs.Get(n));
        NS_ABORT_MSG_IF(bs->Bind(InetSocketAddress(Ipv4Address::GetAny(), beaconPort)) != 0, "beacon bind");
        NS_ABORT_MSG_IF(DynamicCast<UdpSocket>(bs)->MulticastJoinGroup(0, InetSocketAddress(group, beaconPort)) != 0, "mcast join");
        bs->SetRecvCallback(MakeCallback(&SockHandler::OnBeaconRx, &handler, NodeId(n)));
        beaconSocks[n] = bs;
    }

    // Schedule periodic compact V2X beacons (+ optional controlled supplementary awareness arm)
    uint64_t totalBeaconBytes = 0;
    uint64_t suppBeaconsSent = 0, suppBeaconsSuppressed = 0;
    auto sendBeacon = [&](NodeId n, bool isSupp) {
        TimeNs t = NowNs();
        Vector pos = ues.Get(n)->GetObject<MobilityModel>()->GetPosition();
        ledger.updateOwnKinematics(n, pos.x, pos.y, t);
        auto& l = ledger.local[n];
        double ra = (l.candidateTimeNs >= 0 && t - l.candidateTimeNs <= 200 * MS) ? l.candidateFraction : -1.0;
        double busy = ledger.localBusyFrac(n, t);
        bool recentDest = (t - l.lastDestRxNs) <= 3000 * MS;
        auto wb = ledger.know[n].buildBeacon(
            t, pos.x, pos.y, l.vx, l.vy, recentDest,
            l.exactQueueBytes, ledger.exactHolMs(n, t), ra, busy,
            linkTtlNs, destTtlNs, uint8_t(topoDepth), maxNbr, maxPos);
        l.lastAdvQBytes = l.exactQueueBytes;
        l.lastAdvRaFrac = ra;
        l.lastAdvBusyFrac = busy;
        auto wire = encodeBeacon(wb, carryService);
        totalBeaconBytes += wire.size();
        ledger.beaconTxCount++;
        if (isSupp) suppBeaconsSent++;
        Ptr<Packet> p = Create<Packet>(wire.data(), uint32_t(wire.size()));
        uint64_t bid = (1ULL << 63) | (uint64_t(n) << 48) | (++beaconSeq[n]);
        BirSrJobTag tag;
        tag.packet = bid;
        tag.hop = 0;
        p->AddByteTag(tag);
        beaconSocks[n]->SendTo(p, 0, InetSocketAddress(group, beaconPort));
    };

    auto maybeSendSupp = [&](NodeId n, uint64_t tick) {
        if (suppMode == "passive") return;
        TimeNs t = NowNs();
        auto& l = ledger.local[n];
        double ra = (l.candidateTimeNs >= 0 && t - l.candidateTimeNs <= 200 * MS) ? l.candidateFraction : -1.0;
        double busy = ledger.localBusyFrac(n, t);
        uint64_t qNow = l.exactQueueBytes;
        uint64_t dq = (qNow > l.lastAdvQBytes) ? (qNow - l.lastAdvQBytes) : (l.lastAdvQBytes - qNow);
        double dRa = (ra >= 0.0 && l.lastAdvRaFrac >= 0.0) ? std::abs(ra - l.lastAdvRaFrac) : 0.0;
        double dBusy = std::abs(busy - l.lastAdvBusyFrac);

        if (suppMode == "event") {
            if (dq >= 480ULL || dRa >= 0.15 || dBusy >= 0.15) sendBeacon(n, true);
            else suppBeaconsSuppressed++;
        } else if (suppMode == "random") {
            uint64_t h = uint64_t(seed) * 0x9e3779b97f4a7c15ULL ^ (uint64_t(n) << 24) ^ tick;
            h ^= h >> 30; h *= 0xbf58476d1ce4e5b9ULL; h ^= h >> 27; h *= 0x94d049bb133111ebULL; h ^= h >> 31;
            if ((h % 100ULL) < 25ULL) sendBeacon(n, true);
            else suppBeaconsSuppressed++;
        } else if (suppMode == "voi") {
            // Resource-aware collective VoI gate: fires only when node is an active relay,
            // local service state shifted materially, AND Mode 2 channel headroom avoids displacement;
            // explicitly retains zero-budget selection under congestion or stability.
            bool activeRelay = (t - l.lastDataActivityNs) <= 500 * MS;
            bool sharpShift = (dq >= 960ULL || dRa >= 0.18 || dBusy >= 0.18);
            bool channelAdmissible = (busy < 0.28) && (ra < 0.0 || ra >= 0.60);
            if (activeRelay && sharpShift && channelAdmissible) sendBeacon(n, true);
            else suppBeaconsSuppressed++;
        }
    };

    TimeNs endNs = Seconds(duration).GetNanoSeconds();
    TimeNs bPeriodNs = Seconds(1.0 / beaconHz).GetNanoSeconds();
    for (uint32_t n = 0; n < ueNum; ++n) {
        // Initialize kinematics at t=250ms before first beacon at 300ms+offset
        Simulator::Schedule(MilliSeconds(250), [&, n]() {
            Vector pos = ues.Get(n)->GetObject<MobilityModel>()->GetPosition();
            ledger.updateOwnKinematics(NodeId(n), pos.x, pos.y, NowNs());
        });
        uint64_t tick = 0;
        for (TimeNs t = 300 * MS + (bPeriodNs * n) / ueNum; t < endNs - 100 * MS; t += bPeriodNs) {
            Simulator::Schedule(NanoSeconds(t), [&, n]() { sendBeacon(NodeId(n), false); });
            if (suppMode != "passive" && t + bPeriodNs / 2 < endNs - 100 * MS) {
                uint64_t tk = ++tick;
                Simulator::Schedule(NanoSeconds(t + bPeriodNs / 2), [&, n, tk]() { maybeSendSupp(NodeId(n), tk); });
            }
        }
    }

    // Schedule traffic obligations from SUMO traffic file
    auto obligations = ReadRows<TrafficRow>(trafficPath);
    if (bgRateScale > 1.01) {
        int mult = std::max(2, int(std::round(bgRateScale)));
        uint64_t nextPid = 0;
        for (const auto& r : obligations) nextPid = std::max(nextPid, r.packet);
        std::vector<TrafficRow> extra;
        TimeNs stepNs = (100 * MS) / mult;
        for (const auto& r : obligations) {
            if (r.fg != 0) continue;
            for (int m = 1; m < mult; ++m) {
                TrafficRow nr = r;
                nr.t += stepNs * m;
                nr.deadline += stepNs * m;
                if (nr.t < endNs - 250 * MS) {
                    nr.packet = ++nextPid;
                    extra.push_back(nr);
                }
            }
        }
        obligations.insert(obligations.end(), extra.begin(), extra.end());
    }
    if (std::abs(deadlineScale - 1.0) > 1e-6) {
        for (auto& r : obligations) {
            if (r.fg != 0) {
                TimeNs bud = r.deadline - r.t;
                r.deadline = r.t + TimeNs(std::llround(double(bud) * deadlineScale));
            }
        }
    }
    if (staggerFlows && staggerSpanMs > 0) {
        std::map<std::tuple<uint32_t, uint32_t, int>, TimeNs> flowPhase;
        for (const auto& r : obligations) {
            auto fk = std::make_tuple(r.src, r.dst, r.fg);
            if (!flowPhase.count(fk)) {
                uint64_t h = uint64_t(seed) * 0x9e3779b97f4a7c15ULL ^ (uint64_t(r.src) << 32) ^ (uint64_t(r.dst) << 16) ^ uint64_t(r.fg);
                h ^= h >> 30; h *= 0xbf58476d1ce4e5b9ULL; h ^= h >> 27; h *= 0x94d049bb133111ebULL; h ^= h >> 31;
                flowPhase[fk] = TimeNs(h % (uint64_t(staggerSpanMs) * 1000ULL)) * 1000LL; // microsecond resolution
            }
        }
        for (auto& r : obligations) {
            TimeNs off = flowPhase.at(std::make_tuple(r.src, r.dst, r.fg));
            r.t += off;
            r.deadline += off;
        }
    }
    std::sort(obligations.begin(), obligations.end(), [](const auto& a, const auto& b) {
        return std::tie(a.t, a.packet) < std::tie(b.t, b.packet);
    });
    for (const auto& r : obligations) {
        NS_ABORT_MSG_IF(r.src >= ueNum || r.dst >= ueNum || r.src == r.dst, "invalid obligation");
        Simulator::Schedule(NanoSeconds(r.t), [&, r]() {
            PacketState ps;
            ps.id = r.packet;
            ps.src = NodeId(r.src);
            ps.dst = NodeId(r.dst);
            ps.fg = (r.fg != 0);
            ps.genNs = NowNs();
            ps.deadlineNs = r.deadline;
            ps.receivedAt.insert(NodeId(r.src));
            ledger.packets[r.packet] = ps;

            DataHeader hdr;
            hdr.packetId = r.packet;
            hdr.generatedNs = NowNs();
            hdr.deadlineNs = r.deadline;
            hdr.src = NodeId(r.src);
            hdr.dst = NodeId(r.dst);
            hdr.prevHop = NodeId(r.src);
            hdr.nextHop = NodeId(r.src);
            hdr.hopCap = uint8_t(hopCap);
            hdr.remaining = uint8_t(hopCap);
            hdr.fg = uint8_t(r.fg);
            hdr.visited = {NodeId(r.src)};
            forwardPacket(NodeId(r.src), hdr, r.bytes);
        });
    }

    Simulator::Stop(Seconds(duration));
    Simulator::Run();
    ledger.DisconnectAdmission();

    // Compute exact conserved class summaries
    struct ClassStats {
        uint64_t gen = 0, timely = 0, late = 0, noRoute = 0, expired = 0, hopCap = 0, rlcRej = 0, phyDrop = 0, sockRej = 0;
        std::vector<double> timelyDelaysMs, allRxDelaysMs, hops;
    } fgS, bgS;

    for (const auto& [id, p] : ledger.packets) {
        auto& s = p.fg ? fgS : bgS;
        s.gen++;
        if (p.terminalCause == "delivered_timely") {
            s.timely++;
            double d = double(p.deliveredNs - p.genNs) * 1e-6;
            s.timelyDelaysMs.push_back(d);
            s.allRxDelaysMs.push_back(d);
            s.hops.push_back(double(p.hops));
        } else if (p.terminalCause == "delivered_late") {
            s.late++;
            s.allRxDelaysMs.push_back(double(p.deliveredNs - p.genNs) * 1e-6);
            s.hops.push_back(double(p.hops));
        } else if (p.terminalCause == "no_route") s.noRoute++;
        else if (p.terminalCause == "expired") s.expired++;
        else if (p.terminalCause == "hop_cap") s.hopCap++;
        else if (p.terminalCause == "rlc_rejected") s.rlcRej++;
        else if (p.terminalCause == "socket_rejected") s.sockRej++;
        else s.phyDrop++;
    }
    NS_ABORT_MSG_IF(fgS.timely + fgS.late + fgS.noRoute + fgS.expired + fgS.hopCap + fgS.rlcRej + fgS.sockRej + fgS.phyDrop != fgS.gen, "FG conservation error");
    NS_ABORT_MSG_IF(bgS.timely + bgS.late + bgS.noRoute + bgS.expired + bgS.hopCap + bgS.rlcRej + bgS.sockRej + bgS.phyDrop != bgS.gen, "BG conservation error");

    // Per-flow BG & FG fairness (exact interpolated p05, worst-flow min, and full sorted vectors)
    std::map<std::pair<NodeId, NodeId>, std::pair<uint64_t, uint64_t>> bgFlowCounts, fgFlowCounts;
    for (const auto& [id, p] : ledger.packets) {
        auto& tbl = p.fg ? fgFlowCounts : bgFlowCounts;
        auto& fc = tbl[{p.src, p.dst}];
        fc.second++;
        if (p.terminalCause == "delivered_timely") fc.first++;
    }
    std::vector<double> bgFlowRates, fgFlowRates;
    for (const auto& [fl, cnt] : bgFlowCounts) {
        if (cnt.second > 0) bgFlowRates.push_back(double(cnt.first) / double(cnt.second));
    }
    for (const auto& [fl, cnt] : fgFlowCounts) {
        if (cnt.second > 0) fgFlowRates.push_back(double(cnt.first) / double(cnt.second));
    }
    std::sort(bgFlowRates.begin(), bgFlowRates.end());
    std::sort(fgFlowRates.begin(), fgFlowRates.end());

    // Hop-level realization diagnostics (queued vs empty relay, low vs high SINR)
    uint64_t hopQ_n = 0, hopQ_ok = 0, hopE_n = 0, hopE_ok = 0;
    uint64_t hopLowS_n = 0, hopLowS_ok = 0, hopHiS_n = 0, hopHiS_ok = 0;
    std::vector<double> hopQ_ms, hopE_ms, hopLowS_ms, hopHiS_ms;
    for (const auto& [k, h] : ledger.dataJobs) {
        if (!h.fg || !h.rlcAccepted) continue;
        bool ok = (h.rxNs >= 0);
        double dms = ok ? double(h.rxNs - h.offerNs) * 1e-6 : -1.0;
        if (h.estRelayQBytes > 0) { hopQ_n++; if (ok) { hopQ_ok++; hopQ_ms.push_back(dms); } }
        else { hopE_n++; if (ok) { hopE_ok++; hopE_ms.push_back(dms); } }
        if (h.estRxSinrDb > -900.0) {
            if (h.estRxSinrDb < 8.0) { hopLowS_n++; if (ok) { hopLowS_ok++; hopLowS_ms.push_back(dms); } }
            else { hopHiS_n++; if (ok) { hopHiS_ok++; hopHiS_ms.push_back(dms); } }
        }
    }

    auto writeClass = [](std::ostream& os, const ClassStats& s) {
        double g = s.gen ? double(s.gen) : 1.0;
        os << "{"
           << "\"generated\":" << s.gen
           << ",\"timely\":" << s.timely
           << ",\"late\":" << s.late
           << ",\"timely_rate\":" << (double(s.timely) / g)
           << ",\"pdr\":" << (double(s.timely + s.late) / g)
           << ",\"dmr\":" << (1.0 - double(s.timely) / g)
           << ",\"no_route\":" << s.noRoute
           << ",\"expired\":" << s.expired
           << ",\"hop_cap\":" << s.hopCap
           << ",\"rlc_rejected\":" << s.rlcRej
           << ",\"phy_harq_drop\":" << s.phyDrop
           << ",\"delay_timely_mean_ms\":" << meanVec(s.timelyDelaysMs)
           << ",\"delay_timely_p50_ms\":" << quantile(s.timelyDelaysMs, 0.50)
           << ",\"delay_timely_p90_ms\":" << quantile(s.timelyDelaysMs, 0.90)
           << ",\"delay_timely_p95_ms\":" << quantile(s.timelyDelaysMs, 0.95)
           << ",\"hops_mean\":" << meanVec(s.hops)
           << "}";
    };

    std::ofstream out(summaryPath);
    out << std::fixed << std::setprecision(6);
    out << "{\n";
    out << "  \"config\": {\"method\":\"" << method << "\",\"nodes\":" << ueNum
        << ",\"seed\":" << seed << ",\"urban\":" << (urban ? "true" : "false")
        << ",\"subch_size\":" << subchSize << ",\"num_subch\":" << numSubch
        << ",\"rb_count\":" << rbCount << ",\"mcs\":" << mcs << ",\"tx_power_dbm\":" << txPower
        << ",\"max_attempts\":" << maxAttempts << ",\"beacon_hz\":" << beaconHz
        << ",\"max_nbr\":" << maxNbr << ",\"max_pos\":" << maxPos
        << ",\"link_ttl_ms\":" << linkTtlMs << ",\"dest_ttl_ms\":" << destTtlMs
        << ",\"deadline_scale\":" << deadlineScale << ",\"bg_rate_scale\":" << bgRateScale
        << ",\"reordering_timer_ms\":" << reorderingTimerMs << ",\"supp_mode\":\"" << suppMode << "\""
        << ",\"require_mutual\":" << (requireMutual ? "true" : "false") << "},\n";
    out << "  \"FG\": "; writeClass(out, fgS); out << ",\n";
    out << "  \"BG\": "; writeClass(out, bgS); out << ",\n";
    out << "  \"fairness\": {"
        << "\"bg_flows_n\":" << bgFlowRates.size()
        << ",\"bg_flow_mean\":" << meanVec(bgFlowRates)
        << ",\"bg_flow_p05\":" << quantile(bgFlowRates, 0.05)
        << ",\"bg_flow_min\":" << quantile(bgFlowRates, 0.0)
        << ",\"bg_flow_rates\":[";
    for (size_t i = 0; i < bgFlowRates.size(); ++i) out << (i ? "," : "") << bgFlowRates[i];
    out << "],\"fg_flows_n\":" << fgFlowRates.size()
        << ",\"fg_flow_mean\":" << meanVec(fgFlowRates)
        << ",\"fg_flow_p05\":" << quantile(fgFlowRates, 0.05)
        << ",\"fg_flow_min\":" << quantile(fgFlowRates, 0.0)
        << ",\"fg_flow_rates\":[";
    for (size_t i = 0; i < fgFlowRates.size(); ++i) out << (i ? "," : "") << fgFlowRates[i];
    out << "],\"decision_us_mean\":" << meanVec(diag.decisionUs)
        << ",\"decision_us_p95\":" << quantile(diag.decisionUs, 0.95)
        << ",\"supp_beacons_sent\":" << suppBeaconsSent
        << ",\"supp_beacons_suppressed\":" << suppBeaconsSuppressed
        << "},\n";
    out << "  \"radio\": {"
        << "\"pool_rb_ns\":" << poolRbNs
        << ",\"beacon_rb_ns\":" << ledger.beaconRbNs
        << ",\"data_fg_rb_ns\":" << ledger.dataFgRbNs
        << ",\"data_bg_rb_ns\":" << ledger.dataBgRbNs
        << ",\"ctrl_share\":" << (double(ledger.beaconRbNs) / double(poolRbNs))
        << ",\"total_util\":" << (double(ledger.beaconRbNs + ledger.dataFgRbNs + ledger.dataBgRbNs) / double(poolRbNs))
        << ",\"beacon_tx\":" << ledger.beaconTxCount
        << ",\"beacon_avg_bytes\":" << (ledger.beaconTxCount ? double(totalBeaconBytes) / double(ledger.beaconTxCount) : 0.0)
        << ",\"beacon_rx_pairs\":" << ledger.beaconRxPairs
        << ",\"data_rf_attempts\":" << ledger.dataRfAttempts
        << ",\"pssch_decode_rate\":" << (ledger.psschRxTotal ? double(ledger.psschRxOk) / double(ledger.psschRxTotal) : 0.0)
        << ",\"harq_ack_rate\":" << (ledger.harqAckTotal ? double(ledger.harqAckOk) / double(ledger.harqAckTotal) : 0.0)
        << ",\"avg_rbs_per_tx\":" << (ledger.totalScheduledTx ? double(ledger.totalScheduledRbs) / double(ledger.totalScheduledTx) : 0.0)
        << ",\"rlc_data_rejected\":" << ledger.rlcDataRejected
        << ",\"rlc_beacon_rejected\":" << ledger.rlcBeaconRejected
        << "},\n";
    out << "  \"regime\": {"
        << "\"fg_decisions\":" << diag.fgDecisions
        << ",\"fg_no_route\":" << diag.fgNoRoute
        << ",\"fg_no_dest_pos\":" << diag.fgNoDestPos
        << ",\"fg_has_dest_no_cand\":" << diag.fgHasDestPosNoCand
        << ",\"fg_direct_eligible\":" << diag.fgDirectEligible
        << ",\"fg_direct_chosen\":" << diag.fgDirectChosen
        << ",\"fg_weak_direct_bypassed\":" << diag.fgWeakDirectBypassed
        << ",\"fg_multihop_dec\":" << diag.fgMultihopDec
        << ",\"fg_ge2_cand\":" << diag.fgGe2Cand
        << ",\"avg_eligible_nbrs\":" << (diag.fgDecisions ? double(diag.totalEligibleNbrsSum) / double(diag.fgDecisions) : 0.0)
        << ",\"menu_sinr_spread_mean_db\":" << (diag.sinrSpreadN ? diag.sinrSpreadSum / double(diag.sinrSpreadN) : -1.0)
        << ",\"menu_sinr_ge3db_frac\":" << (diag.sinrSpreadN ? double(diag.menuWithSinrContrast) / double(diag.sinrSpreadN) : 0.0)
        << ",\"menu_queue_spread_mean_bytes\":" << (diag.queueSpreadN ? diag.queueSpreadSum / double(diag.queueSpreadN) : -1.0)
        << ",\"menu_hol_spread_mean_ms\":" << (diag.queueSpreadN ? diag.holSpreadSum / double(diag.queueSpreadN) : -1.0)
        << ",\"menu_queue_contrast_frac\":" << (diag.queueSpreadN ? double(diag.menuWithQueueContrast) / double(diag.queueSpreadN) : 0.0)
        << ",\"menu_ra_spread_mean\":" << (diag.raSpreadN ? diag.raSpreadSum / double(diag.raSpreadN) : -1.0)
        << ",\"menu_ra_ge10pct_frac\":" << (diag.raSpreadN ? double(diag.menuWithRaContrast) / double(diag.raSpreadN) : 0.0)
        << ",\"hop_queued_n\":" << hopQ_n << ",\"hop_queued_ok\":" << (hopQ_n ? double(hopQ_ok) / double(hopQ_n) : -1.0) << ",\"hop_queued_ms\":" << meanVec(hopQ_ms)
        << ",\"hop_empty_n\":" << hopE_n << ",\"hop_empty_ok\":" << (hopE_n ? double(hopE_ok) / double(hopE_n) : -1.0) << ",\"hop_empty_ms\":" << meanVec(hopE_ms)
        << ",\"hop_lowsinr_n\":" << hopLowS_n << ",\"hop_lowsinr_ok\":" << (hopLowS_n ? double(hopLowS_ok) / double(hopLowS_n) : -1.0) << ",\"hop_lowsinr_ms\":" << meanVec(hopLowS_ms)
        << ",\"hop_hisinr_n\":" << hopHiS_n << ",\"hop_hisinr_ok\":" << (hopHiS_n ? double(hopHiS_ok) / double(hopHiS_n) : -1.0) << ",\"hop_hisinr_ms\":" << meanVec(hopHiS_ms)
        << "}\n";
    out << "}\n";
    out.close();

    std::cout << "[birsr-iotj] " << method
              << " FG_timely=" << (fgS.gen ? 100.0 * fgS.timely / fgS.gen : 0.0) << "%"
              << " (no_route=" << fgS.noRoute << ", exp=" << fgS.expired << ", phy=" << fgS.phyDrop << ")"
              << " BG_timely=" << (bgS.gen ? 100.0 * bgS.timely / bgS.gen : 0.0) << "%"
              << " ctrl=" << (100.0 * double(ledger.beaconRbNs) / double(poolRbNs)) << "%"
              << " util=" << (100.0 * double(ledger.beaconRbNs + ledger.dataFgRbNs + ledger.dataBgRbNs) / double(poolRbNs)) << "%"
              << "\n  [XRAY] dataJobs=" << ledger.dataJobs.size()
              << " rlcAcc=" << ledger.rlcDataAccepted
              << " harqEnq=" << ledger.harqEnqJobs
              << " rfSent=" << ledger.rfSentJobs
              << " uRxOk=" << ledger.unicastRxOk
              << " uRxCorrupt=" << ledger.unicastRxCorrupt
              << " uRxSci2Corrupt=" << ledger.unicastRxSci2Corrupt
              << " rxElig={";
    for (const auto& [rc, cnt] : ledger.rxEligReasons) std::cout << int(rc) << ":" << cnt << " ";
    std::cout << "}" << std::endl;

    if (traceDiag) {
        std::map<NodeId, uint64_t> relayLoad;
        std::map<std::pair<NodeId, NodeId>, uint64_t> edgeLoad;
        double sumHopLen = 0.0;
        uint64_t nHopLen = 0, nHopGe50ms = 0, nHopGe90ms = 0;
        std::map<uint64_t, std::vector<HopAttemptDiag>> byPkt;
        for (const auto& [k, h] : ledger.dataJobs) {
            if (!h.fg) continue;
            byPkt[k.first].push_back(h);
            relayLoad[h.tx]++;
            edgeLoad[{h.tx, h.rx}]++;
            if (h.rxNs >= 0) {
                double dms = double(h.rxNs - h.offerNs) * 1e-6;
                if (dms >= 50.0) nHopGe50ms++;
                if (dms >= 90.0) nHopGe90ms++;
            }
            auto p1 = ues.Get(h.tx)->GetObject<MobilityModel>()->GetPosition();
            auto p2 = ues.Get(h.rx)->GetObject<MobilityModel>()->GetPosition();
            sumHopLen += std::hypot(p1.x - p2.x, p1.y - p2.y);
            nHopLen++;
        }
        std::vector<std::pair<uint64_t, NodeId>> topR;
        for (auto& [n, c] : relayLoad) topR.push_back({c, n});
        std::sort(topR.rbegin(), topR.rend());
        std::vector<std::pair<uint64_t, std::pair<NodeId, NodeId>>> topE;
        for (auto& [e, c] : edgeLoad) topE.push_back({c, e});
        std::sort(topE.rbegin(), topE.rend());
        double expHopsSum = 0.0; uint64_t expN = 0;
        for (const auto& [pid, ps] : ledger.packets) {
            if (ps.fg && ps.terminalCause == "expired") {
                expHopsSum += double(byPkt[pid].size());
                expN++;
            }
        }
        std::cout << "[FORENSIC " << method << "] avgHopLenM=" << (nHopLen ? sumHopLen / nHopLen : 0.0)
                  << " fgHopsTotal=" << nHopLen
                  << " hops>=50ms=" << nHopGe50ms << " hops>=90ms=" << nHopGe90ms
                  << " expN=" << expN << " expAvgHops=" << (expN ? expHopsSum / expN : 0.0)
                  << " distinctEdges=" << edgeLoad.size()
                  << "\n  topRelays=";
        for (size_t i = 0; i < std::min<size_t>(6, topR.size()); ++i)
            std::cout << topR[i].second << ":" << topR[i].first << " ";
        std::cout << "\n  topEdges=";
        for (size_t i = 0; i < std::min<size_t>(6, topE.size()); ++i)
            std::cout << "(" << topE[i].second.first << "->" << topE[i].second.second << "):" << topE[i].first << " ";
        std::cout << "\n";
        int shown = 0;
        for (const auto& [pid, ps] : ledger.packets) {
            if (!ps.fg || ps.terminalCause != "expired" || shown >= 12) continue;
            shown++;
            std::cout << "  [EXP pid=" << pid << " " << ps.src << "->" << ps.dst << "] ";
            for (const auto& h : byPkt[pid]) {
                double dms = (h.rxNs >= 0) ? double(h.rxNs - h.offerNs) * 1e-6 : -1.0;
                std::cout << h.tx << "->" << h.rx << "(s=" << std::setprecision(1) << h.estRxSinrDb
                          << ",q=" << h.estRelayQBytes << ",ms=" << dms << ") ";
            }
            std::cout << "\n";
        }
    }

    Simulator::Destroy();
    return 0;
}

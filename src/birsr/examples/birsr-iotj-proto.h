// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <vector>

namespace birsriotj {

using TimeNs = int64_t;
using NodeId = uint16_t;
constexpr TimeNs MS = 1000000LL;
constexpr uint16_t BEACON_MAGIC = 0x424A; // "BJ"
constexpr uint16_t DATA_MAGIC = 0x4244;   // "BD"

inline void putU8(std::vector<uint8_t>& b, uint8_t v) { b.push_back(v); }
inline void putU16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(uint8_t((v >> 8) & 0xFF));
    b.push_back(uint8_t(v & 0xFF));
}
inline void putI16(std::vector<uint8_t>& b, int16_t v) { putU16(b, uint16_t(v)); }
inline void putU32(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(uint8_t((v >> 24) & 0xFF));
    b.push_back(uint8_t((v >> 16) & 0xFF));
    b.push_back(uint8_t((v >> 8) & 0xFF));
    b.push_back(uint8_t(v & 0xFF));
}
inline void putU64(std::vector<uint8_t>& b, uint64_t v) {
    putU32(b, uint32_t(v >> 32));
    putU32(b, uint32_t(v & 0xFFFFFFFFULL));
}

struct BufReader {
    const std::vector<uint8_t>& b;
    size_t i = 0;
    bool ok(size_t n) const { return i + n <= b.size(); }
    uint8_t u8() { return b[i++]; }
    uint16_t u16() {
        uint16_t v = (uint16_t(b[i]) << 8) | b[i + 1];
        i += 2;
        return v;
    }
    int16_t i16() { return int16_t(u16()); }
    uint32_t u32() {
        uint32_t v = (uint32_t(b[i]) << 24) | (uint32_t(b[i + 1]) << 16) |
                     (uint32_t(b[i + 2]) << 8) | b[i + 3];
        i += 4;
        return v;
    }
    uint64_t u64() {
        uint64_t hi = u32(), lo = u32();
        return (hi << 32) | lo;
    }
};

// Quantization helpers (causal, bounded, deterministic)
inline int16_t qPos(double m) {
    double v = std::clamp(std::round(m * 4.0), -32767.0, 32767.0); // 0.25 m step, +/-8191 m
    return int16_t(v);
}
inline double dqPos(int16_t q) { return double(q) * 0.25; }

inline int16_t qVel(double mps) {
    double v = std::clamp(std::round(mps * 20.0), -32767.0, 32767.0); // 0.05 m/s step
    return int16_t(v);
}
inline double dqVel(int16_t q) { return double(q) * 0.05; }

inline int8_t qSinr(double db) {
    if (!std::isfinite(db)) return int8_t(-128);
    double v = std::clamp(std::round(db * 2.0), -127.0, 127.0); // 0.5 dB step, [-63.5, +63.5] dB
    return int8_t(v);
}
inline double dqSinr(int8_t q) { return q == int8_t(-128) ? -999.0 : double(q) * 0.5; }

inline uint8_t qPct(double frac) {
    if (!std::isfinite(frac) || frac < 0.0) return 255;
    return uint8_t(std::clamp(std::round(frac * 100.0), 0.0, 100.0));
}
inline double dqPct(uint8_t q) { return q > 100 ? -1.0 : double(q) * 0.01; }

// Compact heard-neighbor testimony entry (4 bytes on wire)
struct WireNeighbor {
    NodeId nbr = 0;      // Node that sender heard transmitting (directed edge nbr -> sender)
    int8_t sinrQ = -128; // Receiver-measured SINR at sender when nbr transmitted
    uint8_t okPct = 255; // Receiver-measured PSSCH decode ratio (0..100, 255=unknown)
};

// Compact forwarded remote position entry (14 bytes on wire)
struct WireRemotePos {
    NodeId node = 0;
    int16_t xQ = 0, yQ = 0, vxQ = 0, vyQ = 0;
    uint16_t ageMs = 0; // Exact causal age since origin measurement at tx time
    uint8_t depth = 1;  // 1..15 (hop count when received)
    uint8_t flags = 0;  // bit 0: recent active destination receiver
};

// Compact V2X CAM + Topology + Service Beacon frame
// Base header (8 B) + own kinematics (9 B) + optional service state (5 B)
// + 4*n_nbr + 14*n_pos bytes
struct WireBeacon {
    NodeId sender = 0;
    uint32_t stampMs = 0; // Origin measurement timestamp (ms)
    int16_t xQ = 0, yQ = 0, vxQ = 0, vyQ = 0;
    uint8_t flags = 0;        // bit 0: recent active destination receiver; bit 1: hasService
    uint16_t qBytes16 = 0;    // Total RLC queue in 16-byte units
    uint8_t holMs = 0;        // Max RLC HoL delay in ms (capped 255)
    uint8_t raPct = 255;      // Mode 2 sensing candidate fraction (0..100, 255=unknown)
    uint8_t busyPct = 255;    // Local sensed SCI occupancy proxy (0..100, 255=unknown)
    std::vector<WireNeighbor> nbrs;
    std::vector<WireRemotePos> pos;
};

inline std::vector<uint8_t> encodeBeacon(const WireBeacon& m, bool carryService) {
    std::vector<uint8_t> b;
    size_t sz = 10 + 9 + (carryService ? 5 : 0) + 4 * m.nbrs.size() + 14 * m.pos.size();
    b.reserve(sz);
    putU16(b, BEACON_MAGIC);
    putU16(b, m.sender);
    putU32(b, m.stampMs);
    putU8(b, uint8_t(std::min<size_t>(255, m.nbrs.size())));
    putU8(b, uint8_t(std::min<size_t>(255, m.pos.size())));
    putI16(b, m.xQ);
    putI16(b, m.yQ);
    putI16(b, m.vxQ);
    putI16(b, m.vyQ);
    uint8_t fl = (m.flags & 0x01u) | (carryService ? 0x02u : 0x00u);
    putU8(b, fl);
    if (carryService) {
        putU16(b, m.qBytes16);
        putU8(b, m.holMs);
        putU8(b, m.raPct);
        putU8(b, m.busyPct);
    }
    for (size_t i = 0; i < std::min<size_t>(255, m.nbrs.size()); ++i) {
        putU16(b, m.nbrs[i].nbr);
        putU8(b, uint8_t(m.nbrs[i].sinrQ));
        putU8(b, m.nbrs[i].okPct);
    }
    for (size_t i = 0; i < std::min<size_t>(255, m.pos.size()); ++i) {
        putU16(b, m.pos[i].node);
        putI16(b, m.pos[i].xQ);
        putI16(b, m.pos[i].yQ);
        putI16(b, m.pos[i].vxQ);
        putI16(b, m.pos[i].vyQ);
        putU16(b, m.pos[i].ageMs);
        uint8_t df = uint8_t((m.pos[i].depth & 0x0Fu) | ((m.pos[i].flags & 0x01u) << 4));
        putU8(b, df);
        putU8(b, 0); // reserved alignment byte (total 14 B)
    }
    return b;
}

inline std::optional<WireBeacon> decodeBeacon(const std::vector<uint8_t>& b) {
    BufReader r{b};
    if (!r.ok(19)) return std::nullopt;
    if (r.u16() != BEACON_MAGIC) return std::nullopt;
    WireBeacon m;
    m.sender = r.u16();
    m.stampMs = r.u32();
    uint8_t nNbr = r.u8();
    uint8_t nPos = r.u8();
    m.xQ = r.i16();
    m.yQ = r.i16();
    m.vxQ = r.i16();
    m.vyQ = r.i16();
    m.flags = r.u8();
    bool hasSvc = (m.flags & 0x02u) != 0;
    if (hasSvc) {
        if (!r.ok(5)) return std::nullopt;
        m.qBytes16 = r.u16();
        m.holMs = r.u8();
        m.raPct = r.u8();
        m.busyPct = r.u8();
    }
    if (!r.ok(size_t(nNbr) * 4 + size_t(nPos) * 14)) return std::nullopt;
    m.nbrs.reserve(nNbr);
    for (uint8_t i = 0; i < nNbr; ++i) {
        WireNeighbor wn;
        wn.nbr = r.u16();
        wn.sinrQ = int8_t(r.u8());
        wn.okPct = r.u8();
        m.nbrs.push_back(wn);
    }
    m.pos.reserve(nPos);
    for (uint8_t i = 0; i < nPos; ++i) {
        WireRemotePos wp;
        wp.node = r.u16();
        wp.xQ = r.i16();
        wp.yQ = r.i16();
        wp.vxQ = r.i16();
        wp.vyQ = r.i16();
        wp.ageMs = r.u16();
        uint8_t df = r.u8();
        (void)r.u8();
        wp.depth = df & 0x0Fu;
        wp.flags = (df >> 4) & 0x01u;
        m.pos.push_back(wp);
    }
    if (r.i != b.size()) return std::nullopt;
    return m;
}

// Compact unicast multihop data header: 30 bytes + 2*visited bytes (~32-44 bytes total)
struct DataHeader {
    uint64_t packetId = 0;
    TimeNs generatedNs = 0;
    TimeNs deadlineNs = 0;
    NodeId src = 0, dst = 0, prevHop = 0, nextHop = 0;
    uint8_t hopCap = 10, remaining = 10, fg = 1;
    std::vector<NodeId> visited;
};

inline std::vector<uint8_t> encodeDataHeader(const DataHeader& h) {
    std::vector<uint8_t> b;
    b.reserve(34 + 2 * h.visited.size());
    putU16(b, DATA_MAGIC);
    putU64(b, h.packetId);
    putU64(b, uint64_t(h.generatedNs));
    putU64(b, uint64_t(h.deadlineNs));
    putU16(b, h.src);
    putU16(b, h.dst);
    putU16(b, h.prevHop);
    putU16(b, h.nextHop);
    putU8(b, h.hopCap);
    putU8(b, h.remaining);
    putU8(b, h.fg);
    putU8(b, uint8_t(std::min<size_t>(255, h.visited.size())));
    for (size_t i = 0; i < std::min<size_t>(255, h.visited.size()); ++i) putU16(b, h.visited[i]);
    return b;
}

inline std::optional<std::pair<DataHeader, size_t>> decodeDataHeader(const std::vector<uint8_t>& b) {
    BufReader r{b};
    if (!r.ok(38)) return std::nullopt;
    if (r.u16() != DATA_MAGIC) return std::nullopt;
    DataHeader h;
    h.packetId = r.u64();
    h.generatedNs = TimeNs(r.u64());
    h.deadlineNs = TimeNs(r.u64());
    h.src = r.u16();
    h.dst = r.u16();
    h.prevHop = r.u16();
    h.nextHop = r.u16();
    h.hopCap = r.u8();
    h.remaining = r.u8();
    h.fg = r.u8();
    uint8_t nv = r.u8();
    if (!r.ok(size_t(nv) * 2)) return std::nullopt;
    h.visited.reserve(nv);
    for (uint8_t i = 0; i < nv; ++i) h.visited.push_back(r.u16());
    return std::make_pair(h, r.i);
}

// Per-node strictly causal local knowledge store
struct PosEntry {
    double x = 0, y = 0, vx = 0, vy = 0;
    TimeNs stampNs = -1;
    TimeNs recvNs = -1;
    uint8_t depth = 255;
    bool recentDest = false;
    uint64_t lastFwdTick = 0;
};

struct HeardNbr {
    TimeNs lastHeardNs = -1;
    double sinrEwmaDb = -999.0;
    double okEwma = 1.0;
    uint32_t samples = 0;
    uint64_t lastAdvTick = 0;
};

struct OutLinkInfo {
    TimeNs lastTestimonyNs = -1; // Last time peer echoed us in its heard list
    TimeNs lastDirectBeaconNs = -1; // Last time we decoded peer's direct beacon
    double rxSinrDb = -999.0;    // Peer-reported SINR of (self -> peer)
    double rxOk = -1.0;          // Peer-reported PSSCH decode prob of (self -> peer)
    double ackEwma = -1.0;       // Self-observed PSFCH HARQ ACK prob of (self -> peer)
    TimeNs ackStampNs = -1;
    // Peer's advertised local service state
    TimeNs serviceStampNs = -1;
    uint32_t queueBytes = 0;
    uint32_t holMs = 0;
    double raFrac = -1.0;
    double busyFrac = -1.0;
    // Peer's advertised heard neighbors (2-hop directed view: x -> peer)
    std::vector<NodeId> peerHeardBy; // Nodes that peer heard
};

struct DirEdge {
    TimeNs stampNs = -1;
    double rxSinrDb = -999.0; // Receiver-measured SINR of (a -> b)
    double rxOk = -1.0;       // Receiver-measured PSSCH decode ratio of (a -> b)
};

struct LocalKnowledge {
    NodeId self = 0;
    uint64_t advTick = 0;
    uint64_t fwdTick = 0;
    std::map<NodeId, PosEntry> positions;     // Includes self (depth=0) and heard/forwarded nodes
    std::map<NodeId, HeardNbr> heardFrom;     // Direct incoming rx (nbr -> self)
    std::map<NodeId, OutLinkInfo> outLinks;   // Potential next-hop peers
    // Directed 2-hop graph edge cache: edge (a -> b) observed when b's beacon lists a
    std::map<std::pair<NodeId, NodeId>, DirEdge> directedEdges;

    void updateOwnPos(double x, double y, double vx, double vy, TimeNs nowNs, bool recentDest) {
        PosEntry& p = positions[self];
        p.x = x; p.y = y; p.vx = vx; p.vy = vy;
        p.stampNs = nowNs; p.recvNs = nowNs; p.depth = 0; p.recentDest = recentDest;
    }

    void recordPhyRx(NodeId from, double sinrDb, bool decodedOk, TimeNs nowNs) {
        if (from == self) return;
        HeardNbr& h = heardFrom[from];
        h.lastHeardNs = nowNs;
        double ok = decodedOk ? 1.0 : 0.0;
        if (h.samples == 0) {
            h.sinrEwmaDb = sinrDb;
            h.okEwma = ok;
        } else {
            h.sinrEwmaDb = 0.75 * h.sinrEwmaDb + 0.25 * sinrDb;
            h.okEwma = 0.80 * h.okEwma + 0.20 * ok;
        }
        h.samples++;
        directedEdges[{from, self}] = DirEdge{nowNs, h.sinrEwmaDb, h.okEwma};
    }

    void recordHarqAck(NodeId peer, bool ackOk, TimeNs nowNs) {
        if (peer == self) return;
        OutLinkInfo& o = outLinks[peer];
        o.ackEwma = (o.ackEwma < 0.0) ? double(ackOk) : (0.80 * o.ackEwma + 0.20 * double(ackOk));
        o.ackStampNs = nowNs;
    }

    void installPos(NodeId n, double x, double y, double vx, double vy,
                    TimeNs stampNs, TimeNs nowNs, uint8_t depth, bool recentDest,
                    uint8_t maxTopoDepth) {
        if (n == self || depth == 0 || depth > maxTopoDepth || stampNs > nowNs) return;
        auto it = positions.find(n);
        if (it != positions.end()) {
            if (stampNs < it->second.stampNs) return;
            if (stampNs == it->second.stampNs && depth >= it->second.depth) return;
        }
        PosEntry& e = positions[n];
        e.x = x; e.y = y; e.vx = vx; e.vy = vy;
        e.stampNs = stampNs; e.recvNs = nowNs; e.depth = depth; e.recentDest = recentDest;
    }

    void receiveBeacon(const WireBeacon& wb, TimeNs nowNs, uint8_t maxTopoDepth) {
        NodeId s = wb.sender;
        if (s == self) return;
        // Origin timestamp reconstructed causally from sender's ms stamp (clamped <= nowNs)
        TimeNs origNs = std::min(nowNs, TimeNs(wb.stampMs) * MS);
        installPos(s, dqPos(wb.xQ), dqPos(wb.yQ), dqVel(wb.vxQ), dqVel(wb.vyQ),
                   origNs, nowNs, 1, (wb.flags & 0x01u) != 0, maxTopoDepth);
        OutLinkInfo& o = outLinks[s];
        o.lastDirectBeaconNs = nowNs;
        if ((wb.flags & 0x02u) != 0) {
            o.serviceStampNs = origNs;
            o.queueBytes = uint32_t(wb.qBytes16) * 16u;
            o.holMs = wb.holMs;
            o.raFrac = dqPct(wb.raPct);
            o.busyFrac = dqPct(wb.busyPct);
        }
        // Process sender's heard-neighbor testimonies (directed edges: wn.nbr -> s)
        for (const auto& wn : wb.nbrs) {
            if (wn.nbr == s) continue;
            double sdb = dqSinr(wn.sinrQ);
            double ok = dqPct(wn.okPct);
            directedEdges[{wn.nbr, s}] = DirEdge{nowNs, sdb, ok};
            if (wn.nbr == self) {
                o.lastTestimonyNs = nowNs;
                if (sdb > -900.0) o.rxSinrDb = sdb;
                if (ok >= 0.0) o.rxOk = ok;
            }
        }
        // Install forwarded remote positions
        for (const auto& wp : wb.pos) {
            TimeNs pStamp = nowNs - TimeNs(wp.ageMs) * MS;
            if (pStamp < 0) pStamp = 0;
            uint8_t newDepth = uint8_t(wp.depth + 1);
            installPos(wp.node, dqPos(wp.xQ), dqPos(wp.yQ), dqVel(wp.vxQ), dqVel(wp.vyQ),
                       pStamp, nowNs, newDepth, (wp.flags & 0x01u) != 0, maxTopoDepth);
        }
    }

    // Extrapolated causal position estimate for steering (never fabricates a link!)
    std::optional<std::pair<double, double>> estPos(NodeId n, TimeNs nowNs, TimeNs maxAgeNs, bool extrapolate) const {
        auto it = positions.find(n);
        if (it == positions.end()) return std::nullopt;
        const PosEntry& e = it->second;
        TimeNs age = nowNs - e.stampNs;
        if (age < 0 || age > maxAgeNs) return std::nullopt;
        double dt = extrapolate ? (double(age) * 1e-9) : 0.0;
        return std::make_pair(e.x + e.vx * dt, e.y + e.vy * dt);
    }

    // Build compact outgoing beacon strictly from local causal knowledge
    WireBeacon buildBeacon(TimeNs nowNs, double ownX, double ownY, double ownVx, double ownVy,
                           bool recentDest, uint64_t ownQBytes, uint32_t ownHolMs,
                           double ownRaFrac, double ownBusyFrac,
                           TimeNs linkTtlNs, TimeNs destTtlNs, uint8_t maxTopoDepth,
                           size_t maxNbr, size_t maxPos) {
        updateOwnPos(ownX, ownY, ownVx, ownVy, nowNs, recentDest);
        WireBeacon wb;
        wb.sender = self;
        wb.stampMs = uint32_t(nowNs / MS);
        wb.xQ = qPos(ownX);
        wb.yQ = qPos(ownY);
        wb.vxQ = qVel(ownVx);
        wb.vyQ = qVel(ownVy);
        wb.flags = recentDest ? 1 : 0;
        wb.qBytes16 = uint16_t(std::min<uint64_t>(65535ULL, (ownQBytes + 8ULL) / 16ULL));
        wb.holMs = uint8_t(std::min<uint32_t>(255u, ownHolMs));
        wb.raPct = qPct(ownRaFrac);
        wb.busyPct = qPct(ownBusyFrac);

        // Prune expired 2-hop directed edges strictly beyond linkTtlNs to keep local cache compact
        for (auto it = directedEdges.begin(); it != directedEdges.end();) {
            if (nowNs - it->second.stampNs > linkTtlNs) it = directedEdges.erase(it);
            else ++it;
        }

        // 1) Select up to maxNbr heard neighbors (least-recently-advertised round-robin)
        ++advTick;
        std::vector<std::tuple<uint64_t, TimeNs, NodeId>> cNbr;
        for (auto& [nid, h] : heardFrom) {
            if (nowNs - h.lastHeardNs <= linkTtlNs) {
                cNbr.emplace_back(h.lastAdvTick, -h.lastHeardNs, nid);
            }
        }
        std::sort(cNbr.begin(), cNbr.end());
        for (size_t i = 0; i < std::min(maxNbr, cNbr.size()); ++i) {
            NodeId nid = std::get<2>(cNbr[i]);
            auto& h = heardFrom[nid];
            h.lastAdvTick = advTick;
            wb.nbrs.push_back({nid, qSinr(h.sinrEwmaDb), qPct(h.okEwma)});
        }

        // 2) Select up to maxPos remote positions (active destinations first, then LRF)
        ++fwdTick;
        std::vector<std::tuple<int, uint64_t, uint8_t, NodeId>> cPos;
        for (auto& [nid, p] : positions) {
            if (nid == self) continue;
            if (p.depth == 0 || p.depth >= maxTopoDepth) continue;
            TimeNs age = nowNs - p.stampNs;
            if (age < 0 || age > destTtlNs) continue;
            int prio = p.recentDest ? 0 : 1;
            cPos.emplace_back(prio, p.lastFwdTick, p.depth, nid);
        }
        std::sort(cPos.begin(), cPos.end());
        for (size_t i = 0; i < std::min(maxPos, cPos.size()); ++i) {
            NodeId nid = std::get<3>(cPos[i]);
            auto& p = positions[nid];
            p.lastFwdTick = fwdTick;
            TimeNs age = std::max<TimeNs>(0, nowNs - p.stampNs);
            uint16_t ageMs = uint16_t(std::min<TimeNs>(65535LL, age / MS));
            wb.pos.push_back({nid, qPos(p.x), qPos(p.y), qVel(p.vx), qVel(p.vy),
                              ageMs, p.depth, uint8_t(p.recentDest ? 1 : 0)});
        }
        return wb;
    }
};

} // namespace birsriotj

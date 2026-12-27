// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "ns3/tag.h"
#include "ns3/packet.h"
#include "ns3/packet-burst.h"
#include "birsr_core.hpp"
namespace ns3 {
// ByteTag is simulator-only instrumentation, NOT a wire protocol. All forwarding
// authority remains in the serialized Bi-RSR packet. Byte ranges survive RLC
// segmentation/concatenation; the ledger checks byte conservation.
class BirSrJobTag : public Tag {
public:
 static TypeId GetTypeId();
 TypeId GetInstanceTypeId() const override { return GetTypeId(); }
 uint32_t GetSerializedSize() const override { return 10; }
 void Serialize(TagBuffer b) const override { b.WriteU64(packet); b.WriteU16(hop); }
 void Deserialize(TagBuffer b) override { packet=b.ReadU64(); hop=b.ReadU16(); }
 void Print(std::ostream& s) const override { s<<packet<<":"<<hop; }
 uint64_t packet=0; uint16_t hop=0;
};
using BirSrJobKey=std::pair<uint64_t,uint16_t>;
inline BirSrJobKey BirSrKey(const birsr::Packet& p) { return {p.id,uint16_t(p.cap-p.remaining)}; }
inline std::map<BirSrJobKey,uint64_t> BirSrBytes(Ptr<const Packet> p) {
 std::map<BirSrJobKey,uint64_t> result;
 auto tags=p->GetByteTagIterator();
 while(tags.HasNext()) { auto item=tags.Next(); if(item.GetTypeId()!=BirSrJobTag::GetTypeId())continue;
  BirSrJobTag tag; item.GetTag(tag); result[{tag.packet,tag.hop}]+=item.GetEnd()-item.GetStart(); }
 return result;
}
inline std::map<BirSrJobKey,uint64_t> BirSrBytes(Ptr<const PacketBurst> pb) {
 std::map<BirSrJobKey,uint64_t> result;
 for (const auto& p:pb->GetPackets()) for (const auto& [k,n]:BirSrBytes(Ptr<const Packet>(p))) result[k]+=n;
 return result;
}
}

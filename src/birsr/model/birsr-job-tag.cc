// SPDX-License-Identifier: GPL-2.0-only
#include "birsr-job-tag.h"
namespace ns3 {
NS_OBJECT_ENSURE_REGISTERED(BirSrJobTag);
TypeId BirSrJobTag::GetTypeId() {
 static TypeId tid=TypeId("ns3::BirSrJobTag").SetParent<Tag>().SetGroupName("Birsr").AddConstructor<BirSrJobTag>();
 return tid;
}
}

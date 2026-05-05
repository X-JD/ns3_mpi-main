/*
 * Copyright (c) 2007, 2008 University of Washington
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation;
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#include "point-to-point-distance_based_delay-channel.h"
#include "point-to-point-net-device.h"

#include "ns3/log.h"
#include "ns3/packet.h"
#include "ns3/simulator.h"
#include "ns3/trace-source-accessor.h"
#include "ns3/mobility-model.h"
#include "ns3/vector.h"

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("PointToPointDistanceBasedDelayChannel");

NS_OBJECT_ENSURE_REGISTERED(PointToPointDistanceBasedDelayChannel);

TypeId
PointToPointDistanceBasedDelayChannel::GetTypeId()
{
    static TypeId tid = TypeId("ns3::PointToPointDistanceBasedDelayChannel")
                            .SetParent<PointToPointChannel>()
                            .SetGroupName("PointToPoint")
                            .AddConstructor<PointToPointDistanceBasedDelayChannel>();
    return tid;
}

PointToPointDistanceBasedDelayChannel::PointToPointDistanceBasedDelayChannel()
    : PointToPointChannel()
{
    NS_LOG_FUNCTION_NOARGS();
}

PointToPointDistanceBasedDelayChannel::~PointToPointDistanceBasedDelayChannel()
{
    NS_LOG_FUNCTION_NOARGS();
}

bool
PointToPointDistanceBasedDelayChannel::TransmitStart(Ptr<const Packet> p,
                                                     Ptr<PointToPointNetDevice> src,
                                                     Time txTime)
{
    NS_LOG_FUNCTION(this << p << src);
    NS_LOG_LOGIC("UID is " << p->GetUid() << ")");

    NS_ASSERT(m_link[0].m_state != INITIALIZING);
    NS_ASSERT(m_link[1].m_state != INITIALIZING);

    uint32_t wire = src == m_link[0].m_src ? 0 : 1;

    Simulator::ScheduleWithContext(m_link[wire].m_dst->GetNode()->GetId(),
                                   txTime + GetDelay(),
                                   &PointToPointNetDevice::Receive,
                                   m_link[wire].m_dst,
                                   p->Copy());

    // Call the tx anim callback on the net device
    m_txrxPointToPoint(p, src, m_link[wire].m_dst, txTime, txTime + GetDelay());
    return true;
}

Time
PointToPointDistanceBasedDelayChannel::GetDelay() const
{
    // 获取链路两端节点的位置
    Ptr<Node> srcNode = m_link[0].m_src->GetNode();
    Ptr<Node> dstNode = m_link[0].m_dst->GetNode();
    if (!srcNode || !dstNode) // 检查节点是否存在
    {
        NS_LOG_WARN("Node is null, using default delay");
        return Seconds(0);
    }
    
    // 获取移动模型
    Ptr<MobilityModel> srcMobility = srcNode->GetObject<MobilityModel>();
    Ptr<MobilityModel> dstMobility = dstNode->GetObject<MobilityModel>();
    if (!srcMobility || !dstMobility) // 检查移动模型是否存在
    {
        NS_LOG_WARN("MobilityModel not found, using default delay");
        return Seconds(0);
    }
    
    // 获取节点位置
    Vector srcPos = srcMobility->GetPosition();
    Vector dstPos = dstMobility->GetPosition();
    
    // 计算距离
    double distance = CalculateDistance(srcPos, dstPos);
    
    // 光速 (m/s)
    const double speedOfLight = 299792458.0;
    
    // 返回时延 = 距离/光速
    return Seconds(distance / speedOfLight);
}


} // namespace ns3

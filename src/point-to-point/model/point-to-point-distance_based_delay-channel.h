/*
 * Copyright (c) 2007 University of Washington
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

#ifndef POINT_TO_POINT_DISTANCE_BASED_DELAY_CHANNEL_H
#define POINT_TO_POINT_DISTANCE_BASED_DELAY_CHANNEL_H

#include "ns3/core-module.h"
#include "point-to-point-channel.h"

namespace ns3
{

class PointToPointNetDevice;
class Packet;

/**
 * \ingroup point-to-point
 * \brief A Point To Point Channel with distance-based delay.
 *
 * The delay is calculated as the distance divided by the speed of light.
 *
 * \see PointToPointChannel
 */
class PointToPointDistanceBasedDelayChannel : public PointToPointChannel
{
  public:
    /**
     * \brief Get the TypeId
     *
     * \return The TypeId for this class
     */
    static TypeId GetTypeId();

    /**
     * \brief Create a PointToPointDistanceBasedDelayChannel
     */
    PointToPointDistanceBasedDelayChannel();

    /**
     * \brief Destructor
     */
    ~PointToPointDistanceBasedDelayChannel() override;

    /**
     * \brief Transmit a packet over this channel
     * 
     * \param p Packet to transmit
     * \param src Source PointToPointNetDevice
     * \param txTime Transmit time to apply
     * \returns true if successful (currently always true)
     */
    virtual bool TransmitStart(Ptr<const Packet> p, Ptr<PointToPointNetDevice> src, Time txTime);

  protected:
    /**
     * \brief Get the delay according to the distance. 根据距离计算延迟
     * \returns Time delay 延迟时间
     */
    Time GetDelay() const;
};

} // namespace ns3

#endif /* POINT_TO_POINT_CHANNEL_H */

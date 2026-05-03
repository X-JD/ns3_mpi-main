/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#ifndef RSVP_ROUTE_PROVIDER_H
#define RSVP_ROUTE_PROVIDER_H

#include "ns3/ipv4-address.h"
#include "ns3/object.h"

#include <cstdint>
#include <map>
#include <vector>

namespace ns3
{

/**
 * \ingroup applications
 * \brief RSVP 路由查询抽象接口（简化模型）。
 *
 * 在当前实现中，RSVP 控制面不负责路径计算，只消费底层路由模块
 * 提供的下一跳查询结果。该接口用于隔离 RSVP 与具体路由实现
 * （例如自定义 OSPF），便于在不修改 RSVP 状态机的情况下切换路由来源。
 *
 * \warning 本接口服务于 RSVP 简化仿真原型，不代表完整 RFC 2205
 * 的全部对象语义与处理流程。
 */
class RsvpRouteProvider : public Object
{
  public:
    struct RsvpNextHop
    {
        Ipv4Address nextHop = Ipv4Address::GetAny();
        uint32_t interfaceIndex = 0;
        uint32_t metric = 0;
    };

    /**
     * \brief 路由查询结果。
     *
     * 字段语义与 ns-3 路由项保持一致：
     * - destination: 查询目标（通常是会话 receiver 地址）
     * - nextHop: 下一跳地址
     * - localAddress: 本节点用于出接口发送的本地地址
     * - interfaceIndex: 出接口索引
     * - metric: 路由代价
     */
    struct RouteResult
    {
        bool found = false;

        // RSVP target destination (typically receiver host address).
        Ipv4Address destination = Ipv4Address::GetAny();

        // Next-hop gateway from the routing table.
        Ipv4Address nextHop = Ipv4Address::GetAny();

        // Local source/interface address used to reach nextHop.
        // If routing entries do not store this directly, derive from Ipv4 and interfaceIndex.
        Ipv4Address localAddress = Ipv4Address::GetAny();

        // Output interface index.
        uint32_t interfaceIndex = 0;

        // Route metric/cost.
        uint32_t metric = 0;
    };

    static TypeId GetTypeId();
    ~RsvpRouteProvider() override;

    /**
     * \brief 查询到目的地址的下一跳路由信息。
     * \param destination 目标地址（通常为 receiver）
     * \return 若 found=false，调用方应按自身回退策略处理。
     */
    virtual RouteResult Lookup(Ipv4Address destination) const = 0;

    /**
     * \brief 查询到目的地址的等价最短多下一跳（ECMP）。
     *
     * 默认实现退化为单下一跳 Lookup 结果，保持兼容。
     * \param destination 目标地址
     * \param maxPaths 返回路径数上限（0 表示不限制）
     * \return 等价最短下一跳集合；若为空表示未找到可用下一跳。
     */
    virtual std::vector<RsvpNextHop> GetEqualCostNextHops(Ipv4Address destination,
                                                           uint32_t maxPaths) const;
};

/**
 * \ingroup applications
 * \brief 内存静态路由提供器（兼容与单元测试用途）。
 *
 * 该实现仅做“目标地址精确匹配”，不做最长前缀匹配。
 */
class StaticRsvpRouteProvider : public RsvpRouteProvider
{
  public:
    static TypeId GetTypeId();
    StaticRsvpRouteProvider();
    ~StaticRsvpRouteProvider() override;

    /**
     * \brief 注册一条静态目的地址路由。
     *
     * 主要用于测试 RSVP 控制面是否按“路由查询结果”进行 PATH 转发，
     * 而不是用于构建真实动态路由系统。
     */
    void AddRoute(Ipv4Address destination,
                  Ipv4Address nextHop,
                  Ipv4Address localAddress,
                  uint32_t interfaceIndex,
                  uint32_t metric = 0);

    /**
     * \brief 精确匹配查询。
     * \param destination 目标地址
     * \return 精确命中结果；未命中则 found=false。
     */
    RouteResult Lookup(Ipv4Address destination) const override;

  private:
    std::map<uint32_t, RouteResult> m_routes;
};

} // namespace ns3

#endif /* RSVP_ROUTE_PROVIDER_H */

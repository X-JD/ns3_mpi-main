/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-minimal-example.cc
 * \brief RSVP 最小控制面演示样例。
 *
 * 实验目的：
 * - 在小拓扑中快速观察 PATH/RESV/TEAR 与超时清理的基本行为；
 * - 提供多会话切换与拒绝后释放的 sanity check 场景。
 *
 * 关键边界：
 * - 本例是简化 RSVP 控制面演示，不覆盖完整 RFC 2205 对象语义；
 * - 不用于证明 OSPF 多跳路径计算正确性与真实接口级 QoS 调度能力。
 */

#include "ns3/applications-module.h"   // ns-3 应用层模块
#include "ns3/core-module.h"           // 核心模块（时间、日志等）
#include "ns3/internet-module.h"       // Internet 协议栈
#include "ns3/network-module.h"        // 网络基础模块
#include "ns3/point-to-point-module.h"// 点对点链路模块
#include "ns3/rsvp-app.h"              // 自定义 RSVP 应用
#include "ns3/rsvp-app-helper.h"       // RSVP helper（用于安装应用）

#include <iomanip>
#include <sstream>
#include <string>                      // 标准字符串库

using namespace ns3;                  // 使用 ns3 命名空间

NS_LOG_COMPONENT_DEFINE("RsvpMinimalExample"); // 定义日志组件名称

static std::string
NowString()
{
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(3) << Simulator::Now().GetSeconds() << "s";
    return oss.str();
}

// 简单日志函数，用于打印阶段信息
static void
LogPhase(std::string message)
{
    NS_LOG_INFO(message); // 输出 INFO 级别日志
}

// 切换发送端和路由器到新的 session（用于模拟多会话切换）
static void
SwitchSenderToSession(Ptr<RsvpApp> sender,
                      Ptr<RsvpApp> router,
                      uint32_t sessionId,
                      Ipv4Address receiverAddress)
{
    NS_LOG_INFO(NowString() << " Switching sender/router to session " << sessionId << " target "
                            << receiverAddress);
    sender->SetSessionId(sessionId);             // 设置 sender 的 sessionId
    sender->SetReceiverAddress(receiverAddress); // 设置新的接收端地址
    router->SetDownstreamAddress(receiverAddress); // 更新路由器的下游地址
}

// 打印 session2 持续请求的日志
static void
LogSession2Continuing()
{
    NS_LOG_INFO(NowString() << " Session 2 continues requesting");
}

// 禁用 sender 的 PATH 刷新（用于 teardown 前模拟）
static void
DisablePathRefresh(Ptr<RsvpApp> sender)
{
    NS_LOG_INFO(NowString() << " Disabling sender PATH refresh before teardown");
    sender->SetPathRefreshEnabled(false); // 关闭 PATH refresh
}

int
main(int argc, char* argv[])
{
    Time::SetResolution(Time::NS); // 设置时间精度为纳秒

    // 启用日志
    LogComponentEnable("RsvpMinimalExample", LOG_LEVEL_INFO);
    LogComponentEnable("RsvpApp", LOG_LEVEL_INFO);

    NodeContainer nodes;
    nodes.Create(4); // 创建4个节点（sender / router / receiverA / receiverB）

    // 配置点对点链路
    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps")); // 带宽
    p2p.SetChannelAttribute("Delay", StringValue("2ms"));       // 延迟

    // 安装链路：0-1, 1-2, 1-3
    NetDeviceContainer devices01 = p2p.Install(nodes.Get(0), nodes.Get(1));
    NetDeviceContainer devices12 = p2p.Install(nodes.Get(1), nodes.Get(2));
    NetDeviceContainer devices13 = p2p.Install(nodes.Get(1), nodes.Get(3));

    // 安装协议栈
    InternetStackHelper internet;
    internet.Install(nodes);

    // 分配 IP 地址
    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.1.1.0", "255.255.255.0");
    Ipv4InterfaceContainer interfaces01 = ipv4.Assign(devices01);

    ipv4.SetBase("10.1.2.0", "255.255.255.0");
    Ipv4InterfaceContainer interfaces12 = ipv4.Assign(devices12);

    ipv4.SetBase("10.1.3.0", "255.255.255.0");
    Ipv4InterfaceContainer interfaces13 = ipv4.Assign(devices13);

    // 获取两个接收端地址
    const Ipv4Address receiverAAddress = interfaces12.GetAddress(1);
    const Ipv4Address receiverBAddress = interfaces13.GetAddress(1);

    // -------- sender 配置 --------
    RsvpAppHelper senderHelper;
    senderHelper.SetAttribute("SessionId", UintegerValue(1));              // 初始 session = 1
    senderHelper.SetAttribute("PathRefreshInterval", TimeValue(Seconds(1.0))); // PATH 刷新周期
    senderHelper.SetAttribute("EnablePathRefresh", BooleanValue(true));   // 启用 PATH refresh

    // -------- router 配置 --------
    RsvpAppHelper routerHelper;
    routerHelper.SetAttribute("SessionId", UintegerValue(1));
    routerHelper.SetAttribute("TotalCapacity", UintegerValue(5));         // 总带宽容量
    routerHelper.SetAttribute("SoftStateTimeout", TimeValue(Seconds(2.5))); // 软状态超时
    routerHelper.SetAttribute("SoftStateCheckInterval", TimeValue(Seconds(0.5))); // 检查周期

    // -------- receiver A（正常） --------
    RsvpAppHelper receiverAHelper;
    receiverAHelper.SetAttribute("SessionId", UintegerValue(1));
    receiverAHelper.SetAttribute("RequestedBandwidth", UintegerValue(3)); // 请求带宽
    receiverAHelper.SetAttribute("AutoTeardownOnReject", BooleanValue(false)); // 不自动 teardown

    // -------- receiver B（触发 reject） --------
    RsvpAppHelper receiverBHelper;
    receiverBHelper.SetAttribute("SessionId", UintegerValue(2));
    receiverBHelper.SetAttribute("RequestedBandwidth", UintegerValue(4)); // 请求更大带宽（可能被拒）
    receiverBHelper.SetAttribute("AutoTeardownOnReject", BooleanValue(true)); // 拒绝后自动 teardown

    // 安装应用
    ApplicationContainer senderApps = senderHelper.Install(nodes.Get(0));
    ApplicationContainer routerApps = routerHelper.Install(nodes.Get(1));
    ApplicationContainer receiverAApps = receiverAHelper.Install(nodes.Get(2));
    ApplicationContainer receiverBApps = receiverBHelper.Install(nodes.Get(3));

    // 转换为具体类型指针
    Ptr<RsvpApp> sender = DynamicCast<RsvpApp>(senderApps.Get(0));
    Ptr<RsvpApp> router = DynamicCast<RsvpApp>(routerApps.Get(0));
    Ptr<RsvpApp> receiverA = DynamicCast<RsvpApp>(receiverAApps.Get(0));
    Ptr<RsvpApp> receiverB = DynamicCast<RsvpApp>(receiverBApps.Get(0));

    // -------- 角色设置 --------
    sender->SetRole(RsvpApp::SENDER);
    sender->SetDownstreamAddress(interfaces01.GetAddress(1)); // 指向 router
    sender->SetReceiverAddress(receiverAAddress);             // 初始接收者为 A

    router->SetRole(RsvpApp::ROUTER);
    router->SetUpstreamAddress(interfaces01.GetAddress(0));   // 上游 sender
    router->SetDownstreamAddress(receiverAAddress);           // 下游 receiverA

    receiverA->SetRole(RsvpApp::RECEIVER);
    receiverA->SetUpstreamAddress(interfaces12.GetAddress(0));

    receiverB->SetRole(RsvpApp::RECEIVER);
    receiverB->SetUpstreamAddress(interfaces13.GetAddress(0));

    // 启动应用
    senderApps.Start(Seconds(0.0));
    routerApps.Start(Seconds(0.0));
    receiverAApps.Start(Seconds(0.0));
    receiverBApps.Start(Seconds(0.0));

    // -------- 仿真阶段调度 --------

    // Phase A: 建立 session 1
    Simulator::Schedule(Seconds(0.0),
                        &LogPhase,
                        std::string("--- Phase A: session 1 establish ---"));

    // Phase B: session 2 被拒绝 + 自动 teardown
    Simulator::Schedule(Seconds(2.4),
                        &LogPhase,
                        std::string("--- Phase B: session 2 rejection + auto teardown ---"));

    // 切换到 session 2（receiver B）
    Simulator::Schedule(Seconds(2.5),
                        &SwitchSenderToSession,
                        sender,
                        router,
                        static_cast<uint32_t>(2),
                        receiverBAddress);

    // Phase C: session 1 释放资源
    Simulator::Schedule(Seconds(4.6),
                        &LogPhase,
                        std::string("--- Phase C: session 1 release ---"));

    // Phase D: session 2 重新建立
    Simulator::Schedule(Seconds(7.0),
                        &LogPhase,
                        std::string("--- Phase D: session 2 establish after release ---"));

    Simulator::Schedule(Seconds(7.0), &LogSession2Continuing);

    // Phase E: receiver 主动放弃 reservation
    Simulator::Schedule(Seconds(8.5),
                        &LogPhase,
                        std::string("--- Phase E: receiver abandons reservation ---"));

    Simulator::Schedule(Seconds(8.5), &DisablePathRefresh, sender); // 关闭 refresh
    Simulator::Schedule(Seconds(8.6), &RsvpApp::TriggerResvTear, receiverB, 2); // 触发 ResvTear

    // Phase F: sender 主动发送 PathTear
    Simulator::Schedule(Seconds(9.2),
                        &LogPhase,
                        std::string("--- Phase F: explicit PathTear ---"));

    Simulator::Schedule(Seconds(9.3),
                        static_cast<void (RsvpApp::*)()>(&RsvpApp::SendPathTear),
                        sender);

    // 停止应用
    senderApps.Stop(Seconds(11.0));
    routerApps.Stop(Seconds(11.0));
    receiverAApps.Stop(Seconds(11.0));
    receiverBApps.Stop(Seconds(11.0));

    // 停止仿真
    Simulator::Stop(Seconds(11.0));
    Simulator::Run();     // 运行仿真
    Simulator::Destroy(); // 清理资源

    return 0;
}

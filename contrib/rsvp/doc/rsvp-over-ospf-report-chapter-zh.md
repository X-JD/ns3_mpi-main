# 基于自定义 OSPF 的简化 RSVP 协议仿真实现报告章节草稿

## 1. 设计目标

本研究面向网络资源预留机制的仿真验证需求，目标是在 `ns-3.40` 中构建“自定义 OSPF 路由 + 简化 RSVP 控制面 + 原型化 QoS 数据面”的协同实验框架。其核心问题是：在 RSVP 不承担路由计算的前提下，能否依托 OSPF 提供的路径信息，在多跳拓扑中稳定完成资源预留建立、维护与释放。

为保证研究范围可控，本工作将目标限定为 RSVP 核心机制子集的工程化落地与实验可复现验证，而非完整复现 RFC 2205 全部对象语义、错误处理流程与标准协议栈细节。实验重点放在 `20x15`（`300` 节点）ground 拓扑下控制面闭环与 protected 流量的基础 QoS 保护效果。

## 2. 系统架构

系统由三层逻辑组成。

第一层为路由层：由 `contrib/ospf` 提供全网可达路径与下一跳信息。第二层为 RSVP 控制层：负责 `Path/Resv` 状态建立、soft-state 刷新与超时、`PathTear` 主动释放以及 admission control 决策。第三层为实验化数据层：由应用层 `RsvpQosForwarder` 对受保护流量执行基于 token bucket 的转发与限速。

该架构的设计原则是“路由与预留解耦、控制与数据弱耦合”：路由层仅提供下一跳查询接口，RSVP 控制层据此建立路径状态，数据层读取会话与预留结果执行转发策略。此结构有利于在不改变 OSPF 核心逻辑的条件下评估 RSVP 机制。

## 3. RSVP 控制面设计

当前控制面采用 receiver-oriented reservation 思路。sender 发起 `Path` 消息后，报文沿 OSPF 提供的 next-hop 逐跳前进，路径中间节点记录 `PathState`；receiver 收到 `Path` 后发起 `Resv`，并沿 `PathState.previousHop` 逆向返回 sender，沿途节点建立 `ResvState`。

状态维护遵循 soft-state 机制：系统支持周期性刷新与 timeout 清理，同时保留 `PathTear` 主动释放流程。在当前实现与已完成实验范围内，多跳路径上的 `PathState`、`ResvState` 及其关联资源可完成建立、刷新与清理闭环。

在多会话维度，控制面已支持 sequential 与 concurrent 两类模式，并在 shared-bottleneck 场景中支持 admission reject。被拒绝会话不会建立 reservation，且不会引发接口级 over-reservation。

## 4. OSPF 路由集成

为将 RSVP 控制逻辑与具体路由实现解耦，系统引入 `RsvpRouteProvider` 抽象接口，并提供 `OspfRsvpRouteProvider` 适配实现。RSVP 在处理 `Path` 转发时，通过 `OspfApp::LookupRoute(...)` 查询目标 receiver 的 `nextHop`、`interfaceIndex` 与 `metric`，从而替代手工配置的上下游节点关系。

针对直连路由场景（`gateway=0.0.0.0`），实现将下一跳解析为目的地址，以保证路径语义一致。该集成方式在 `fullGround300` 已覆盖实验中支持 `Path/Resv/PathTear` 的端到端闭环运行，说明在当前参数范围内 RSVP 控制过程可构建在自定义 OSPF 路由结果之上。

## 5. 资源预留与 Admission Control

资源预留采用出接口粒度管理。路径阶段记录 `PathState.outgoingInterface`，`Resv` 返回时按数据方向对应接口执行 admission 决策。系统支持接口容量配置与查询，包括 `SetInterfaceCapacity`、`GetInterfaceReservedBandwidth`、`HasInterfaceReservation`。

当 admission 通过时，节点登记会话级接口预留；当发生 `PathTear` 或 timeout 时，预留状态释放。当前 shared-bottleneck 实验配置显示：在接口容量受限条件下，系统可稳定触发 reject，且拒绝会话不占用资源，接口累计预留不超过容量上界。

## 6. QoS 数据面设计

当前 QoS 数据面为应用层原型，而非 `TrafficControl/QueueDisc/NetDevice` 层实现。其核心组件为 `RsvpQosForwarder`，通过 `RsvpFlowTag(sessionId)` 区分受保护流，结合 protected session registry 与 receiver registry 完成会话识别与转发目标解析。

在多跳模式下，`EnableHopByHopForwarding` 与 `NextHopForwarderPort` 用于驱动 protected 数据包逐跳转发；在速率控制方面，系统沿用现有 token bucket 语义。单 forwarder 基线实验表明，`reservation=200 Kbps`、`offered=400 Kbps` 时 protected throughput 约为 `190~200 Kbps`，且 best-effort 仍有服务能力。

需要补充的是，在当前实现中，hop-by-hop 重点覆盖 protected tagged flow；best-effort 在部分 example 中仍采用 fixed forwarding 或被关闭，因此不应将其表述为完整的 best-effort hop-by-hop 数据面。

需要指出，该数据面设计用于验证 RSVP 预留结果对流量转发的可操作性，不等价于标准 IntServ 路由器出接口调度模型。

## 7. 实验拓扑与参数

核心实验拓扑为 `20x15` ground 网格（共 `300` 节点），包含第一行水平环形连接与按列垂直环形连接。路由由自定义 OSPF 预先安装，实验通过 `fullGround300=true` 启用大规模场景。

实验类别覆盖控制面与数据面两大类。控制面包括单会话、顺序多会话、并发多会话与 shared-bottleneck reject。数据面包括 4 节点小拓扑验证、300 节点单 flow、顺序多会话 smoke、并发 smoke 以及 bounded stress。

并发数据面区分两种负载语义：`smoke` 模式强调功能闭环与稳定回归，可能将 effective offered 限制到 reserved；`stress` 模式保留 offered>`reserved` 条件，用于观察过载下状态稳定性与运行完成性。

此外，论文常用的 `rsvp-ospf-control-plane-example`、`rsvp-ospf-hop-by-hop-forwarding-example` 与 `rsvp-ground300-bounded-stress-example` 当前均为独立仿真入口：每个 example 在自身 `main()` 内完成拓扑、协议安装、调度和结果判定，不再通过运行时调用其他 example 的方式间接执行。

## 8. 实验结果分析

### 8.1 控制面结果

在 `rsvp-ospf-ground-control-example` 中，300 节点单会话场景可完成路径发现、`Path` 到达、`Resv` 回传与 `PathTear` 清理。顺序与并发多会话场景可完成会话建立与释放。shared-bottleneck 场景下 admission reject 可稳定触发，且未观察到 over-reservation。

### 8.2 数据面结果

在 `rsvp-qos-congestion-example` 单 forwarder 基线中，受保护流在 `reservation=200 Kbps` 条件下吞吐保持在约 `190~200 Kbps`，best-effort 吞吐大于 0，teardown 后会话保护与预留状态释放。4 节点 hop-by-hop 场景与 300 节点单 flow 场景均显示 protected 流量可到达 receiver，且 teardown 清理可完成。

在 300 节点多会话数据面中，sequential smoke 可实现 route/reservation/data/teardown 全流程闭环。concurrent smoke（如 3 会话）可验证受保护会话共存与聚合转发，聚合吞吐接近预留总量水平；但该结果属于功能性 smoke 验证，不应解释为大规模性能上限评测。`rsvp-ground300-bounded-stress-example` 在默认参数下 `Final result: PASS`，并能验证路由可达、预留建立、protected 包到达与 teardown 清理；若聚合吞吐低于目标，则以 `WARN` 呈现，不可表述为 throughput 达标。

### 8.3 已验证结论与未验证内容

已验证结论：
- 简化 RSVP 控制面可在自定义 OSPF 路由之上完成多跳 `Path/Resv/PathTear/timeout` 闭环。
- 出接口级 admission control 可执行资源接受/拒绝，并避免 over-reservation。
- 应用层 hop-by-hop `RsvpQosForwarder` 可在多跳路径上传递 protected 流量，并在 smoke 级场景实现近预留带宽的保护效果。

未验证或仅部分验证内容：
- 未证明 concurrent stress 过载场景的吞吐达标能力；bounded stress 当前仅能支持状态稳定性结论。
- 因此，bounded stress 在当前实验中不得标注为 throughput 达标结论。
- 未验证链路故障与 OSPF 重路由后的 RSVP 自动迁移。
- 未完成 per-session fairness 的定量评估。
- 未验证设备级队列语义下的真实接口调度效果。

## 9. 与标准 RSVP 的差异

当前实现属于“机制导向的简化 RSVP 原型”，与 RFC 2205 的完整标准语义存在系统性差异。

一是业务范围差异：当前聚焦 unicast 单源单目的，不支持 multicast RSVP。二是对象模型差异：未完整实现 `FILTER_SPEC`、`SENDER_TEMPLATE`、`FLOWSPEC`、`ADSPEC` 等标准对象语义，资源请求主要以 `requestedBandwidthKbps` 近似。三是风格与错误处理差异：未实现 WF/FF/SE 等 style，也未形成完整 `PathErr/ResvErr` 协议状态机。四是实现层级差异：控制消息基于 ns-3 应用层逻辑建模，数据面为应用层 hop-by-hop forwarder，尚未进入标准 IntServ 所对应的接口调度层。

因此，该实现应定位为 RSVP over OSPF 的仿真研究原型，而非标准 RSVP 协议栈等价实现。

## 10. 局限性

本研究当前局限可归纳为三类。

第一类为数据面保真度局限：`RsvpQosForwarder` 是应用层转发组件，不是 QueueDisc/NetDevice 层机制，难以直接刻画设备级队列竞争、接口调度细节与链路层交互；同时，best-effort 在部分实验中仍为 fixed forwarding 或关闭。第二类为实验语义局限：300 节点数据面仍以 smoke 级功能验证为主，concurrent smoke 不等价于过载性能评测，bounded stress 吞吐尚未达标。第三类为协议完备性局限：未覆盖完整 RSVP 对象体系、style 语义、动态重路由迁移与 fairness 评估。

据此，当前结果更适合支撑“机制可行性”论证，而不宜外推至“标准一致性”或“系统性能上限”结论。

## 11. 小结

本阶段工作完成了“自定义 OSPF 路由 + 简化 RSVP 控制面 + 应用层 hop-by-hop QoS 数据面”的可运行原型，并在 300 节点 ground 拓扑下给出了可复现实验结果。控制面在多跳场景中可完成状态建立、维护与释放；admission control 在瓶颈场景下可实现资源拒绝与容量约束；数据面在 smoke 级实验中展示了 protected 流量的基础保护能力。

与此同时，研究边界需严格限定：当前实现并非完整 RFC 2205 RSVP，数据面并非真实接口调度层，concurrent stress 吞吐能力尚未得到达标验证。后续工作应围绕动态网络场景、stress 可运行性与更高保真数据面演进开展，以逐步提升模型的标准语义覆盖度与性能解释力。

# 基于自定义 OSPF 的简化 RSVP 协议仿真实现阶段性总结

## 1. 研究背景与目标

资源预留协议（RSVP）是面向服务质量（QoS）保障的控制协议，其核心作用是在端到端路径上建立、维护与释放资源预留状态。RSVP 本身并不承担路由计算职能，而是依赖底层路由协议提供转发路径。在这一前提下，将 RSVP 与路由模块协同，是开展资源预留机制仿真研究的关键。

本项目的目标是在 `ns-3.40` 中实现一个面向实验研究的简化版 RSVP，并使其运行在自定义 `contrib/ospf` 模块之上，进而在 `20x15`（共 `300` 节点）的 ground 拓扑中验证 RSVP 沿 OSPF 路径建立与释放资源预留的可行性。同时，项目通过简化的 hop-by-hop `RsvpQosForwarder` 数据面原型，验证 RSVP 预留对 protected flow 的限速与保护效果。

需要强调的是，本项目并非以完整复现 RFC 2205 为目标，而是构建适合 ns-3 仿真实验的 RSVP 核心机制子集，用于验证控制面闭环与基础数据面保护能力。

## 2. 当前已经实现的功能

### 2.1 RSVP 控制面

当前实现已经覆盖简化 RSVP 控制面的主要闭环流程。`Path` 消息可由 sender 按 OSPF `nextHop` 逐跳转发到 receiver；`Resv` 消息由 receiver 发起，并沿 `PathState.previousHop` 逐跳返回 sender。多跳路径上的中间节点均可维护 `PathState` 与 `ResvState`，从而支撑沿途状态建立与刷新。

在状态释放方面，系统同时支持 `PathTear` 主动释放和 soft-state timeout 自动释放，两种机制均可在多跳路径中完成状态清理。面向多会话场景，控制面已支持 sequential 与 concurrent 两种组织方式，并可在 shared-bottleneck 条件下稳定触发 admission reject；被拒绝会话不会建立 reservation，且不会造成 over-reservation。

### 2.2 与自定义 OSPF 的结合

为实现 RSVP 与 OSPF 的解耦与协同，项目引入了 `RsvpRouteProvider` 抽象层及 `OspfRsvpRouteProvider` 实现。RSVP 控制逻辑不再依赖手工指定 downstream/upstream，而是通过 `OspfApp::LookupRoute(...)` 查询目标 receiver 的 `nextHop`、`interfaceIndex` 与 `metric`。

针对直连路由 `gateway=0.0.0.0` 的情况，当前实现支持将 `nextHop` 解析为 destination 地址，从而保持路径解析一致性。在 `300` 节点 ground 拓扑中，RSVP 已能够依托 OSPF 计算路径完成 `Path`/`Resv`/`PathTear` 全流程。

### 2.3 出接口级 admission control

当前实现已具备出接口粒度的 admission control 能力。`PathState` 记录 `outgoingInterface`，`Resv` 到达中间节点后可依据数据方向对应的 `outgoingInterface` 执行 per-interface admission 决策。

接口资源管理方面，已支持 `SetInterfaceCapacity`、`GetInterfaceReservedBandwidth` 与 `HasInterfaceReservation`。当 admission 成功后，会为对应 session 登记接口预留；当发生 `PathTear` 或 timeout 时，接口预留可正确释放。在 shared-bottleneck 场景下，系统能够稳定触发 reject，并避免累计 reserved bandwidth 超出接口容量。

### 2.4 QoS 数据面

当前数据面已实现应用层 `RsvpQosForwarder` 原型，配合 `RsvpFlowTag(sessionId)`、protected session registry、session receiver registry、`EnableHopByHopForwarding` 与 `NextHopForwarderPort`，支持 protected tagged flow 的 hop-by-hop 逐跳转发。

在单 forwarder 基线中，`protected offered=400 Kbps`、`reservation=200 Kbps` 时，protected throughput 可被限制在约 `190~200 Kbps`。在 4 节点 `S--R1--R2--D` 小拓扑中，protected flow 可逐跳到达 receiver。面向 `fullGround300`，单 flow 与 sequential/concurrent smoke data-plane 已完成验证。`PathTear` 后 forwarder 的 protected session、receiver registry 与 interface reservation 可被清理。

## 3. 300 节点 ground 拓扑实验能力

当前实验拓扑为 `20x15` 规则网格，共 `300` 个节点。拓扑连通方式包括第一行水平环形连接，以及每一列垂直环形连接；路由由自定义 OSPF 负责安装与收敛。通过 `fullGround300=true`，可在统一配置下运行控制面与数据面实验。

控制面能力已覆盖单 session、sequential multi-session、concurrent multi-session 以及 shared-bottleneck admission reject。数据面能力已覆盖单 protected QoS flow、sequential multi-session data-plane smoke、concurrent smoke data-plane，以及 bounded stress 状态稳定性验证。

需要明确的是，`fullGround300` 数据面结果目前仍以 smoke 级功能验证为主，尚不构成大规模性能评测结论。

另外，面向论文复现的 `rsvp-ospf-control-plane-example`、`rsvp-ospf-hop-by-hop-forwarding-example` 与 `rsvp-ground300-bounded-stress-example` 已改造为独立仿真程序：各自 `main()` 直接执行仿真流程，不再通过运行时调用其他 example 实现。

## 4. 与标准 RSVP / RFC 2205 的区别

### 4.1 支持的核心机制

当前实现保留了 RSVP 的若干核心思想，包括 receiver-oriented reservation、`Path/Resv` 双向控制过程、soft-state、refresh/timeout、tear 释放、沿路由路径逐跳建立状态，以及 admission control。

### 4.2 未完整实现或简化的机制

当前实现属于仿真研究导向的简化模型，与标准 RSVP 仍存在显著差异。

1. 不支持 multicast RSVP，当前实验聚焦 unicast 单源单目的会话。
2. 不支持标准 RSVP 完整的 session/sender template/filter spec 语义，当前主要使用 `sessionId`、senderAddress、receiverAddress 区分会话，未完整实现 RFC 对象体系。
3. 不支持完整 reservation style，未实现 WF、FF、SE 等风格，当前更接近固定单发送方 reservation。
4. 不支持完整错误消息流程，`PathErr/ResvErr` 尚未作为完整协议状态机实现，admission reject 主要通过仿真状态与日志体现。
5. 不支持完整策略控制与策略对象，尚无 policy control、认证或权限判定。
6. 不支持完整流量描述对象，未完整实现 `SENDER_TSPEC`、`ADSPEC`、`FLOWSPEC`；当前以 `requestedBandwidthKbps` 近似表达资源请求。
7. 不支持完整 refresh reduction，仅实现基础 soft-state refresh/timeout，不覆盖 RFC 后续扩展优化。
8. 不处理真实 IP 层 RSVP 协议号流程，当前控制消息采用 ns-3 应用层逻辑模拟，而非完整 IP protocol 46 协议栈实现。
9. 数据面不是标准 IntServ/QueueDisc 实现，`RsvpQosForwarder` 为应用层 hop-by-hop forwarder，并非 `TrafficControl/QueueDisc/NetDevice` 层真实出接口调度。
10. best-effort hop-by-hop 数据面尚未完整实现，当前重点为 protected tagged flow，best-effort 在部分 example 中仍采用 fixed forwarding 或被关闭。
11. 不支持链路故障与 OSPF 重路由后的 RSVP 自动迁移，当前实验主要针对静态收敛后路径。
12. 不评估 per-session fairness，concurrent smoke 仅验证聚合吞吐与状态共存。

因此，当前实现应被视为用于仿真研究的 RSVP 核心机制原型，而非完整标准 RSVP 协议栈。

## 5. 已完成的实验验证

| 实验类别 | Example | 拓扑 | 验证内容 | 主要结果 | 结论 |
|---|---|---|---|---|---|
| 单 forwarder QoS baseline | `rsvp-qos-congestion-example` | 单 forwarder 路径 | token bucket 限速、best-effort 共存、teardown 释放 | `reservation=200 Kbps` 下 protected throughput 约 `190~200 Kbps`，best-effort `>0`，teardown 后释放 | 通过，作为 QoS 基线 |
| 300 节点控制面单 session | `rsvp-ground300-control-smoke-example` | fullGround300 | `Path/Resv/PathTear` 沿 OSPF 路径工作 | 路径可达、状态可建、清理可完成 | 通过，控制面闭环成立 |
| 300 节点 concurrent control-plane | `rsvp-ospf-ground-control-example`（`multiSession + concurrentSessions`） | fullGround300 | 多 session 并发建立与清理 | 多会话可建立并释放 | 通过，并发控制面可用 |
| shared-bottleneck admission reject | `rsvp-ospf-ground-control-example`（shared-bottleneck 参数组） | fullGround300 | 瓶颈接口拒绝行为与 over-reserve 防护 | 可稳定触发 reject，未出现 over-reservation | 通过，admission reject 机制有效 |
| 小拓扑 hop-by-hop QoS | `rsvp-ospf-hop-by-hop-forwarding-example` | `S--R1--R2--D` | protected flow 逐跳转发与限速 | receiver 可接收 protected 数据，throughput 接近 reserved | 通过，数据面原型可行 |
| 300 节点 hop-by-hop QoS single flow | `rsvp-ospf-hop-by-hop-qos-example --fullGround300=true` | fullGround300 | 单 protected flow 跨多跳转发与清理 | protected sink 收到数据，teardown 清理完成 | 通过，fullGround300 单 flow 可用 |
| 300 节点 sequential data-plane | `rsvp-ospf-hop-by-hop-qos-example`（sequential 参数组） | fullGround300 | 多 session 顺序执行的 route/reservation/data/teardown | 顺序会话可完整闭环 | 通过，smoke 级 sequential 验证完成 |
| 300 节点 concurrent smoke data-plane | `rsvp-ospf-hop-by-hop-qos-example`（concurrent smoke） | fullGround300 | 并发会话共存与聚合转发 | 3 sessions 下 aggregate throughput 接近 `300 Kbps`，且 smoke 会将 effective offered 限制到 reserved | 通过，功能性并发验证成立 |
| bounded stress data-plane | `rsvp-ground300-bounded-stress-example` | fullGround300 | offered>`reserved` 条件下有界运行与状态清理 | 默认运行 `Final result: PASS`；可验证路由、预留、protected 包到达与状态清理；吞吐低于目标时输出 WARN | 仅可作为状态稳定性验证，不能表述为吞吐达标 |

## 6. 当前实现的局限性

从系统层面看，当前结果主要证明了协议机制可运行性，而非高保真网络设备级 QoS 性能边界。首先，数据面仍基于应用层 forwarder 原型，不是 `QueueDisc/NetDevice` 出接口调度，因此对真实链路队列竞争、设备级丢包与时延行为的刻画能力有限。其次，best-effort hop-by-hop 仍未完整实现，导致 mixed traffic 的端到端路径一致性与竞争关系尚未完全闭合。

在压力语义方面，bounded stress 场景虽可完成并保持状态清理，但吞吐未达目标；而 concurrent smoke 由于存在 effective offered 限制，不等价于真正过载压力测试。此外，当前实验尚未覆盖链路故障、拓扑变化与 OSPF 重路由后的 RSVP 状态迁移，也未对 per-session fairness 进行定量评估。

在协议完备性方面，当前模型未实现完整 RSVP 对象体系与 style 语义。因而即使在 300 节点规模上已具备较完整 smoke 级机制验证，也不能据此替代大规模性能评估或完整标准一致性结论。当前阶段的核心价值在于验证机制正确性与实验可复现性，而非证明系统性能上限。

## 7. 下一步改动方向

### 7.1 近期方向：完善应用层 hop-by-hop QoS 数据面

近期工作可在不改变总体架构的前提下，继续提升应用层数据面可观测性与稳定性。重点包括优化 stress 模式下的事件开销，在保持 offered>`reserved` 语义下提高 concurrent stress 的可运行性；补全 best-effort hop-by-hop forwarding；增加 per-hop throughput/drop/delay 统计；增加 per-session fairness 指标；并扩展更多多 session 数据面实验配置。

### 7.2 中期方向：增强动态场景

中期应将实验从静态收敛场景拓展到动态网络过程，包括链路故障注入、OSPF 重路由触发、旧路径 RSVP 状态 timeout 清理以及新路径 reservation 重建。同时，可逐步引入 admission reject 后的错误通知机制，并完善 `ResvErr/PathErr` 的协议化处理流程。

### 7.3 长期方向：向更真实的数据面演进

长期目标是将 RSVP 资源预留约束从应用层 forwarder 迁移到更真实的 `QueueDisc/TrafficControl` 数据面，实现 reservation 与真实 `NetDevice` 出接口队列绑定，逐步替代 `RsvpQosForwarder`。在此基础上，可推进更接近 IntServ 的调度机制，并与标准 RSVP 对象模型进一步对齐，逐步支持更多 RFC 2205 语义（如 filter spec、style、flowspec）。

## 8. 阶段性结论

截至当前阶段，项目已经完成“简化 RSVP + 自定义 OSPF + 300 节点 ground 拓扑”的控制面闭环验证，并完成了 hop-by-hop protected QoS 数据面的原型级验证。`admission control`、`PathTear`、soft-state timeout 与 shared-bottleneck reject 均可稳定工作，说明该实现可作为 ns-3 中研究 RSVP over OSPF 资源预留机制的实验原型。

同时必须明确，当前实现仍非完整 RFC 2205 RSVP 协议栈；数据面仍属于应用层简化模型；concurrent stress 的性能表现与真实出接口 QoS 能力仍需后续工作进一步完善。因此，现阶段结论应限定在“机制可行性与原型验证成立”的范围内，而不应外推为标准一致性或高负载性能达标结论。

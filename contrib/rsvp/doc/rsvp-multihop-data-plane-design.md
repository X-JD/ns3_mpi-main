# RSVP 多跳数据平面设计

## 范围

本文档评估在当前 `contrib/rsvp` 的 RSVP 多跳控制平面工作之后，数据平面的实现选项。

本步骤仅为设计：
- 不实现新的数据平面行为。
- 不改变 RSVP/OSPF 协议行为。
- 不改变 token bucket 调度算法。

另请参见：
- `rsvp-experiment-matrix.md`

## 当前代码 Baseline

基于以下当前代码：
- `contrib/rsvp/model/rsvp-app.h`
- `contrib/rsvp/model/rsvp-app.cc`
- `contrib/rsvp/model/rsvp-qos-forwarder.h`
- `contrib/rsvp/model/rsvp-qos-forwarder.cc`
- `contrib/rsvp/model/rsvp-route-provider.h`
- `contrib/rsvp/model/ospf-rsvp-route-provider.h`
- `contrib/rsvp/examples/rsvp-qos-congestion-example.cc`
- `contrib/rsvp/examples/rsvp-ospf-ground-control-example.cc`

### 控制平面状态

当前 RSVP 控制平面已经支持多跳行为：
- 通过 `RsvpRouteProvider` / `OspfRsvpRouteProvider` 进行 OSPF 支撑的查找。
- PATH 沿 OSPF 下一跳决策转发。
- RESV 沿 `PathState.previousHop` 反向转发。
- PATHTEAR 沿 `PathState.nextHop` 向下游转发。
- PATH/RESV/reservation 状态的软状态超时清理。
- 使用 `PathState.outgoingInterface` 进行逐接口准入控制，并回退到总容量逻辑。
- `rsvp-ospf-ground-control-example` 中的共享瓶颈并发准入拒绝控制平面场景。

### 数据平面状态

当前数据平面实现仍然位于应用层：
- `RsvpQosForwarder` 是应用级 UDP forwarder。
- 它根据 `RsvpFlowTag(sessionId)` 和预留状态对流量分类。
- 它使用 token bucket 逻辑应用 protected 与 best-effort 调度。
- 现在它会存储受保护预留元数据：
  - `sessionId`
  - `reservedBandwidthKbps`
  - `outgoingInterface`
  - `nextHop`
  - `usesInterfaceAdmission`

尚未实现的内容：
- IP/QueueDisc/NetDevice 级别的真实逐跳转发。
- ns-3 traffic-control 路径中逐出接口的 QueueDisc-aware RSVP 执行机制。
- OSPF-ground 例程中的真实多跳数据平面验证。

### 现有例程验证的内容

- `rsvp-ospf-ground-control-example` 验证控制平面行为（PATH/RESV/PATHTEAR/timeout/admission），而不是真实多跳数据平面。
- `rsvp-qos-congestion-example` 在一个 `RsvpQosForwarder` 跳上验证 token-bucket QoS，并将 200 Kbps 语义保留为回归 baseline。

## 选项 A：应用层逐跳 RsvpQosForwarder

### 名称

应用层逐跳 `RsvpQosForwarder`。

### 设计概要

- 在每个 RSVP 路由器节点上安装一个 `RsvpQosForwarder`。
- 发送端流量被定向到第一跳 forwarder UDP 端口。
- Forwarder 读取 `RsvpFlowTag(sessionId)`。
- Forwarder 通过预留元数据和/或路由查找解析每个会话的转发目标。
- 如果下一跳是接收端侧 sink，则转发到接收端 sink 端口。
- 如果下一跳是另一个 RSVP 路由器，则转发到该路由器的 forwarder 监听端口。
- 每一跳执行本地 protected/best-effort token bucket 行为。

### 优点

- 直接复用当前 `RsvpQosForwarder` 和 token-bucket 实现。
- 增量代码改动最小。
- 与现有 `rsvp-qos-congestion-example` 的调试和统计风格一致。
- 是通向端到端原型的最快路径：RSVP 控制平面 + OSPF + 简化多跳数据平面。
- 对当前控制平面工作的回归风险更低。
- 适合近期研究原型和有限流量的 300 节点 smoke。

### 限制

- 仍然是应用层转发，不是原生 IP 转发行为。
- 数据包路径绑定到 forwarder 端口，而不是纯 IP 路由器转发。
- 绕过 ns-3 queue-disc/netdevice 转发路径语义。
- socket 级转发在多跳路径中引入额外应用语义。
- 对排队时延、设备级丢包和链路层竞争研究的保真度较低。
- 最终会偏离真实 RSVP/IntServ 路由器数据平面建模。

### 选项 A 所需的主要代码改动

- 为 `RsvpQosForwarder` 扩展 route-provider 支持。
- 在 forwarder 中添加会话注册表：`sessionId -> receiverAddress`（以及可选 sink 端口元组）。
- 添加区分 router-hop 与 receiver-sink hop 的 forwarder 下一跳决策逻辑。
- 添加一个新的多跳 QoS 例程，与现有控制平面例程分离。
- 保留 `rsvp-qos-congestion-example` 作为单跳 token-bucket 回归测试。

## 选项 B：QueueDisc / NetDevice 级 RSVP-aware QoS

### 名称

QueueDisc / NetDevice 级 RSVP-aware QoS。

### 设计概要

- 数据包直接发送到接收端 IP。
- OSPF/IP 转发路径仍然是唯一转发路径。
- RSVP 控制平面安装逐接口预留状态。
- QueueDisc（或 NetDevice 队列层）根据 RSVP tag/session 对数据包分类。
- 在 queue-disc 路径中执行逐出接口 protected/best-effort 排队和 token bucket 限速。
- 预留安装/释放与 RSVP 控制平面事件同步。

### 优点

- 更接近真实路由器数据平面行为。
- 数据路径遵循真实 IP 路由计算和转发。
- 更适合作为排队时延、拥塞和接口竞争研究的基础。
- 更好地匹配控制平面中已经实现的逐接口准入控制语义。
- 更有利于长期扩展到多流实验、故障和重路由场景。

### 限制

- 实现范围显著更大。
- 需要更深入地改动 ns-3 traffic-control 集成。
- 需要仔细验证 tag 在转发路径中的传播/分类。
- 涉及组件更多，回归风险更高。
- 调试和插桩复杂度远高于选项 A。
- 阻碍近期 RSVP 实验进展的风险更高。

### 选项 B 所需的主要代码改动

- 创建 `RsvpQueueDisc`（或等价）分类器/调度器组件。
- 实现基于 `RsvpFlowTag(sessionId)` 的数据包分类。
- 为每个出接口维护 protected/best-effort 队列和 token bucket。
- 从 `RsvpApp` 的 RESV accept/release 路径添加接口级预留更新 hook。
- 确保 PATHTEAR/timeout 释放路径会更新 queue-disc 预留。
- 添加专用 queue-disc 测试和真实 IP 多跳 QoS 例程。

## 建议

### 短期建议

优先选择 **选项 A**。

原因：
- 当前代码已经具有 `RsvpQosForwarder`、`RsvpFlowTag`、token bucket 和逐会话元数据。
- 控制平面（OSPF + RSVP 多跳 + 逐接口准入）已经稳定。
- 选项 A 可以以最低风险和最少代码扰动提供快速端到端验证。
- 它能保持当前回归 baseline（`rsvp-qos-congestion-example`、RSVP 测试）稳定。

### 长期建议

在选项 A 原型目标完成后，将 **选项 B** 作为第二阶段采用。

原因：
- 选项 B 是开展高保真排队/接口行为研究的正确路径。
- 它应被规划为一个专门迁移阶段，在从选项 A 获得原型证据后再进行。

## 选项 A 实施计划

### 阶段 A1：Forwarder route-provider 集成

- 向 `RsvpQosForwarder` 添加 `SetRouteProvider(...)`。
- 添加会话接收端注册 API，例如 `RegisterSessionReceiver(sessionId, receiverAddress)`。
- 支持在 forwarder 中按会话 ID 查找接收端信息。
- **不**改变 token-bucket 调度算法。
- 只为注册表和下一跳查找 plumbing 添加单元测试。

### 阶段 A2：逐跳转发行为

- 在 forwarder 接收路径中，为会话接收端解析下一跳。
- 如果下一跳到达接收端侧 sink，则转发到 sink 端口。
- 否则转发到下一路由器 forwarder 监听端口。
- 保持 protected/best-effort 分类不变。
- 添加逐跳已转发字节计数器。

### 阶段 A3：多跳 QoS 例程（先从小拓扑开始）

- 添加一个专用例程，例如 `rsvp-ospf-ground-qos-forwarder-example.cc`。
- 从 4x3 拓扑开始。
- 验证：控制平面已建立 + 多跳转发受保护流。
- 打印端到端吞吐量和逐跳受保护转发字节数。

### 阶段 A4：300 节点单流 smoke

- 复用完整 ground 拓扑，只使用一个 QoS 流。
- 验证受保护吞吐量接近预留目标。
- 验证 PATHTEAR/timeout 移除保护和预留状态。
- 保持实验轻量（此处不做重型多流吞吐 stress）。

### 阶段 A5：多会话数据平面

- 在 A1-A4 稳定后，从单流扩展到多会话。
- 从顺序会话开始，再到并发会话。
- 保持日志/统计有界，避免输出爆炸。
- 复用共享瓶颈控制平面场景思路进行数据平面 stress。

## 选项 B 长期计划

### 阶段 B1

- 调研 ns-3 traffic-control 集成点以及转发路径中的 packet-tag 可见性。

### 阶段 B2

- 实现最小 RSVP-aware queue-disc 分类（`sessionId` protected/best-effort 拆分）。

### 阶段 B3

- 将逐接口预留安装/释放从 RSVP 控制平面绑定到 queue-disc 状态。

### 阶段 B4

- 添加基于 queue-disc 路径的真实 IP 多跳 QoS 例程，并与选项 A 行为进行比较。

### 阶段 B5

- 在选项 A 与选项 B 之间进行对比分析（吞吐量、时延、丢包、复杂度）。

## 风险与验证指标

### 选项 A 风险

- 应用层路径可能偏离实际 IP 转发路径。
- 端口级连线在大拓扑中容易出错。
- 需要显式检查每一跳下一跳是否与 RSVP PATH 状态和路由查找一致。

### 选项 B 风险

- 工程范围更大，回归风险更高。
- Queue-disc 集成和 packet-tag 分类正确性并不简单。
- 调试和插桩成本显著更高。

### 任一路径的验证指标

- PATH 建立状态。
- RESV 建立状态。
- 接口预留带宽。
- 受保护吞吐量。
- Best-effort 吞吐量。
- 逐跳转发字节数。
- Protected 和 best-effort 丢包。
- PATHTEAR 清理正确性。
- Timeout 清理正确性。
- 300 节点运行时间/事件规模。

## 推荐下一步

下一步实现 **阶段 A1**。

具体下一步范围：
- 为 `RsvpQosForwarder` 添加 RouteProvider 支持。
- 为 `RsvpQosForwarder` 添加会话接收端注册表。
- 保持 token-bucket 调度算法不变。
- 此步骤中**不**添加多跳吞吐量例程。
- 添加单元测试以验证：
  - sessionId 到接收端的查找可用；
  - forwarder 可以通过 route provider plumbing 查询下一跳。

A1 通过后，继续进入阶段 A2（实际逐跳转发行为）。

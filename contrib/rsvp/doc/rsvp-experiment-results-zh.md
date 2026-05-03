# RSVP 实验结果整理

## 1. 实验总体定位

本文档面向论文写作，整理当前 `contrib/rsvp/examples` 的实验结果与结论边界。当前实验体系验证的是**简化 RSVP over OSPF 仿真原型**，覆盖以下机制：

- RSVP `Path/Resv` 控制面；
- receiver-triggered reservation；
- `PathTear` 主动释放；
- soft-state timeout；
- admission control（accept/reject）；
- 应用层 QoS forwarder（`RsvpQosForwarder`）；
- RSVP over OSPF route provider；
- OSPF hop-by-hop protected forwarding；
- `ground300` 控制面 smoke；
- bounded stress 状态稳定性；
- 链路故障后的 OSPF 重路由与 RSVP 重新预留。

边界前提（用于防止论文结论外推）：

- 当前实现不是完整 RFC 2205 协议栈；
- 不验证 multicast RSVP；
- 不实现完整 `FILTER_SPEC / SENDER_TEMPLATE / FLOWSPEC / ADSPEC / style`；
- 不实现完整 `PathErr / ResvErr / ResvConf` 协议流程；
- QoS 数据面是应用层原型，不等价于 `QueueDisc / TrafficControl / NetDevice` 层真实调度；
- stress 相关实验当前只支持“状态稳定性”结论，不支持“吞吐达标/性能上限”结论。

## 1.1 论文实验入口独立性说明

当前论文常用的以下 3 个 example 已改造为**独立仿真程序**，其 `main()` 内直接完成拓扑构建、协议安装、调度与结果判定，不再通过运行时调用其他 example：

- `rsvp-ospf-control-plane-example`
- `rsvp-ospf-hop-by-hop-forwarding-example`
- `rsvp-ground300-bounded-stress-example`

## 2. 实验总览表

> 本节结果基于本轮实际运行（UTC 日期：2026-04-29）。

| 实验编号 | example 名称 | 实验目标 | 拓扑规模 | OSPF | QoS 数据面 | failure/reroute | 运行命令 | 结果 | 可支持的论文结论 | 不能外推的结论 |
|---|---|---|---|---|---|---|---|---|---|---|
| E1 | `rsvp-path-resv-minimal-example` | 最小 Path/Resv 建立闭环 | 3 节点线性 | 否 | 否 | 否 | `./ns3 run rsvp-path-resv-minimal-example` | PASS | 简化 RSVP 基本建链可工作 | 不能证明 OSPF、多跳性能、标准一致性 |
| E2 | `rsvp-path-tear-example` | 验证 PathTear 主动释放 | 3 节点线性 | 否 | 否 | 否 | `./ns3 run rsvp-path-tear-example` | PASS | 主动 teardown 可清理状态与预留 | 不能证明 timeout 清理、多跳大规模行为 |
| E3 | `rsvp-soft-state-timeout-example` | 验证 timeout 被动清理 | 3 节点线性 | 否 | 否 | 否 | `./ns3 run rsvp-soft-state-timeout-example` | PASS | soft-state 过期机制有效 | 不能证明 PathTear 主动释放优先级与动态路由场景 |
| E4 | `rsvp-admission-accept-example` | 容量充足时 admission accept | 3 节点线性 | 否 | 否 | 否 | `./ns3 run rsvp-admission-accept-example` | PASS | admission 接受路径与带宽记账有效 | 不能证明复杂多瓶颈公平性 |
| E5 | `rsvp-admission-reject-example` | 容量不足时 admission reject | 3 节点线性 | 否 | 否 | 否 | `./ns3 run rsvp-admission-reject-example` | PASS | admission reject 不会错误占用资源 | 不能外推为完整 RSVP 错误信令实现 |
| E6 | `rsvp-qos-protected-flow-example` | protected flow 限速接近 reserved | 3 节点 + 单 forwarder | 否 | 是（应用层） | 否 | `./ns3 run rsvp-qos-protected-flow-example` | PASS（含 WARN） | 应用层原型可对 protected 流做限速保护 | 不能证明 QueueDisc 层真实 QoS |
| E7 | `rsvp-qos-best-effort-competition-example` | protected 与 best-effort 竞争 | 3 节点 + 单 forwarder | 否 | 是（应用层） | 否 | `./ns3 run rsvp-qos-best-effort-competition-example` | PASS | protected 受控且 best-effort 仍有服务 | 不能证明多跳 OSPF 数据面与设备级调度 |
| E8 | `rsvp-ospf-control-plane-example` | RSVP over OSPF 控制面闭环 | 小拓扑（4x3） | 是 | 否 | 否 | `./ns3 run rsvp-ospf-control-plane-example` | PASS | Path/Resv/PathTear 可沿 OSPF 结果闭环 | 不能证明 QoS 吞吐或压力性能 |
| E9 | `rsvp-ospf-hop-by-hop-forwarding-example` | OSPF 场景下 protected hop-by-hop 转发 | 4 节点线性 | 是 | 是（应用层） | 否 | `./ns3 run rsvp-ospf-hop-by-hop-forwarding-example` | PASS | protected 可按 next-hop 逐跳转发到接收端 | 不能证明 best-effort 完整 hop-by-hop |
| E10 | `rsvp-ground300-control-smoke-example` | 300 节点控制面 smoke 闭环 | 20x15=300 | 是 | 否 | 否 | `./ns3 run rsvp-ground300-control-smoke-example` | PASS | ground300 控制面可运行并完成清理 | 不能外推为性能上限 |
| E11 | `rsvp-ground300-bounded-stress-example` | 300 节点 bounded stress 状态稳定性 | 20x15=300 | 是 | 是（应用层） | 否 | `./ns3 run rsvp-ground300-bounded-stress-example` | PASS（含 WARN） | 受控 stress 下状态创建/释放可完成 | 不能外推为吞吐达标或大规模性能评测 |
| E12 | `rsvp-ospf-failure-reroute-example` | 链路故障后 OSPF 重路由 + RSVP 重新预留 | 5 节点主备路径 | 是 | 是（应用层） | 是 | `./ns3 run rsvp-ospf-failure-reroute-example` | PASS | 路径切换后可重新预留并恢复 protected 接收 | 不能外推为完整 OSPF 邻接状态机/完整 RSVP 自动迁移 |

## 3. 单项实验结果

### 3.1 rsvp-path-resv-minimal-example

#### 实验目的
验证最小单会话场景下 `Path/Resv` 建立闭环。

#### 拓扑与参数
- 拓扑：`sender -> router -> receiver`
- 关键参数（默认）：`reservedKbps=200`、`stopTime=6`
- 命令：`./ns3 run rsvp-path-resv-minimal-example`

#### 关键输出
- `Reservation established: PASS`
- `Final result: PASS`

#### 实验结论
可支持“简化 RSVP 基础 Path/Resv 建立机制可运行”的结论。

#### 边界说明
不证明 OSPF 集成、多跳 QoS、大规模性能或 RFC 2205 完整一致性。

### 3.2 rsvp-path-tear-example

#### 实验目的
验证 `PathTear` 主动释放是否生效。

#### 拓扑与参数
- 拓扑：`sender -> router -> receiver`
- 关键参数（默认）：`reservedKbps=200`、`tearTime`（示例内设定）
- 命令：`./ns3 run rsvp-path-tear-example`

#### 关键输出
- `Sender reservation released: PASS`
- `Final result: PASS`

#### 实验结论
可支持“主动 teardown 能清理 reservation 与状态”的结论。

#### 边界说明
不证明 timeout 清理路径，也不证明动态重路由场景下自动迁移。

### 3.3 rsvp-soft-state-timeout-example

#### 实验目的
验证关闭 refresh 后，soft-state timeout 被动清理流程。

#### 拓扑与参数
- 拓扑：`sender -> router -> receiver`
- 关键参数：refresh 停止时刻、timeout 检查窗口
- 命令：`./ns3 run rsvp-soft-state-timeout-example`

#### 关键输出
- `Sender reservation released: PASS`
- `Final result: PASS`

#### 实验结论
可支持“soft-state timeout 能完成状态与预留清理”的结论。

#### 边界说明
不证明主动 teardown 行为，也不证明复杂并发场景下的时序最优性。

### 3.4 rsvp-admission-accept-example

#### 实验目的
验证容量充足时 admission accept。

#### 拓扑与参数
- 拓扑：`sender -> router -> receiver`
- 默认参数：`requested=200 Kbps`、`capacity=300 Kbps`
- 命令：`./ns3 run rsvp-admission-accept-example`

#### 关键输出
- `Reservation established: PASS`
- `Reserved bandwidth matches request: PASS`
- `Final result: PASS`

#### 实验结论
可支持“admission 通过时，预留建立与带宽记账正确”的结论。

#### 边界说明
不证明复杂多会话公平性或跨路径资源竞争规律。

### 3.5 rsvp-admission-reject-example

#### 实验目的
验证容量不足时 admission reject 与资源不占用。

#### 拓扑与参数
- 拓扑：`sender -> router -> receiver`
- 默认参数：`requested=300 Kbps`、`capacity=150 Kbps`
- 命令：`./ns3 run rsvp-admission-reject-example`

#### 关键输出
- `Reserved capacity remains 0: PASS`
- `Final result: PASS`

#### 实验结论
可支持“reject 情况下不会错误占用预留资源”的结论。

#### 边界说明
不应外推为完整 RFC 错误对象/错误消息状态机已实现。

### 3.6 rsvp-qos-protected-flow-example

#### 实验目的
验证应用层 `RsvpQosForwarder` 下 protected flow 的限速保护。

#### 拓扑与参数
- 拓扑：`sender -> router(RsvpQosForwarder) -> receiver`
- 默认参数：`reserved=200 Kbps`、`offered=400 Kbps`、`forwarderRate=1000 Kbps`
- 命令：`./ns3 run rsvp-qos-protected-flow-example`

#### 关键输出
- `Protected throughput (4s-7s): 200 Kbps`
- `Reservation established during run: WARN`
- `Final result: PASS`

#### 实验结论
可支持“应用层 forwarder 原型可将 protected 吞吐限制在接近 reserved 的范围”。

#### 边界说明
- 该实验包含 `WARN`（预留建立观测项时序告警），但最终判定 `PASS`；
- 不可写成 QueueDisc/TrafficControl 层真实 QoS 结论。

### 3.7 rsvp-qos-best-effort-competition-example

#### 实验目的
验证 protected 与 best-effort 竞争时的可服务性。

#### 拓扑与参数
- 拓扑：`sender -> router(RsvpQosForwarder) -> receiver`
- 默认参数：`protectedOffered=400 Kbps`、`bestEffortOffered=1800 Kbps`、`reserved=200 Kbps`
- 命令：`./ns3 run rsvp-qos-best-effort-competition-example`

#### 关键输出
- `Protected throughput (4s-7s): 200 Kbps`
- `Best-effort throughput (4s-7s): 800 Kbps`
- `Final result: PASS`

#### 实验结论
可支持“protected 仍受预留保护，best-effort 在原型模型中仍有服务”。

#### 边界说明
不证明真实设备队列调度公平性或多跳 OSPF 数据面行为。

### 3.8 rsvp-ospf-control-plane-example

#### 实验目的
验证 RSVP 控制面沿 OSPF 路由闭环。

#### 拓扑与参数
- 拓扑：小规模 `4x3` 网格（聚焦入口调用）
- 命令：`./ns3 run rsvp-ospf-control-plane-example`

#### 关键输出
- `PASS: OSPF route provider found path from sender to receiver`
- `PASS: RSVP PATH reached receiver through OSPF-selected next hops`
- `PASS: RSVP RESV returned to sender through PathState.previousHop`
- `PASS: PathTear released all path RSVP states`
- `Final result: PASS`

#### 实验结论
可支持“RSVP 控制消息可消费 OSPF next-hop 并完成多跳建链与清理”。

#### 边界说明
不证明数据面吞吐达标、压力稳定性或故障恢复自动化。

### 3.9 rsvp-ospf-hop-by-hop-forwarding-example

#### 实验目的
验证 OSPF 路径上的 protected hop-by-hop 转发（应用层模型）。

#### 拓扑与参数
- 拓扑：线性 4 节点 `sender -> r1 -> r2 -> receiver`
- 命令：`./ns3 run rsvp-ospf-hop-by-hop-forwarding-example`

#### 关键输出
- `Protected throughput after reservation: 207.077 Kbps`
- `Best-effort throughput after reservation: 0.000 Kbps`
- `PASS: protected packets traversed hop-by-hop forwarders`
- `PASS: receiver protected sink received packets`
- `Final result: PASS`

#### 实验结论
可支持“protected 会话可按 OSPF next-hop 在 forwarder 间逐跳传递并被接收”。

#### 边界说明
不应写成 best-effort 完整 hop-by-hop 已实现。

### 3.10 rsvp-ground300-control-smoke-example

#### 实验目的
验证 `20x15=300` 节点控制面 smoke 闭环可运行。

#### 拓扑与参数
- 拓扑：ground300（20x15）
- 命令：`./ns3 run rsvp-ground300-control-smoke-example`

#### 关键输出
- `Reservation established in smoke window: PASS`
- `Sender reservation released after PathTear: PASS`
- `Residual RSVP state on transit routers: PASS (count=0)`
- `Final result: PASS`

#### 实验结论
可支持“在 300 节点规模下控制面闭环可运行并可清理残留状态”。

#### 边界说明
属于 smoke 可运行性验证，不是性能上限评估。

### 3.11 rsvp-ground300-bounded-stress-example

#### 实验目的
验证受控参数下 bounded stress 的状态稳定性。

#### 拓扑与参数
- 拓扑：ground300（20x15）
- 模式：`stress (bounded)`，默认 `numDataSessions=3`、`perSessionReserved=100`、`offered=120`（保持 `offered > reserved`）
- 命令：`./ns3 run rsvp-ground300-bounded-stress-example`

#### 关键输出
- `WARN: simStop is too early, auto-extend to ... for bounded stress timeline`
- `Route found: 3/3`
- `Reservation established: 3/3`
- `PASS: receiver protected sink received concurrent protected packets`
- `PASS: concurrent multi-session teardown cleaned forwarder state`
- `WARN: aggregate protected throughput matches reserved/forwarder limit`
- `WARN: fullGround300 concurrent multi-session data-plane stress state-stability passed`
- `Final result: PASS`

#### 实验结论
可支持“bounded stress 下路由可达、预留建立、protected packet 到达、状态清理可完成”的结论，最终判定为 `PASS`。

#### 边界说明
- 含吞吐相关 `WARN`，结论应限定为状态稳定性；
- 不能写成吞吐达标或大规模性能上限结论。

### 3.12 rsvp-ospf-failure-reroute-example

#### 实验目的
验证链路故障后 OSPF 重路由与 RSVP 重新预留闭环。

#### 拓扑与参数
- 拓扑：5 节点主备路径
  - 主路径：`0 -> 1 -> 2 -> 4`
  - 备路径：`0 -> 1 -> 3 -> 2 -> 4`
- 关键参数（默认）：`reservedKbps=200`、`failTime=20`、`reestablishDelay=2`
- 命令：`./ns3 run rsvp-ospf-failure-reroute-example`

#### 关键输出
- `Initial OSPF path: 0 -> 1 -> 2 -> 4`
- `Rerouted OSPF path: 0 -> 1 -> 3 -> 2 -> 4`
- `Path changed: PASS`
- `Initial RSVP reservation: PASS`
- `Old reservation cleanup: PASS`
- `New RSVP reservation: PASS`
- `Protected traffic after reroute: PASS`
- `Final result: PASS`

#### 实验结论
可支持“故障后路径切换 + 显式 teardown/re-establish 流程下，RSVP 可在新路径重建预留并恢复 protected 接收”。

#### 边界说明
- 当前实现使用显式 `PathTear + delayed SendPath`，不是完整 RSVP daemon 自动订阅 OSPF 路由变化；
- 不证明零丢包与完整标准故障恢复状态机。

## 4. 建议论文中引用方式

| 论文小节 | 推荐引用 example | 支持的论点 |
|---|---|---|
| 简化 RSVP 控制面设计 | `rsvp-path-resv-minimal-example` | 基础 Path/Resv 建链成立 |
| 资源释放机制 | `rsvp-path-tear-example` | 主动 tear 可清理状态与预留 |
| soft-state 机制 | `rsvp-soft-state-timeout-example` | refresh 中断后 timeout 清理有效 |
| admission control | `rsvp-admission-accept-example` + `rsvp-admission-reject-example` | 可接受/拒绝且资源记账不越界 |
| 应用层 QoS 原型 | `rsvp-qos-protected-flow-example` + `rsvp-qos-best-effort-competition-example` | protected 限速与 best-effort 共存现象 |
| RSVP over OSPF 路由适配 | `rsvp-ospf-control-plane-example` | 控制面可沿 OSPF next-hop 传播 |
| hop-by-hop protected forwarding | `rsvp-ospf-hop-by-hop-forwarding-example` | protected 可逐跳到达 receiver |
| ground300 smoke | `rsvp-ground300-control-smoke-example` | 300 节点控制面闭环可运行 |
| bounded stress | `rsvp-ground300-bounded-stress-example` | 受控压力下状态稳定性可验证 |
| 链路故障重路由与重新预留 | `rsvp-ospf-failure-reroute-example` | 路径切换后可重新预留并恢复接收 |

## 5. 结论边界

为避免论文结论外推，建议在结果章节显式保留以下限制：

1. 当前 RSVP 是简化原型，不是完整 RFC 2205 协议栈；
2. 当前 QoS 是应用层转发/限速原型，不是 QueueDisc/TrafficControl/NetDevice 层真实实现；
3. failure reroute example 使用显式 `PathTear + delayed SendPath` 重新建立，不是完整 RSVP daemon 自动订阅 OSPF 路由事件；
4. ground300 smoke 只证明功能闭环可运行；
5. bounded stress 只证明受控参数下状态创建、刷新和释放稳定；
6. UDP protected flow 在故障窗口或限速窗口出现少量丢包是允许的，不应写成零丢包保证。

## 6. 后续工作建议

后续可推进但不属于当前阶段必须完成的方向：

- 完善 best-effort hop-by-hop 数据面；
- 增强 RSVP 对 OSPF route change 的自动感知与会话迁移；
- 完善 failure recovery 协议流程（在不破坏当前可复现性的前提下逐步扩展）；
- 推进 QueueDisc / TrafficControl 层的真实 QoS 实现；
- 开展更系统的性能评估（吞吐、时延、丢包、fairness）；
- 逐步扩展 RFC 2205 对象语义覆盖范围。

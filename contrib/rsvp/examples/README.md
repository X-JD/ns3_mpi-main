# RSVP Examples（ns-3.40）

## 1. 重构目标与边界

本目录按“一个 example 只验证一个功能点”的原则组织，优先保证：

- 实验验证可解释；
- 论文写作可直接引用；
- 输出结论边界清晰，不外推到未验证能力；
- OSPF 辅助 MR-RSVP 的路径生成、控制面安装、数据面转发、cleanup 与显式 reinstall 口径一致。

总体边界保持不变：

- 不修改 RSVP core model 的 Path / Resv / Tear 基础语义；
- 不修改普通 OSPF 路由表、OSPF LSDB 或普通 IP 转发行为；
- QoS / MR 数据面仍为应用层 `RsvpQosForwarder` 原型，不等价于 QueueDisc / TrafficControl / NetDevice 层真实 QoS；
- OSPF 辅助 MR-RSVP 不等同于 OSPF-TE、CSPF、ERO、MPLS LSP 或 RSVP-TE。

## 2. 推荐 example 总览

下表为当前推荐入口。除 legacy 兼容入口外，均应作为独立仿真程序理解，不应通过 runtime wrapper 委托其他 example 执行。

| 文件名 | 验证目标 | OSPF | QoS / MR forwarder | Failure / reinstall | 论文实验入口 | 推荐命令 |
|---|---|---|---|---|---|---|
| `rsvp-path-resv-minimal-example.cc` | 基础 Path/Resv 建立闭环 | 否 | 否 | 否 | 是（基础） | `./ns3 run rsvp-path-resv-minimal-example` |
| `rsvp-soft-state-timeout-example.cc` | soft-state refresh/timeout 清理 | 否 | 否 | timeout | 是（基础） | `./ns3 run rsvp-soft-state-timeout-example` |
| `rsvp-admission-accept-example.cc` | admission accept（容量足够） | 否 | 否 | 否 | 是（基础） | `./ns3 run rsvp-admission-accept-example` |
| `rsvp-admission-reject-example.cc` | admission reject（容量不足） | 否 | 否 | 否 | 是（基础） | `./ns3 run rsvp-admission-reject-example` |
| `rsvp-path-tear-example.cc` | PathTear 后状态/资源释放 | 否 | 否 | tear | 是（基础） | `./ns3 run rsvp-path-tear-example` |
| `rsvp-ospf-control-plane-example.cc` | RSVP 使用 OSPF route provider 建立控制面路径 | 是 | 否 | 否 | 是（控制面） | `./ns3 run rsvp-ospf-control-plane-example` |
| `rsvp-ospf-hop-by-hop-forwarding-example.cc` | OSPF 路径上的 RSVP protected hop-by-hop 转发 | 是 | 是 | 否 | 是（数据面机制） | `./ns3 run rsvp-ospf-hop-by-hop-forwarding-example` |
| `rsvp-ground-300-nodes-area-protected.cc` | Ground300 OSPF protected 数据面绑定验证 | 是 | 是 | 否 | 是（OSPF protected data-plane 辅助） | `./ns3 run rsvp-ground-300-nodes-area-protected` |
| `rsvp-qos-no-rsvp-baseline-example.cc` | QoS no-RSVP baseline：拥塞下 protected-like 与 best-effort 对照 | 否 | 是 | 否 | 是（QoS 对照） | `./ns3 run rsvp-qos-no-rsvp-baseline-example` |
| `rsvp-qos-best-effort-competition-example.cc` | QoS RSVP-enabled：protected vs best-effort 优先服务对比 | 否 | 是 | 否 | 是（QoS 主实验） | `./ns3 run rsvp-qos-best-effort-competition-example` |
| `rsvp-ospf-failure-reroute-example.cc` | failure 场景：链路故障后路径变化与显式 re-reservation | 是 | 是 | 是 | 是（failure 辅助） | `./ns3 run rsvp-ospf-failure-reroute-example` |
| `rsvp-ground300-bounded-stress-example.cc` | Ground300 bounded stress：大规模有界压力状态稳定性 | 是 | 是 | 否 | 是（stress） | `./ns3 run rsvp-ground300-bounded-stress-example` |
| `rsvp-mr-ecmp-redundant-example.cc` | MR-RSVP v1：基于 OSPF ECMP 的多路径冗余 | 是 | 是 | 可注入单路径丢包 | 是（MR-RSVP v1） | `./ns3 run rsvp-mr-ecmp-redundant-example` |
| `rsvp-ospf-mr-redundant-forwarding-example.cc` | OSPF MR path table + installer + MR 数据面机制拆分验证 | 是 | 是 | 否 | 是（OSPF-assisted MR-RSVP） | `./ns3 run rsvp-ospf-mr-redundant-forwarding-example` |
| `rsvp-ospf-mr-control-plane-install-example.cc` | base Resv established 后 `RsvpApp` 自动安装 MR paths | 是 | 是 | 否 | 是（控制面自动安装） | `./ns3 run rsvp-ospf-mr-control-plane-install-example` |
| `rsvp-ospf-mr-control-plane-teardown-example.cc` | PathTear / ResvTear / timeout 后清理 MR pathId 与 child session 状态 | 是 | 是 | tear / timeout | 是（生命周期 cleanup） | `./ns3 run rsvp-ospf-mr-control-plane-teardown-example` |
| `rsvp-ospf-mr-control-plane-reinstall-example.cc` | 显式 `ReinstallMrPathsForSession(...)` 重算与重装 | 是 | 是 | explicit reinstall | 是（生命周期 reinstall） | `./ns3 run rsvp-ospf-mr-control-plane-reinstall-example` |
| `rsvp-ospf-ground300-mr-redundant-forwarding-example.cc` | Ground300 规模下 OSPF-assisted MR-RSVP 迁移与三路径冗余验证 | 是 | 是 | 可降级 / strict | 是（Ground300 MR） | 见第 8 节 |

补充入口：

- `rsvp-qos-protected-flow-example.cc`：单 protected flow 的 RSVP-enabled QoS 微观验证。
- `rsvp-ground300-control-smoke-example.cc`：Ground300 控制面 smoke 辅助验证。
- `rsvp-ospf-ground300-mr-redundant-example.cc`：历史/legacy 的 Ground300 MR 数据面验证入口。它以手工 pathId 注册为主，不代表当前 OSPF-assisted MR path table + 控制面自动安装主线。论文主线优先使用 `rsvp-ospf-ground300-mr-redundant-forwarding-example.cc`。

## 3. OSPF 辅助 MR-RSVP 当前主线

当前 OSPF 辅助 MR-RSVP 主线为：

```text
OSPF provider 生成 MR path table
-> pathId=1 使用 OSPF 主路径逐跳追踪
-> pathId=2/pathId=3 使用边屏蔽 SPF 生成备选路径
-> RsvpApp 在 sender 收到 base Resv 并确认 reservation established 后自动安装 MR paths
-> RsvpTaggedUdpClient 绑定 RsvpApp 后按 installedPathIds 自动复制
-> RsvpMrUdpReceiver 基于 mrGroupId + mrSequence 去重
-> teardown / timeout 清理 MR 状态
-> ReinstallMrPathsForSession 支持显式重算与重装
```

配套文档：

- `contrib/rsvp/doc/rsvp-ospf-mr-experiment-matrix.md`：实验矩阵与运行入口。
- `contrib/rsvp/doc/rsvp-ospf-mr-final-results-table.md`：最终实验结果表。
- `contrib/rsvp/doc/rsvp-ospf-mr-figures.md`：系统架构、边屏蔽 SPF、自动安装和 cleanup/reinstall 图示。
- `contrib/rsvp/doc/rsvp-ospf-mr-report-chapter-zh.md`：机制设计与实验验证章节草稿。
- `contrib/rsvp/examples/run-rsvp-ospf-mr-experiments.sh`：一键回归脚本。

## 4. OSPF MR path table 与边屏蔽 SPF 口径

`OspfRsvpRouteProvider` 为 MR-RSVP 导出 MR 专用路径表。该表不是普通 IP 路由表，不会影响普通 IP 转发。

路径生成口径：

- `pathId=1`：来自 OSPF 普通主路径逐跳追踪。
- `pathId=2/pathId=3`：基于 OSPF provider 构建的本地逻辑拓扑，使用边屏蔽 SPF 计算。
- 边使用 `EdgeKey(minNodeId,maxNodeId)` 表示无向物理链路。
- PointToPoint 链路中的 `u->v` 与 `v->u` 映射为同一个 `EdgeKey`，因此屏蔽一条边等价于逻辑双向屏蔽该物理链路。
- 新路径的完整边序列不能与已有路径完全相同。
- 算法允许共享节点，例如汇聚节点、区域边界节点和接收端前一跳节点。
- 算法目标是优先减少链路重叠，而不是保证严格 edge-disjoint 或 node-disjoint。
- 边屏蔽和边恢复只发生在本地逻辑拓扑计算中，不删除真实链路，不修改 OSPF LSDB，也不修改普通 OSPF 路由表。

## 5. 控制面自动安装口径

`RsvpApp` 已支持在 sender 侧收到 base Resv 并确认 base reservation established 后自动触发 MR path install：

```text
sender receives base Resv
-> HasEstablishedReservation(baseSessionId) == true
-> BuildMrPaths(srcNodeId,dstNodeId,requestedPathCount)
-> InstallMrPathTableToForwarders(...)
-> cache installedPathIds by (baseSessionId,mrGroupId)
-> RsvpTaggedUdpClient reads installedPathIds through SetRsvpApp(...)
```

关键验证入口：

```bash
./ns3 run rsvp-ospf-mr-control-plane-install-example
```

关键 PASS 条件：

- sender 收到 Resv；
- `HasEstablishedReservation(baseSessionId)=true`；
- MR auto-install 被触发；
- `GetMrEstablishedPathIds(baseSessionId,mrGroupId)` 返回非空；
- client 绑定 `RsvpApp` 后按真实 installed pathIds 发送副本；
- receiver 收到副本；
- 多路径时发生重复副本抑制。

## 6. teardown / timeout cleanup 口径

MR 自动安装后，会产生以下状态：

- `RsvpApp` 中的 `(baseSessionId,mrGroupId) -> installedPathIds`；
- `RsvpQosForwarder` 中的 `mrGroupId/pathId -> nextHopAddress`；
- `RsvpQosForwarder` 中的 `childSessionId` protected session；
- `RsvpQosForwarder` 中的 `childSessionId -> receiverAddress`。

当前清理机制通过 `CleanupMrPathsForSession(baseSessionId,mrGroupId)` 实现，触发点包括：

- base PathTear；
- base ResvTear；
- base session soft-state timeout；
- 同一 `(baseSessionId,mrGroupId)` 重复 install / reinstall 前。

关键验证入口：

```bash
./ns3 run rsvp-ospf-mr-control-plane-teardown-example
```

关键 PASS 输出包括：

```text
installedPathIds(before tear): 1,2,3
installedPathIds(after tear): <empty>
forwarder MR path residual: false
forwarder child protected residual: false
forwarder child receiver residual: false
PASS
```

## 7. explicit reinstall / recompute 口径

当前支持显式调用：

```text
ReinstallMrPathsForSession(baseSessionId, mrGroupId)
```

其语义是：

```text
base reservation must already be established
-> cleanup old MR state
-> BuildMrPaths(...)
-> InstallMrPathTableToForwarders(...)
-> update installedPathIds
-> client uses new installedPathIds
```

关键验证入口：

```bash
./ns3 run rsvp-ospf-mr-control-plane-reinstall-example
```

关键 PASS 输出包括：

```text
first installedPathIds: 1,2,3
reinstall call success: true
second installedPathIds: 1,2
old pathId=3 state residual: false
replica tx = original tx * 2
PASS
```

注意：当前 reinstall 是显式 API 触发，不是自动监听任意 OSPF LSDB 或拓扑变化后的自动故障恢复。

## 8. Ground300 OSPF 辅助 MR-RSVP 口径

Ground300 example 支持两种推荐模式。

### 8.1 稀疏拓扑迁移验证

```bash
./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example \
  --horizontalRows=1 \
  --requestedPathCount=3 \
  --strictPathCount=false \
  --minInstalledPaths=1"
```

该模式贴近 `scratch/ospf-ground-300-nodes-area-test.cc` 的稀疏拓扑思想：只第一行有水平环，所有列有垂直环。该模式定位为 300 节点迁移验证，不要求三路径全部可用。当前结果中，边屏蔽 SPF 可降级安装 2 条路径，典型指标为：

- `installedPathCount=2`；
- `originalTx=750`；
- `replicaTx=1500`；
- `uniqueRx=750`；
- `duplicateRx=750`；
- `PDR=1.000000`；
- `replica overhead=2.000000`；
- `duplicate suppression ratio=0.500000`；
- `data-plane replica loss ratio=0.000000`。

### 8.2 三路径冗余验证

```bash
./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example \
  --horizontalRows=15 \
  --requestedPathCount=3 \
  --strictPathCount=true \
  --minInstalledPaths=3"
```

该模式增强拓扑连通性，使每一行都有水平环。它用于验证 300 节点规模下的三路径 MR 冗余转发。典型 PASS 指标为：

- `BuildMrPaths 完整成功: 真`；
- `可用连续路径数: 3`；
- `installedPathCount=3`；
- `originalTx=750`；
- `replicaTx=2250`；
- `uniqueRx=750`；
- `duplicateRx=1500`；
- `PDR=1.000000`；
- `replica overhead=3.000000`；
- `duplicate suppression ratio=0.666667`；
- `data-plane replica loss ratio=0.000000`。

### 8.3 synthetic path padding（可选补丁，默认关闭）

```bash
./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example \
  --horizontalRows=1 \
  --requestedPathCount=3 \
  --strictPathCount=true \
  --minInstalledPaths=3 \
  --padMissingMrPathsWithPrimary=true"
```

该模式会在真实备选路径不足时，用 `pathId=1` 的每跳 `MrPathEntry` 复制填充缺失 `pathId`。
输出会明确区分：

- `realDistinctPathCount`：真实可区分路径数量；
- `syntheticPathCount`：由主路径复制得到的 synthetic path 数量；
- `pathId=K synthetic duplicate of pathId=1` 日志；
- 警告文案：这是伪多路径填充，不代表真实链路级冗余。

边界说明：

- 该能力仅用于固定 `pathId` 管线验证；
- 不证明真实多路径；
- 不证明链路不相交；
- 不证明故障容忍；
- 不应作为 strict 三路径冗余实验结论。

## 9. 一键运行脚本

推荐使用：

```bash
bash contrib/rsvp/examples/run-rsvp-ospf-mr-experiments.sh
```

脚本依次运行：

```bash
CCACHE_DISABLE=1 ./ns3 build
./test.py -n -s rsvp
./ns3 run rsvp-ospf-mr-redundant-forwarding-example
./ns3 run rsvp-ospf-mr-control-plane-install-example
./ns3 run rsvp-ospf-mr-control-plane-teardown-example
./ns3 run rsvp-ospf-mr-control-plane-reinstall-example
./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example --horizontalRows=1 --requestedPathCount=3 --strictPathCount=false --minInstalledPaths=1"
./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example --horizontalRows=15 --requestedPathCount=3 --strictPathCount=true --minInstalledPaths=3"
./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example --horizontalRows=1 --requestedPathCount=3 --strictPathCount=true --minInstalledPaths=3 --padMissingMrPathsWithPrimary=true"
```

脚本只做回归和论文实验复现，不改变任何仿真逻辑。

## 10. MR-RSVP-ECMP v1 口径

`rsvp-mr-ecmp-redundant-example.cc` 验证的是 MR-RSVP 第一版，路径来源为 OSPF ECMP，数据面采用发送端复制和接收端去重。

该 example 能证明：

- OSPF ECMP 可作为 MR-RSVP v1 的多路径来源；
- 同一业务流可按已建立 MR 子路径复制发送；
- 接收端可基于 `groupId + mrSequence` 去重并只交付一份；
- 在路径禁用语义和数据面丢包语义下，可区分“路径数变化”和“路径存在但副本丢失”。

该 example 不证明：

- OSPF-TE / CSPF / KSP / ERO / MPLS LSP；
- 链路或节点 disjoint 性；
- 严格端到端零丢包或硬实时 SLA；
- QueueDisc / TrafficControl / NetDevice 层真实 QoS。

## 11. QoS 结论边界

对于 QoS 相关 example（`rsvp-qos-*` 与 hop-by-hop/failure/stress 中的 forwarder 数据）：

可使用表述：

- `protected flow receives preferential service`；
- `closer to reserved service under congestion`。

不应使用表述：

- `guaranteed zero loss`；
- `strict throughput guarantee`。

原因是 UDP、队列长度、token bucket 与 offered load > reserved bandwidth 时仍可能出现丢包。

## 12. RSVP wire format compliance boundary

当前 `contrib/rsvp/model/rsvp-header` 采用 RFC2205-like minimal wire format：

- 已对齐：8-byte Common Header、object TLV 头、RFC message type 编码、RFC-style ERROR_SPEC、unknown class 高位规则（00/10/11）。
- 非完整 RFC：FLOWSPEC/SENDER_TSPEC 仍是简化 body；未实现完整 INTEGRITY、POLICY_DATA、ADSPEC、SCOPE、RESV_CONFIRM、multicast merging 或 blockade state。
- RFC SESSION object 始终使用 `DestAddress/ProtocolId/DstPort` 语义。
- 模块 internal `sessionId` 默认通过 ns-3 私有 object `Class=193, C-Type=1` 携带，不是 RFC2205 标准 object。
- PathErr/ResvErr 当前支持最小 send/receive 处理；PathErr receive 仅记录 ERROR_SPEC，不改变 PathState/ResvState，不触发 teardown。

## 13. 当前能力边界

当前可以安全表述：

- 已实现 OSPF provider 到 MR-RSVP 的路径服务接口；
- 已实现 MR path table；
- 已实现基于边屏蔽 SPF 的备选路径选择；
- 已实现 Resv established 后的 MR path 自动安装；
- 已实现 MR 数据面 pathId 严格逐跳转发；
- 已实现接收端重复副本抑制；
- 已实现 teardown / timeout cleanup；
- 已实现显式 reinstall / recompute；
- 已在小拓扑和 Ground300 场景中通过验证。

当前不能安全表述：

- 不等同于 OSPF-TE；
- 不等同于 CSPF；
- 不实现 ERO；
- 不实现 MPLS LSP；
- 不保证严格 edge-disjoint；
- 不保证严格 node-disjoint；
- 不自动监听任意拓扑变化；
- 不提供自动故障恢复；
- 不修改普通 OSPF 路由表；
- 不修改 OSPF LSDB；
- 不改变普通 IP 转发；
- `RsvpQosForwarder` 仍是应用层原型，不等价于真实 QueueDisc / TrafficControl / NetDevice 数据面。

## 14. legacy 兼容入口

以下文件保留用于历史对照，但通常混合多个目标，不建议直接作为论文主实验入口：

- `rsvp-minimal-example.cc`
- `rsvp-qos-congestion-example.cc`
- `rsvp-ospf-ground-control-example.cc`
- `rsvp-ospf-hop-by-hop-qos-example.cc`
- `rsvp-ospf-ground300-mr-redundant-example.cc`

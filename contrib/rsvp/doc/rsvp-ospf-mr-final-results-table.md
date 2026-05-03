# OSPF 辅助 MR-RSVP 最终实验结果表

## 1. 文档定位

配套文档：

- `contrib/rsvp/doc/rsvp-ospf-mr-experiment-matrix.md`：实验矩阵与推荐命令。
- `contrib/rsvp/doc/rsvp-ospf-mr-figures.md`：机制图示。
- `contrib/rsvp/doc/rsvp-ospf-mr-report-chapter-zh.md`：报告章节草稿。


本文档汇总当前 `contrib/rsvp` 中 OSPF 辅助 MR-RSVP 原型的最终实验结果。其目的不是替代每个 example 的详细输出，而是为论文或报告的“实验结果分析”部分提供一张可直接引用的结果表，并明确每个实验能支持的结论与不能外推的边界。

当前 OSPF 辅助 MR-RSVP 原型已经覆盖以下机制：

```text
OSPF provider 生成 MR path table
-> pathId=1 使用 OSPF 主路径逐跳追踪
-> pathId=2/pathId=3 使用边屏蔽 SPF 生成备选路径
-> RsvpApp 在 sender 收到 base Resv 并确认 reservation established 后自动安装 MR paths
-> RsvpTaggedUdpClient 绑定 RsvpApp 后按 installedPathIds 自动复制
-> RsvpMrUdpReceiver 基于 mrGroupId + mrSequence 去重
-> teardown / timeout 清理 MR 状态
-> ReinstallMrPathsForSession 支持显式重算与重装
-> 可选 synthetic padding 用主路径填充缺失 pathId（默认关闭，仅用于固定 pathId 管线验证）
```

## 2. 指标定义

本文档使用以下指标：

| 指标 | 含义 |
|---|---|
| `installedPathCount` | 成功安装到 MR 数据面的 pathId 数量 |
| `realDistinctPathCount` | 真实可区分路径数量，不包含由主路径复制得到的 synthetic path |
| `syntheticPathCount` | 由 `pathId=1` 主路径复制填充得到的 synthetic path 数量 |
| `originalTx` | 发送端复制前的原始业务包数量 |
| `replicaTx` | 发送端实际发送的 MR 副本总数 |
| `totalReplicaRx` | 接收端收到的全部 MR 副本数 |
| `uniqueRx` | 接收端去重后实际投递的唯一原始包数 |
| `duplicateRx` | 接收端识别并抑制的重复副本数量 |
| `PDR` | `uniqueRx / originalTx` |
| `replica overhead` | `replicaTx / originalTx` |
| `duplicate suppression ratio` | `duplicateRx / totalReplicaRx` |
| `data-plane replica loss ratio` | `(replicaTx - totalReplicaRx) / replicaTx` |

说明：

- 对于 `teardown cleanup` 类实验，核心验证目标是状态清理，而不是数据面吞吐，因此流量指标记为 `N/A`。
- 对于 `explicit reinstall` 类实验，当前 example 输出了 `originalTx`、`replicaTx`、`uniqueRx`，但没有输出 `totalReplicaRx` 与 `duplicateRx`，因此缺失项记为 `N/A`。
- `N/A` 不代表失败，而表示该实验不是以该指标作为主要判定项。
- synthetic padding 实验的 `installedPathCount` 可以达到请求路径数，但其中部分 pathId 可能是主路径复制结果，因此应同时报告 `realDistinctPathCount` 与 `syntheticPathCount`。

## 3. 最终实验结果总表

| 编号 | 实验 | 推荐命令 | installedPathCount | realDistinctPathCount | syntheticPathCount | originalTx | replicaTx | totalReplicaRx | uniqueRx | duplicateRx | PDR | replica overhead | duplicate suppression ratio | data-plane replica loss ratio | 结果 |
|---|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| MR-E1 | 机制拆分验证 | `./ns3 run rsvp-ospf-mr-redundant-forwarding-example` | 3 | 3 | 0 | 750 | 2250 | 2250 | 750 | 1500 | 1.000000 | 3.000000 | 0.666667 | 0.000000 | PASS |
| MR-E2 | 控制面自动安装 | `./ns3 run rsvp-ospf-mr-control-plane-install-example` | 3 | 3 | 0 | 625 | 1875 | N/A | 267 | 100 | 0.427200 | 3.000000 | N/A | N/A | PASS |
| MR-E3 | teardown cleanup | `./ns3 run rsvp-ospf-mr-control-plane-teardown-example` | 3 before tear, 0 after tear | N/A | N/A | N/A | N/A | N/A | N/A | N/A | N/A | N/A | N/A | N/A | PASS |
| MR-E4 | explicit reinstall | `./ns3 run rsvp-ospf-mr-control-plane-reinstall-example` | 3 before reinstall, 2 after reinstall | 2 after reinstall | 0 after reinstall | 313 | 626 | N/A | 212 | N/A | 0.677316 | 2.000000 | N/A | N/A | PASS |
| MR-E5 | Ground300 稀疏拓扑迁移 | `./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example --horizontalRows=1 --requestedPathCount=3 --strictPathCount=false --minInstalledPaths=1"` | 2 | 2 | 0 | 750 | 1500 | 1500 | 750 | 750 | 1.000000 | 2.000000 | 0.500000 | 0.000000 | PASS |
| MR-E6 | Ground300 三路径冗余 | `./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example --horizontalRows=15 --requestedPathCount=3 --strictPathCount=true --minInstalledPaths=3"` | 3 | 3 | 0 | 750 | 2250 | 2250 | 750 | 1500 | 1.000000 | 3.000000 | 0.666667 | 0.000000 | PASS |
| MR-E7 | Ground300 synthetic padding 补充验证 | `./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example --horizontalRows=1 --requestedPathCount=3 --strictPathCount=true --minInstalledPaths=3 --padMissingMrPathsWithPrimary=true"` | 3 | 2 | 1 | N/A | N/A | N/A | N/A | N/A | N/A | N/A | N/A | N/A | PASS |

## 4. 单项实验说明

### 4.1 MR-E1：机制拆分验证

对应 example：

```bash
./ns3 run rsvp-ospf-mr-redundant-forwarding-example
```

实验目标：

- 手动调用 OSPF MR path table 构建；
- 手动调用 `InstallMrPathTableToForwarders(...)`；
- 验证 `pathId=1/2/3` 都能安装到 `RsvpQosForwarder`；
- 验证发送端三副本发送；
- 验证接收端重复副本抑制。

关键结果：

```text
pathId=1: 0->1->4->5
pathId=2: 0->2->4->5
pathId=3: 0->3->4->5
originalTx = 750
replicaTx = 2250
totalReplicaRx = 2250
uniqueRx = 750
duplicateRx = 1500
PDR = 1.000000
replica overhead = 3.000000
duplicate suppression ratio = 0.666667
data-plane replica loss ratio = 0.000000
PASS
```

能支持的结论：

- OSPF provider 可以生成三条 MR path table；
- installer 可以把 `mrGroupId/pathId -> nextHopAddress` 安装到 forwarder；
- MR 数据面可以按 pathId 严格逐跳转发；
- 接收端可以正确进行重复副本抑制。

不能外推的结论：

- 该实验由 example 手动触发安装，不证明 Resv established 后的自动控制面接入；
- 不证明 Ground300 规模行为；
- 不证明自动故障恢复。

### 4.2 MR-E2：控制面自动安装

对应 example：

```bash
./ns3 run rsvp-ospf-mr-control-plane-install-example
```

实验目标：

- 验证 base Path/Resv 能建立；
- 验证 sender 收到 base Resv 后，`RsvpApp` 自动触发 MR path install；
- 验证 `GetMrEstablishedPathIds(baseSessionId,mrGroupId)` 返回真实 installed pathIds；
- 验证 `RsvpTaggedUdpClient` 绑定 `RsvpApp` 后按 installed pathIds 自动复制。

关键结果：

```text
sender received Resv: true
sender HasEstablishedReservation(1): true
BuildMrPaths observed: true
MR auto-install observed: true
installedPathCount: 3
installedPathIds: 1,2,3
originalTx = 625
replicaTx = 1875
uniqueRx = 267
duplicateRx = 100
PASS
```

能支持的结论：

- MR path install 已经从手动 example 调用推进到 `RsvpApp` 控制面生命周期；
- sender 侧 base reservation established 后可以自动触发 MR path install；
- client 可以通过 `SetRsvpApp(...)` 读取真实 installed pathIds 并自动复制。

不能外推的结论：

- 该实验重点是控制面自动安装，不是数据面无丢包吞吐评估；
- `uniqueRx` 小于 `originalTx` 不表示自动安装失败，因为该 example 的 PASS 条件不是完整数据面无丢包；
- 不验证 teardown 清理；
- 不验证重装。

### 4.3 MR-E3：teardown cleanup

对应 example：

```bash
./ns3 run rsvp-ospf-mr-control-plane-teardown-example
```

实验目标：

- 验证 base reservation 建立后 MR pathIds 非空；
- 触发 base teardown；
- 验证 base ResvState 被清理；
- 验证 MR installed pathIds 被清空；
- 验证 forwarder 中 MR path mapping、child protected session 和 child receiver address 无残留。

关键结果：

```text
base reservation established(before tear): true
installedPathIds(before tear): 1,2,3
sender base ResvState cleared after tear: true
base reservation established(after tear): false
installedPathIds(after tear): <empty>
forwarder MR path residual: false
forwarder child protected residual: false
forwarder child receiver residual: false
PASS
```

能支持的结论：

- `CleanupMrPathsForSession(baseSessionId,mrGroupId)` 可以清理 `RsvpApp` 与 `RsvpQosForwarder` 中的 MR 状态；
- base PathTear / ResvTear / timeout 清理机制具备可验证的生命周期闭环；
- 旧的 pathId 与 childSessionId 不会在 teardown 后残留。

不能外推的结论：

- 该实验不评估数据面吞吐；
- 不证明故障后的自动重路由；
- 不证明动态 OSPF 事件监听。

### 4.4 MR-E4：explicit reinstall

对应 example：

```bash
./ns3 run rsvp-ospf-mr-control-plane-reinstall-example
```

实验目标：

- 验证第一次安装得到三条 MR path；
- 显式调用 `ReinstallMrPathsForSession(baseSessionId,mrGroupId)`；
- 验证 reinstall 前清理旧状态；
- 验证 reinstall 后 installedPathIds 从 `1,2,3` 变为 `1,2`；
- 验证旧 `pathId=3` 与 `childSessionId=103` 不再残留；
- 验证 client 按新的 installed pathIds 复制。

关键结果：

```text
first installedPathIds: 1,2,3
reinstall call success: true
second installedPathIds: 1,2
pathId=3 installed before reinstall: true
pathId=3 mapping cleared after reinstall: true
childSessionId=103 protected cleared: true
childSessionId=103 receiver cleared: true
base reservation still established: true
originalTx = 313
replicaTx = 626
uniqueRx = 212
PASS
```

能支持的结论：

- `ReinstallMrPathsForSession(baseSessionId,mrGroupId)` 可以显式触发 MR path 重算与重装；
- 重装前会清理旧 MR 状态；
- 重装失败或降级不会破坏 base RSVP reservation；
- sender 副本因子会跟随新的 installedPathIds 改变。

不能外推的结论：

- reinstall 是显式 API 触发，不是自动故障恢复；
- 不证明 OSPF LSDB 变化后自动监听和自动重装；
- 当前 example 没有输出完整 `totalReplicaRx/duplicateRx/loss ratio`，因此不作为最终数据面无丢包实验。

### 4.5 MR-E5：Ground300 稀疏拓扑迁移

对应命令：

```bash
./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example \
  --horizontalRows=1 \
  --requestedPathCount=3 \
  --strictPathCount=false \
  --minInstalledPaths=1"
```

实验目标：

- 在复刻 `scratch/ospf-ground-300-nodes-area-test.cc` 稀疏拓扑思想的 300 节点场景中验证 MR 机制可迁移；
- 允许非严格降级；
- 验证即使不足三条路径，也能安装可用路径并完成 MR 数据面转发。

关键结果：

```text
节点规模: 15 x 20 = 300
horizontalRows = 1
BuildMrPaths 完整成功: 假
可用连续路径数: 2
installer 实际请求路径数: 2
installedPathCount = 2
pathId=1: 0->19->299
pathId=2: 0->1->2->...->279->299
originalTx = 750
replicaTx = 1500
totalReplicaRx = 1500
uniqueRx = 750
duplicateRx = 750
PDR = 1.000000
replica overhead = 2.000000
duplicate suppression ratio = 0.500000
data-plane replica loss ratio = 0.000000
PASS
```

能支持的结论：

- OSPF 辅助 MR-RSVP 机制可以迁移到 300 节点稀疏拓扑；
- 边屏蔽 SPF 可以在稀疏拓扑下生成至少两条可用 path；
- 非严格模式下可按实际 installedPathCount 降级复制；
- 数据面副本投递和去重正常。

不能外推的结论：

- 该模式不证明严格三路径冗余；
- 该模式不保证严格 edge-disjoint 或 node-disjoint；
- 该模式不等同于增强连通性下的三路径冗余实验。

### 4.6 MR-E6：Ground300 三路径冗余

对应命令：

```bash
./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example \
  --horizontalRows=15 \
  --requestedPathCount=3 \
  --strictPathCount=true \
  --minInstalledPaths=3"
```

实验目标：

- 在增强 300 节点拓扑中验证三路径 MR 冗余转发；
- 要求 strict 三路径安装；
- 验证三条 pathId 都承载副本；
- 验证接收端三副本去重。

关键结果：

```text
节点规模: 15 x 20 = 300
horizontalRows = 15
BuildMrPaths 完整成功: 真
可用连续路径数: 3
installedPathCount = 3
pathId=1: 0->19->299
pathId=2: 0->280->299
pathId=3: 0->1->281->261->260->279->299
originalTx = 750
replicaTx = 2250
totalReplicaRx = 2250
uniqueRx = 750
duplicateRx = 1500
PDR = 1.000000
replica overhead = 3.000000
duplicate suppression ratio = 0.666667
data-plane replica loss ratio = 0.000000
PASS
```

能支持的结论：

- 在增强连通性 300 节点拓扑下，OSPF provider 可以生成三条 MR path；
- installer 可以安装三条 pathId 转发表；
- 发送端可以按三条 installed pathIds 发送副本；
- 接收端可以完整接收并抑制重复副本；
- 三路径无丢包场景下，PDR 为 1.0，副本开销为 3.0，重复抑制率为 2/3。

不能外推的结论：

- `horizontalRows=15` 是增强连通性验证，不等同于原始稀疏拓扑；
- 不证明自动故障恢复；
- 不证明 OSPF-TE/CSPF/ERO/MPLS LSP；
- 不证明真实设备级 QoS。


### 4.7 MR-E7：Ground300 synthetic padding 补充验证

对应命令：

```bash
./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example \
  --horizontalRows=1 \
  --requestedPathCount=3 \
  --strictPathCount=true \
  --minInstalledPaths=3 \
  --padMissingMrPathsWithPrimary=true"
```

实验目标：

- 在 Ground300 稀疏拓扑中验证固定 `pathId=1/2/3` 管线；
- 当真实路径不足 `requestedPathCount` 时，用 `pathId=1` 主路径复制填充缺失 pathId；
- 验证 installer、forwarder、client 与 receiver 能处理固定 pathId 数量；
- 明确区分真实路径数量与 synthetic path 数量。

关键结果：

```text
installedPathCount = 3
realDistinctPathCount = 2
syntheticPathCount = 1
pathId=3 synthetic duplicate of pathId=1
PASS
```

能支持的结论：

- `padMissingMrPathsWithPrimary=true` 可在真实路径不足时填充缺失 pathId；
- 固定 pathId 管线可以继续运行；
- 输出可明确区分真实路径和 synthetic path。

不能外推的结论：

- synthetic path 不是真实备选路径；
- 不证明真实三路径冗余；
- 不证明链路不相交或节点不相交；
- 不证明链路故障容忍；
- 不应替代 `horizontalRows=15`、`padMissingMrPathsWithPrimary=false` 的真实三路径冗余结果。

## 5. 论文结果表推荐引用方式

论文中可以将结果压缩为下表。

| 场景 | 路径数 | 原始包 | 副本包 | 唯一投递 | 重复抑制 | PDR | 副本开销 | 丢失率 | 结论 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---|
| 小拓扑手动 installer | 3 | 750 | 2250 | 750 | 1500 | 1.000000 | 3.000000 | 0.000000 | 三路径数据面闭环成立 |
| 控制面自动安装 | 3 | 625 | 1875 | 267 | 100 | 0.427200 | 3.000000 | N/A | Resv established 后自动安装成立 |
| teardown cleanup | 3→0 | N/A | N/A | N/A | N/A | N/A | N/A | N/A | teardown 后 MR 状态无残留 |
| explicit reinstall | 3→2 | 313 | 626 | 212 | N/A | 0.677316 | 2.000000 | N/A | 重装后副本因子跟随 pathIds 降级 |
| Ground300 稀疏 | 2 | 750 | 1500 | 750 | 750 | 1.000000 | 2.000000 | 0.000000 | 300 节点稀疏拓扑可迁移 |
| Ground300 三路径 | 3 | 750 | 2250 | 750 | 1500 | 1.000000 | 3.000000 | 0.000000 | 300 节点三路径冗余成立 |
| Ground300 synthetic padding | 3（真实2 + synthetic1） | N/A | N/A | N/A | N/A | N/A | N/A | N/A | 固定 pathId 管线补充验证，不证明真实三路径 |

引用时应配合文字说明：

- 控制面自动安装、teardown cleanup 与 explicit reinstall 的主要目标是生命周期验证，不是吞吐性能评测。
- 小拓扑和 Ground300 冗余实验更适合作为 MR 数据面指标引用来源。
- Ground300 稀疏模式与 Ground300 三路径模式应分开解释。

## 6. 当前能力边界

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
- `RsvpQosForwarder` 仍是应用层原型，不等价于真实 QueueDisc/TrafficControl/NetDevice 数据面。

## 7. 小结

最终结果表表明，OSPF 辅助 MR-RSVP 原型已经完成从机制拆分验证到控制面自动安装、状态清理、显式重装和 Ground300 规模迁移的完整实验链路。

在数据面指标最完整的两个冗余实验中：

- 小拓扑三路径场景实现 `PDR=1.0`、`replica overhead=3.0`、`duplicate suppression ratio=0.666667`、`data-plane replica loss ratio=0`；
- Ground300 三路径场景实现同样的三路径冗余指标；
- Ground300 稀疏场景在非严格模式下降级为两路径，仍实现 `PDR=1.0` 与 `loss ratio=0`；
- Ground300 synthetic padding 场景可在稀疏拓扑中安装 3 个 pathId，但其中 `syntheticPathCount=1`，该结果仅用于固定 pathId 管线补充验证。

因此，当前结果可以支持“OSPF 可作为 MR-RSVP 的路径服务层，MR-RSVP 可在 Resv established 后自动安装多路径转发状态，并通过 pathId 数据面完成冗余副本转发与去重”的结论。该结论应限定在当前应用层 forwarder 原型和显式 reinstall 机制范围内。

# OSPF 辅助 MR-RSVP 多路径冗余转发机制设计与实验验证

## 1. 研究目标与设计动机

RSVP 的基本定位是资源预留控制协议，而不是路由协议。按照这一分工，RSVP 不应直接承担全网拓扑发现和最短路径计算，而应依赖底层路由协议提供路径信息。基于这一原则，本阶段工作的目标是在现有简化 RSVP over OSPF 原型之上，进一步实现一种 OSPF 辅助的 MR-RSVP 多路径冗余转发机制。

该机制的设计目标包括：

1. 由 OSPF 保持对拓扑和路由计算的掌握，MR-RSVP 不直接读取或解析 OSPF LSDB。
2. OSPF provider 负责为 MR-RSVP 生成 MR 专用路径表，而不修改普通 OSPF 路由表。
3. MR-RSVP 在 base RSVP reservation established 后自动读取 MR path table，并安装多路径数据面状态。
4. 发送端根据真实 installed pathIds 自动复制数据包，接收端根据 MR 标识进行重复副本抑制。
5. 在 teardown、timeout 和显式 reinstall 时清理旧 MR 状态，避免 pathId 和 child session 状态残留。
6. 在小拓扑和 300 节点 Ground300 场景中完成可复现实验验证。
7. 提供默认关闭的 synthetic path padding 补充模式，用于真实路径不足时的固定 pathId 管线验证，但不将其作为真实多路径冗余结论。

因此，本阶段并不是要实现完整的 OSPF-TE、CSPF、ERO 或 MPLS LSP，而是在当前 ns-3 RSVP/OSPF 原型中实现一个职责边界清晰的 OSPF-assisted MR-RSVP 实验机制。

本章节的配套材料包括：

- `contrib/rsvp/doc/rsvp-ospf-mr-experiment-matrix.md`：整理推荐 example、运行命令、PASS 条件和能力边界。
- `contrib/rsvp/doc/rsvp-ospf-mr-figures.md`：提供系统架构、边屏蔽 SPF、控制面自动安装以及 cleanup/reinstall 生命周期的 Mermaid 图示。
- `contrib/rsvp/doc/rsvp-ospf-mr-final-results-table.md`：整理最终实验结果表，包括小拓扑、控制面自动安装、teardown cleanup、explicit reinstall、Ground300 稀疏模式和 Ground300 三路径模式的关键指标。

## 2. 系统架构

OSPF 辅助 MR-RSVP 机制由以下模块组成。

### 2.1 OSPF provider

`OspfRsvpRouteProvider` 是 RSVP 与自定义 OSPF 之间的适配层。它原本用于给 RSVP 控制面提供普通 OSPF next-hop 查询能力；在本阶段中，它进一步扩展为 MR path table 的生成者。

它承担以下职责：

- 追踪 OSPF 主路径；
- 基于本地逻辑拓扑生成备选路径；
- 导出 `pathId=1/2/3` 的 MR 专用路径表；
- 为每一跳提供严格的 `nextHopAddress`；
- 保持普通 OSPF 路由表和 LSDB 不变。

### 2.2 MR path table

MR path table 是 OSPF provider 暴露给 MR-RSVP 使用的路径流表。它不是普通 IP 路由表，也不会影响普通 IP 转发。

每条路径表项至少包含：

- `srcNodeId`；
- `dstNodeId`；
- `pathId`；
- `currentNodeId`；
- `nextHopNodeId`；
- `nextHopAddress`；
- `cost`；
- 完整 `pathNodes` 序列。

其中，`nextHopAddress` 必须是当前节点到下一跳节点这条链路上，下一跳节点对应接口的地址，而不是目的节点任意地址，也不是下一跳节点任意地址。该约束是实现 pathId 严格逐跳转发的关键。

### 2.3 RsvpApp

`RsvpApp` 是 MR-RSVP 控制面接入点。当前实现中，sender 侧 `RsvpApp` 在收到 base `Resv` 并确认 base reservation established 后，会自动触发 MR path install。安装成功后，`RsvpApp` 缓存 `(baseSessionId, mrGroupId) -> installedPathIds`，供发送端数据应用读取。

`RsvpApp` 还负责 MR 状态生命周期管理，包括：

- `CleanupMrPathsForSession(baseSessionId, mrGroupId)`；
- `ReinstallMrPathsForSession(baseSessionId, mrGroupId)`；
- base PathTear / ResvTear / timeout 时清理 MR 状态；
- reinstall 前先清理旧状态，再重新构建和安装路径。

### 2.4 MR path installer

`InstallMrPathTableToForwarders(...)` 是 OSPF MR path table 与数据面 forwarder 之间的桥接函数。它读取 OSPF provider 导出的路径表，并将以下状态安装到路径上的 `RsvpQosForwarder`：

- `mrGroupId/pathId -> nextHopAddress`；
- `childSessionId` protected session；
- `childSessionId -> receiverAddress`。

其中 child session 使用统一规则：

```text
childSessionId = baseSessionId * 100 + pathId
```

例如 `baseSessionId=1` 时，`pathId=1/2/3` 对应 `childSessionId=101/102/103`。

### 2.5 RsvpQosForwarder

`RsvpQosForwarder` 是当前实现中的应用层数据面原型。它根据数据包携带的 MR tag，使用 `mrGroupId + pathId` 查询下一跳地址，从而使不同副本严格按对应 pathId 转发。

它仍然是应用层 forwarder，不等价于 QueueDisc、TrafficControl 或 NetDevice 层的真实设备队列调度。

### 2.6 RsvpTaggedUdpClient 与 RsvpMrUdpReceiver

`RsvpTaggedUdpClient` 是 MR 数据发送端。绑定 `RsvpApp` 后，它不再依赖手工伪造的 `MrReplicaCount`，而是通过 `GetMrEstablishedPathIds(baseSessionId, mrGroupId)` 获取真实已安装的 pathIds，并按 pathId 生成对应副本。

`RsvpMrUdpReceiver` 是 MR 数据接收端。它基于：

```text
mrGroupId + mrSequence
```

判断多个副本是否属于同一个原始数据包。第一个到达的副本被计为 unique delivery，后续相同 `mrGroupId + mrSequence` 的副本被计为 duplicate suppression。

## 3. OSPF MR path table 设计

### 3.1 pathId=1 主路径

`pathId=1` 来自 OSPF 普通主路径逐跳追踪。OSPF provider 从 sender 节点开始，以 receiver 节点主地址为目的，逐跳查询该节点 OSPF route provider 的下一跳，直到到达 receiver。

该过程只读取 OSPF 已有路由结果，不修改 OSPF 路由表。

### 3.2 pathId=2/pathId=3 备选路径

`pathId=2/pathId=3` 不直接写入普通 IP 路由表，而是写入 MR 专用路径表。它们用于 MR-RSVP 数据面冗余副本转发，不影响普通 IP 流量。

备选路径计算在 OSPF provider 构建的本地逻辑拓扑图上进行。该图来自现有 Node/NetDevice/Channel 连接关系，但所有屏蔽和恢复操作都只是计算过程中的逻辑操作，不删除真实链路，不修改 PointToPoint 设备，不修改 OSPF LSDB，也不修改普通路由表。

## 4. 边屏蔽 SPF 备选路径算法

早期设计曾采用“屏蔽已有路径内部节点”的方式生成备选路径。但在 Ground300 或汇聚型拓扑中，多条合理路径可能必须共享某些节点，例如汇聚节点、区域边界节点或接收端前一跳。如果按节点屏蔽，可能会错误排除本来可用的备选路径。

因此，当前算法改为边屏蔽 SPF。

### 4.1 EdgeKey 表示

物理链路使用无向边键表示：

```text
EdgeKey(minNodeId, maxNodeId)
```

逻辑上的 `u -> v` 与 `v -> u` 会被归一化为同一个 `EdgeKey`。因此，对于 PointToPoint 链路，屏蔽一条边等价于双向屏蔽该物理链路。

### 4.2 pathId=2 的计算

生成 `pathId=2` 时：

1. 读取 `pathId=1` 的 `pathNodes`；
2. 将 `pathId=1` 中使用过的链路转换为 blocked edge set；
3. 在本地逻辑图上运行 SPF/Dijkstra，禁止经过 blocked edges；
4. 如果找到路径，且完整边序列不与 `pathId=1` 完全相同，则写入 `pathId=2`；
5. 如果找不到路径，则按确定顺序逐条恢复 blocked edges 并重试；
6. 如果仍找不到与已有边序列不同的路径，则 `pathId=2` 生成失败。

### 4.3 pathId=3 的计算

生成 `pathId=3` 时：

1. 读取 `pathId=1` 和 `pathId=2` 的 `pathNodes`；
2. 初始 blocked edge set 为前两条路径所用边的并集；
3. 运行 SPF/Dijkstra，优先避开已有路径使用过的链路；
4. 找不到路径时逐步恢复边；
5. 新路径的完整边序列不能与已有路径完全相同；
6. 允许共享节点；
7. 必要时允许共享部分边，但禁止退化为完全相同路径。

### 4.4 算法语义边界

该算法的目标是：

```text
优先减少链路重叠
```

而不是保证严格 edge-disjoint 或 node-disjoint。它可以安全表述为“边屏蔽 SPF 备选路径选择”，不应表述为完整 K-shortest path、CSPF、OSPF-TE 或 MPLS LSP。

## 5. MR-RSVP 控制面自动安装流程

当前 OSPF 辅助 MR-RSVP 已从“example 手动调用 installer”推进到“RsvpApp 控制面自动安装”。

控制面流程如下：

```text
sender 发送 Path
-> receiver 收到 Path
-> receiver 回传 Resv
-> sender 收到 base Resv
-> sender HasEstablishedReservation(baseSessionId) == true
-> RsvpApp 自动调用 BuildMrPaths(...)
-> RsvpApp 自动调用 InstallMrPathTableToForwarders(...)
-> RsvpApp 缓存 installedPathIds
-> RsvpTaggedUdpClient 读取 installedPathIds 并按真实路径复制
```

这里的 base reservation 是普通 RSVP `Path/Resv` 建立出的基础预留。MR path install 只在 base reservation 已建立之后触发。如果 MR install 失败，不应破坏 base reservation。

安装行为支持两种模式：

- `strictPathCount=true`：安装路径数必须达到请求路径数；
- `strictPathCount=false`：允许降级，但安装路径数必须不小于 `minActivePaths`。

## 6. MR-RSVP 数据面转发流程

MR 数据面围绕 `mrGroupId`、`pathId` 和 `mrSequence` 工作。

发送端对每个原始包生成多个副本：

```text
副本 1: mrGroupId, mrSequence, pathId=1, childSessionId=101
副本 2: mrGroupId, mrSequence, pathId=2, childSessionId=102
副本 3: mrGroupId, mrSequence, pathId=3, childSessionId=103
```

每个中间 `RsvpQosForwarder` 根据：

```text
(mrGroupId, pathId) -> nextHopAddress
```

查询下一跳，并将副本按 MR path table 指定路径逐跳转发。

接收端根据：

```text
(mrGroupId, mrSequence)
```

判断重复副本。对于同一个原始包的多个副本，接收端只交付第一份，将其余副本计入 duplicate suppression。

## 7. MR 状态清理与显式重装

### 7.1 清理机制

MR path install 会在 `RsvpApp` 和各路径节点的 `RsvpQosForwarder` 中产生状态。当前通过：

```text
CleanupMrPathsForSession(baseSessionId, mrGroupId)
```

进行清理。

清理触发点包括：

- base PathTear；
- base ResvTear；
- base ResvState soft-state timeout；
- 同一 `(baseSessionId, mrGroupId)` 重复 install 前；
- 显式 reinstall 前。

清理内容包括：

- `RsvpApp` 中 `(baseSessionId, mrGroupId) -> installedPathIds`；
- sender 侧 MR path next-hop 缓存；
- install-attempt key；
- `RsvpQosForwarder` 中 `mrGroupId/pathId -> nextHopAddress`；
- child session protected state；
- child session receiver address。

### 7.2 显式重装

当前提供显式 API：

```text
ReinstallMrPathsForSession(baseSessionId, mrGroupId)
```

其语义为：

```text
base reservation 已 established
-> cleanup old MR state
-> BuildMrPaths(...)
-> InstallMrPathTableToForwarders(...)
-> update installedPathIds
-> client 后续使用新的 installedPathIds
```

该 API 支持路径数降级。例如第一次安装为 `pathId=1,2,3`，显式重装后可能只安装 `pathId=1,2`。此时旧的 `pathId=3` 和 `childSessionId=103` 必须被清理，发送端副本数也应随 installed path count 从 3 降为 2。

需要强调的是，当前 reinstall 是显式 API 触发，不是自动监听 OSPF LSDB 或任意拓扑变化后的自动故障恢复。


### 7.3 synthetic path padding（默认关闭）

当前还提供一个可选补充模式：

```text
padMissingMrPathsWithPrimary=true
```

该模式默认关闭，不改变现有 strict / degraded 行为。开启后，如果真实可安装 MR 路径少于 `requestedPathCount`，且 `pathId=1` 已存在，installer 可以将 `pathId=1` 的完整 `MrPathEntry` 序列复制到缺失 pathId。复制后的 pathId 使用新的 child session：

```text
childSessionId = baseSessionId * 100 + pathId
```

输出中必须明确区分真实路径与 synthetic path，例如：

```text
realDistinctPathCount=2
syntheticPathCount=1
pathId=3 synthetic duplicate of pathId=1
```

该模式的用途是验证固定 `pathId=1/2/3` 管线，包括 installer、forwarder、client 副本生成与 receiver 去重逻辑。它不能被解释为真实三路径冗余，因为多个 synthetic path 实际复用同一条真实链路序列；如果主路径失效，复制出来的 pathId 也会同时失效。因此，真实三路径冗余结论仍应来自 `horizontalRows=15` 且 `padMissingMrPathsWithPrimary=false` 的实验。

## 8. 实验设计

本阶段实验分为七类。实验入口、推荐命令和 PASS 条件的总览见 `contrib/rsvp/doc/rsvp-ospf-mr-experiment-matrix.md`；完整指标表见 `contrib/rsvp/doc/rsvp-ospf-mr-final-results-table.md`；系统结构与流程图见 `contrib/rsvp/doc/rsvp-ospf-mr-figures.md`。

### 8.1 机制拆分验证

对应 example：

```text
rsvp-ospf-mr-redundant-forwarding-example
```

该实验手动调用 `BuildMrPaths(...)` 和 installer，用于拆分验证 MR path table、installer、MR 数据面、发送端复制和接收端去重是否能独立闭环。

### 8.2 控制面自动安装验证

对应 example：

```text
rsvp-ospf-mr-control-plane-install-example
```

该实验验证 sender 收到 base Resv 后，`RsvpApp` 是否自动触发 MR path install，并验证 client 是否通过 `RsvpApp` 获取真实 installed pathIds。

### 8.3 teardown cleanup 验证

对应 example：

```text
rsvp-ospf-mr-control-plane-teardown-example
```

该实验验证 base teardown 后，`RsvpApp` 与 `RsvpQosForwarder` 中的 MR 状态是否被清理。

### 8.4 explicit reinstall 验证

对应 example：

```text
rsvp-ospf-mr-control-plane-reinstall-example
```

该实验验证显式 `ReinstallMrPathsForSession(...)` 是否先清理旧状态，再重新安装新路径，并使发送端副本数跟随新的 installed pathIds 变化。

### 8.5 Ground300 稀疏拓扑迁移验证

对应命令：

```bash
./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example \
  --horizontalRows=1 \
  --requestedPathCount=3 \
  --strictPathCount=false \
  --minInstalledPaths=1"
```

该模式贴近 `scratch/ospf-ground-300-nodes-area-test.cc` 的稀疏拓扑思想：只第一行有水平环，所有列有垂直环。其目标是验证机制可以迁移到 300 节点场景，并允许降级安装少于 3 条路径。

### 8.6 Ground300 三路径冗余验证

对应命令：

```bash
./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example \
  --horizontalRows=15 \
  --requestedPathCount=3 \
  --strictPathCount=true \
  --minInstalledPaths=3"
```

该模式增强拓扑连通性，使每一行都有水平环。其目标是验证 300 节点规模下三路径 MR 冗余转发能力。


### 8.7 Ground300 synthetic padding 补充验证

对应命令：

```bash
./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example \
  --horizontalRows=1 \
  --requestedPathCount=3 \
  --strictPathCount=true \
  --minInstalledPaths=3 \
  --padMissingMrPathsWithPrimary=true"
```

该模式在稀疏拓扑中开启 synthetic padding。它可以使 `installedPathCount=3`，但其中部分 pathId 是 `pathId=1` 的 synthetic duplicate。该实验只用于固定 pathId 管线补充验证，不用于真实三路径冗余结论。

## 9. 实验结果与指标分析

本节摘录关键结果进行分析。完整表格版结果，包括 `installedPathCount`、`originalTx`、`replicaTx`、`uniqueRx`、`duplicateRx`、PDR、副本开销、重复抑制率和数据平面副本丢失率，见 `contrib/rsvp/doc/rsvp-ospf-mr-final-results-table.md`。

### 9.1 机制拆分验证结果

在小拓扑中，OSPF provider 生成三条 MR path：

```text
pathId=1: 0->1->4->5
pathId=2: 0->2->4->5
pathId=3: 0->3->4->5
```

三条路径共享汇聚节点 `4`，但前半段链路不同。这体现了边屏蔽 SPF 的设计语义：允许共享节点，优先减少链路重叠。

关键统计如下：

| 指标 | 数值 |
|---|---:|
| 原始数据包发送 | 750 |
| 副本数据包发送 | 2250 |
| 总副本接收 | 2250 |
| 唯一数据包投递 | 750 |
| 重复数据包抑制 | 1500 |
| 数据包投递率 | 1.000000 |
| 副本开销 | 3.000000 |
| 重复抑制率 | 0.666667 |
| 数据平面副本丢失率 | 0.000000 |

结果说明 MR path table、installer、pathId 严格逐跳转发、三副本复制和接收端去重均可闭环。

### 9.2 控制面自动安装结果

`rsvp-ospf-mr-control-plane-install-example` 证明了 MR path install 可以由 `RsvpApp` 控制面自动触发，而不再依赖 example 手工安装。

关键输出包括：

```text
sender received Resv: true
sender HasEstablishedReservation(1): true
BuildMrPaths observed: true
MR auto-install observed: true
installedPathCount: 3
installedPathIds: 1,2,3
```

数据面统计为：

| 指标 | 数值 |
|---|---:|
| original tx | 625 |
| replica tx | 1875 |
| unique rx | 267 |
| duplicate rx | 100 |

该实验的重点不是证明无丢包，而是证明 base RSVP 建立后 MR auto-install 被真实触发，且 client 使用 installed pathIds 进行复制。

### 9.3 teardown cleanup 结果

teardown example 的关键结果为：

```text
installedPathIds(before tear): 1,2,3
installedPathIds(after tear): <empty>
forwarder MR path residual: false
forwarder child protected residual: false
forwarder child receiver residual: false
```

这说明 base teardown 后，`RsvpApp` 和 `RsvpQosForwarder` 中的 MR 状态均被清理，不存在 pathId 或 child session 残留。

### 9.4 explicit reinstall 结果

reinstall example 的关键结果为：

```text
first installedPathIds: 1,2,3
reinstall call success: true
second installedPathIds: 1,2
pathId=3 mapping cleared after reinstall: true
childSessionId=103 protected cleared: true
childSessionId=103 receiver cleared: true
```

数据面统计为：

| 指标 | 数值 |
|---|---:|
| original tx | 313 |
| replica tx | 626 |
| unique rx | 212 |

该结果说明显式 reinstall 会清理旧状态，并使 sender 从 3 副本降级为 2 副本。

### 9.5 Ground300 稀疏拓扑迁移结果

在 `horizontalRows=1` 模式下，实验使用 300 节点拓扑：

```text
15 x 20 = 300
```

该模式中，`BuildMrPaths` 未完整生成 3 条路径，但边屏蔽 SPF 生成了 2 条连续可用路径：

```text
pathId=1: 0->19->299
pathId=2: 0->1->2->...->279->299
```

关键统计如下：

| 指标 | 数值 |
|---|---:|
| 可用连续路径数 | 2 |
| 已安装路径数 | 2 |
| 原始数据包发送 | 750 |
| 副本数据包发送 | 1500 |
| 总副本接收 | 1500 |
| 唯一数据包投递 | 750 |
| 重复数据包抑制 | 750 |
| 数据包投递率 | 1.000000 |
| 副本开销 | 2.000000 |
| 重复抑制率 | 0.500000 |
| 数据平面副本丢失率 | 0.000000 |

该结果说明 MR 数据面可以迁移到 300 节点稀疏拓扑，并且在路径不足时可降级工作。

### 9.6 Ground300 三路径冗余结果

在 `horizontalRows=15` 模式下，OSPF provider 生成三条路径：

```text
pathId=1: 0->19->299
pathId=2: 0->280->299
pathId=3: 0->1->281->261->260->279->299
```

关键统计如下：

| 指标 | 数值 |
|---|---:|
| 可用连续路径数 | 3 |
| 已安装路径数 | 3 |
| 原始数据包发送 | 750 |
| 副本数据包发送 | 2250 |
| 总副本接收 | 2250 |
| 唯一数据包投递 | 750 |
| 重复数据包抑制 | 1500 |
| 数据包投递率 | 1.000000 |
| 副本开销 | 3.000000 |
| 重复抑制率 | 0.666667 |
| 数据平面副本丢失率 | 0.000000 |

该结果说明在增强 300 节点拓扑下，OSPF 辅助 MR-RSVP 可以完成三路径冗余转发，且接收端能够正确抑制重复副本。


### 9.7 Ground300 synthetic padding 补充结果

在 `horizontalRows=1` 且开启 `padMissingMrPathsWithPrimary=true` 的模式下，已验证：

```text
installedPathCount=3
realDistinctPathCount=2
syntheticPathCount=1
pathId=3 synthetic duplicate of pathId=1
PASS
```

该结果说明系统可以在真实路径不足时补齐固定 `pathId=1/2/3` 管线。但该结果不应解释为真实三路径冗余。它只说明 installer、forwarder、client 和 receiver 可以处理固定数量的 pathId；不说明路径之间具有链路级独立性，也不说明具备额外故障容忍能力。

## 10. 与标准 RSVP、OSPF-TE 和 MPLS 的区别

当前机制应定位为 OSPF-assisted MR-RSVP 仿真原型，而不是以下机制的等价实现：

- 不是完整 RFC 2205 RSVP 协议栈；
- 不是 OSPF-TE；
- 不是 CSPF；
- 不实现 ERO；
- 不实现 MPLS LSP；
- 不实现 RSVP-TE；
- 不修改普通 OSPF 路由表；
- 不修改 OSPF LSDB；
- 不改变普通 IP 转发路径；
- 不保证严格 edge-disjoint；
- 不保证严格 node-disjoint；
- 不自动监听任意 OSPF 拓扑变化；
- 不提供自动故障恢复；
- `RsvpQosForwarder` 仍是应用层原型。

该实现的研究意义在于验证一种“OSPF 提供路径服务，MR-RSVP 管理多路径冗余转发状态”的分层原型，而不是模拟真实运营商网络中的 RSVP-TE/MPLS 控制平面。

## 11. 局限性与后续工作

当前实现仍存在以下局限。

第一，数据面仍为应用层 `RsvpQosForwarder`，不是 QueueDisc、TrafficControl 或 NetDevice 层的真实 QoS 实现。因此，实验结果不应用来推断真实设备队列调度、接口排队时延或链路层竞争行为。

第二，边屏蔽 SPF 只保证优先减少链路重叠，不保证严格边不相交或节点不相交。在稀疏拓扑中，它可能只能生成 1 条或 2 条可用路径。

第三，`ReinstallMrPathsForSession(...)` 是显式 API，不是自动故障恢复。当前实现没有自动监听 OSPF LSDB 或链路变化，也不提供无缝重路由。

第四，Ground300 `horizontalRows=15` 是增强连通性验证，不等同于原始 sparse 拓扑本身具备稳定三路径能力。

第五，synthetic path padding 只是固定 pathId 管线补充验证。即使 `installedPathCount=3`，也必须同时报告 `realDistinctPathCount` 与 `syntheticPathCount`，不能将 synthetic path 解释为真实多路径或故障容忍能力。

后续可考虑：

- 自动监听 OSPF route/LSDB 变化并触发 MR reinstall；
- 更系统的多 session / 多 group 并发压力测试；
- MR-RSVP 与 failure/reinstall 的组合实验；
- 将 QoS 数据面从应用层 forwarder 迁移到 QueueDisc/TrafficControl；
- 增加时延、抖动、per-session fairness 等指标。

## 12. 小结

本阶段完成了 OSPF 辅助 MR-RSVP 多路径冗余转发机制的设计、实现和实验验证。整体流程已经形成闭环：

```text
base Path/Resv 建立
-> sender RsvpApp 确认 Resv established
-> OSPF provider 生成 MR path table
-> 边屏蔽 SPF 生成备选路径
-> installer 安装 pathId 数据面状态
-> sender 按 installedPathIds 复制发送
-> RsvpQosForwarder 按 mrGroupId/pathId 严格逐跳转发
-> receiver 基于 mrGroupId/mrSequence 去重
-> teardown/timeout/reinstall 清理旧状态
-> explicit reinstall 可重算并重装 MR paths
```

实验结果表明，在小拓扑和 Ground300 场景中，该机制能够完成 MR path table 生成、控制面自动安装、数据面冗余转发、接收端去重、teardown cleanup 和 explicit reinstall。该结果可以支撑“OSPF 辅助 MR-RSVP 多路径冗余转发机制在 ns-3 原型中可行”的结论。

同时，本文必须严格限定结论边界：当前机制不是 OSPF-TE/CSPF/ERO/MPLS LSP，不保证严格不相交路径，不自动执行故障恢复，且数据面仍是应用层原型。其主要价值在于验证 MR-RSVP 与 OSPF 路径服务解耦后的机制可行性和实验可复现性。

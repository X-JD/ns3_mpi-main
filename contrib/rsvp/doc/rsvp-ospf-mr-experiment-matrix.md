# OSPF 辅助 MR-RSVP 实验矩阵

配套文档：

- `contrib/rsvp/doc/rsvp-ospf-mr-final-results-table.md`：最终实验结果表。
- `contrib/rsvp/doc/rsvp-ospf-mr-figures.md`：系统架构、算法流程、控制面和生命周期图示。
- `contrib/rsvp/doc/rsvp-ospf-mr-report-chapter-zh.md`：报告章节草稿。

本节记录当前已经完成并通过验证的 OSPF 辅助 MR-RSVP 原型实验。该机制的核心流程为：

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

### OSPF 辅助 MR-RSVP example 总览

| 实验 | 例程 | 验证目标 | 推荐命令 | 关键 PASS 指标 | 当前状态 | 边界 |
|---|---|---|---|---|---|---|
| 机制拆分验证 | `rsvp-ospf-mr-redundant-forwarding-example` | 手动调用 OSPF MR path table + installer，验证 pathId 严格逐跳转发、三副本发送和接收端去重 | `./ns3 run rsvp-ospf-mr-redundant-forwarding-example` | `installedPaths=3`，`replicaTx=originalTx*3`，`uniqueRx=originalTx`，`duplicateRx>0` | PASS | 由 example 手动触发安装，不验证 Resv established 自动接入 |
| 控制面自动安装 | `rsvp-ospf-mr-control-plane-install-example` | 验证 sender 收到 base Resv 后，`RsvpApp` 自动触发 MR path install | `./ns3 run rsvp-ospf-mr-control-plane-install-example` | `sender received Resv=true`，`HasEstablishedReservation=true`，`installedPathIds=1,2,3`，`replicaTx=originalTx*installedPathCount` | PASS | 不验证 teardown 清理和重装 |
| teardown cleanup | `rsvp-ospf-mr-control-plane-teardown-example` | 验证 PathTear / ResvTear 后清理 MR pathId 与 childSessionId 状态 | `./ns3 run rsvp-ospf-mr-control-plane-teardown-example` | `installedPathIds(after tear)=<empty>`，`forwarder MR path residual=false`，`child protected residual=false`，`child receiver residual=false` | PASS | 不验证路径重算 |
| explicit reinstall | `rsvp-ospf-mr-control-plane-reinstall-example` | 验证显式调用 `ReinstallMrPathsForSession(baseSessionId,mrGroupId)` 后先清理旧状态，再安装新路径 | `./ns3 run rsvp-ospf-mr-control-plane-reinstall-example` | `first installedPathIds=1,2,3`，`second installedPathIds=1,2`，旧 `pathId=3` 状态被清理，`replicaTx=originalTx*2` | PASS | 重装是显式 API 触发，不是自动故障恢复 |
| Ground300 稀疏拓扑迁移 | `rsvp-ospf-ground300-mr-redundant-forwarding-example` | 在复刻 scratch 稀疏拓扑思想的 300 节点场景中验证 MR 数据面可迁移 | `./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example --horizontalRows=1 --requestedPathCount=3 --strictPathCount=false --minInstalledPaths=1"` | 已验证降级安装 2 条路径，`replicaTx=originalTx*2`，`uniqueRx=originalTx`，`duplicateRx=750/1500`，`packet delivery ratio=1.0` | PASS | 稀疏拓扑可降级生成少于 3 条路径；不作为严格三路径冗余证明 |
| Ground300 synthetic padding 补充验证 | `rsvp-ospf-ground300-mr-redundant-forwarding-example` | 在稀疏拓扑中开启 `padMissingMrPathsWithPrimary`，用主路径复制填充缺失 pathId，验证固定 pathId 管线 | `./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example --horizontalRows=1 --requestedPathCount=3 --strictPathCount=true --minInstalledPaths=3 --padMissingMrPathsWithPrimary=true"` | `installedPathCount=3`，`realDistinctPathCount=2`，`syntheticPathCount=1`，输出 `synthetic duplicate of pathId=1`，PASS | PASS | 伪多路径填充；只证明固定 pathId 管线，不证明真实三路径、链路不相交或故障容忍 |
| Ground300 三路径冗余 | `rsvp-ospf-ground300-mr-redundant-forwarding-example` | 在增强 300 节点拓扑中验证三路径 MR 冗余转发 | `./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example --horizontalRows=15 --requestedPathCount=3 --strictPathCount=true --minInstalledPaths=3"` | `installedPathCount=3`，`replicaTx=originalTx*3`，`uniqueRx=originalTx`，`duplicateRx=1500/2250`，`data-plane replica loss ratio=0` | PASS | `horizontalRows=15` 是增强连通性验证，不等同于原始稀疏拓扑 |

### 一键运行脚本

推荐新增并使用：

```bash
contrib/rsvp/examples/run-rsvp-ospf-mr-experiments.sh
```

推荐执行方式：

```bash
bash contrib/rsvp/examples/run-rsvp-ospf-mr-experiments.sh
```

脚本应依次运行：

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

该脚本用于回归检查和论文实验复现。它不改变任何仿真逻辑，只顺序执行已有 example。

### OSPF 辅助 MR-RSVP 算法口径

- `pathId=1`：来自 OSPF 普通主路径逐跳追踪。
- `pathId=2/pathId=3`：基于 OSPF provider 构建的本地逻辑拓扑，使用边屏蔽 SPF 计算。
- 边使用 `EdgeKey(minNodeId,maxNodeId)` 表示无向物理链路。
- 对 PointToPoint 链路，逻辑上的 `u->v` 和 `v->u` 会映射到同一个 `EdgeKey`，因此等价于双向屏蔽该物理链路。
- 新路径去重规则是完整边序列不能与已有路径完全相同。
- 算法允许共享节点，例如汇聚节点、区域边界节点和接收端前一跳节点。
- 算法目标是优先减少链路重叠，而不是保证严格 edge-disjoint 或 node-disjoint。
- 边屏蔽和边恢复只发生在本地路径计算中，不删除真实链路，不修改 OSPF LSDB，也不修改普通 OSPF 路由表。

### 控制面自动安装口径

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

该 example 的关键 PASS 条件：

- sender 收到 Resv；
- `HasEstablishedReservation(baseSessionId)=true`；
- MR auto-install 被触发；
- `GetMrEstablishedPathIds(baseSessionId,mrGroupId)` 返回非空；
- client 绑定 `RsvpApp` 后按真实 installed pathIds 发送副本；
- receiver 收到副本；
- 多路径时发生重复副本抑制。

### teardown / timeout cleanup 口径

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

### explicit reinstall 口径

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

注意：当前 reinstall 是显式 API 触发，不是自动监听任意 OSPF 拓扑变化后的自动故障恢复。

### Ground300 OSPF 辅助 MR-RSVP 口径

Ground300 example 支持两种推荐模式。

#### 稀疏拓扑迁移验证

```bash
./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example \
  --horizontalRows=1 \
  --requestedPathCount=3 \
  --strictPathCount=false \
  --minInstalledPaths=1"
```

该模式贴近 `scratch/ospf-ground-300-nodes-area-test.cc` 的稀疏拓扑思想：只第一行有水平环，所有列有垂直环。

该模式的定位是验证机制能迁移到 300 节点场景，不要求三路径全部可用。边屏蔽算法下，该模式可以降级安装少于 3 条路径；只要满足 `minInstalledPaths` 并且数据面投递成功，即可 PASS。

#### 三路径冗余验证

```bash
./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example \
  --horizontalRows=15 \
  --requestedPathCount=3 \
  --strictPathCount=true \
  --minInstalledPaths=3"
```

该模式增强拓扑连通性，使每一行都有水平环。它用于验证 300 节点规模下的三路径 MR 冗余转发。

典型 PASS 指标：

- `BuildMrPaths 完整成功: 真`；
- `可用连续路径数: 3`；
- `已安装路径数: 3`；
- `副本数据包发送 = 原始数据包发送 * 3`；
- `唯一数据包投递 = 原始数据包发送`；
- `重复数据包抑制 > 0`；
- `数据包投递率 = 1.000000`；
- `数据平面副本丢失率 = 0.000000`。


#### synthetic path padding 补充验证（默认关闭）

```bash
./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example \
  --horizontalRows=1 \
  --requestedPathCount=3 \
  --strictPathCount=true \
  --minInstalledPaths=3 \
  --padMissingMrPathsWithPrimary=true"
```

该模式用于在真实路径不足时验证固定 `pathId` 管线。开启后，installer 会将 `pathId=1` 的主路径表项复制到缺失的 `pathId`，并在输出中明确标记 synthetic path，例如：

```text
pathId=3 synthetic duplicate of pathId=1
realDistinctPathCount=2
syntheticPathCount=1
```

该模式默认关闭。它只证明 `pathId=1/2/3` 的安装、复制、转发和去重管线可以在固定路径数下运行；不证明真实多路径、链路不相交、节点不相交或故障容忍能力，也不应作为 strict 三路径冗余结论。真实三路径冗余结论仍应引用 `horizontalRows=15` 且 `padMissingMrPathsWithPrimary=false` 的实验。

### OSPF 辅助 MR-RSVP 当前能力边界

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

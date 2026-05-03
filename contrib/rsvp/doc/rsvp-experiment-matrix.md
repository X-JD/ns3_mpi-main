# RSVP 实验矩阵与验证指南

## 项目目标

当前在 `ns-3.40` 中的目标是实现一个简化版 RSVP 工作流，并在 `contrib/ospf` 的自定义 OSPF 路由之上进行验证。

当前验证范围聚焦于 20x15 = 300 节点地面拓扑：
- PATH 沿 OSPF 计算出的路由前进。
- RESV 沿 `PathState.previousHop` 返回。
- 逐跳、逐接口准入控制。
- `PathTear` / 超时清理行为。
- 逐跳受保护 QoS 数据转发。
- 在 smoke 级别场景中，受保护流吞吐量接近预留带宽。
- 在现有单 forwarder baseline 中，best-effort 仍能获得服务。

另请参见：
- `rsvp-multihop-data-plane-design.md`

## 核心例程

1. `rsvp-minimal-example`
- 目的：最小 RSVP 控制平面 baseline 健全性检查。
- 适合快速 bring-up 验证。

2. `rsvp-qos-congestion-example`
- 目的：单 forwarder token bucket QoS 数据平面验证。
- 验证 `reserved = 200 Kbps`、`protected offered = 400 Kbps`，受保护吞吐量约为 `190-200 Kbps`。
- 验证 best-effort 仍能获得服务。
- 验证 teardown 后受保护会话释放。
- 注意：这是单 forwarder，不是 OSPF 多跳场景。

3. `rsvp-ospf-ground-control-example`
- 目的：RSVP + 自定义 OSPF 控制平面验证。
- 支持 `fullGround300`。
- 支持单会话。
- 支持顺序和并发多会话。
- 支持共享瓶颈准入拒绝。
- 不验证 UDP QoS 吞吐量。

4. `rsvp-ospf-hop-by-hop-qos-example`
- 目的：RSVP + OSPF + 逐跳 `RsvpQosForwarder` 数据平面验证。
- 支持 4 节点小拓扑。
- 支持 `fullGround300` 单流。
- 支持 `fullGround300` 顺序多会话数据平面。
- 支持 `fullGround300` 并发 smoke 数据平面。
- 支持 `concurrentLoadMode=smoke|stress`。
- 当前 stress 模式主要用于有界稳定性/清理验证；吞吐量可能无法达到目标。

## 面向论文的独立例程

以下面向论文的入口现在都是独立仿真程序（不是 runtime wrapper，也没有通过 `std::system("./ns3 run ...")` 委托执行）：
- `rsvp-ospf-control-plane-example`
- `rsvp-ospf-hop-by-hop-forwarding-example`
- `rsvp-ground300-bounded-stress-example`

## 推荐命令

### 构建目标

```bash
cmake --build build --target rsvp-qos-congestion-example -j1
cmake --build build --target rsvp-ospf-ground-control-example -j1
cmake --build build --target rsvp-ospf-hop-by-hop-qos-example -j1
```

### A. 单 forwarder QoS baseline

```bash
./ns3 run rsvp-qos-congestion-example
```

预期：
- `Snapshot B Total reserved bandwidth: 200 Kbps`
- 受保护吞吐量约为 `190-200 Kbps`
- best-effort 吞吐量 `> 0`
- teardown 后：`reserved = 0`
- 总体结果：PASS

### B. 300 节点控制平面单会话

```bash
./ns3 run "rsvp-ospf-ground-control-example --fullGround300=true --enableRouteDump=false --enableLsdbDump=false"
```

预期：
- 找到 OSPF 路径
- RSVP PATH 到达接收端
- RESV 返回发送端
- 安装逐接口预留
- `PathTear` 清理 PASS

### C. 300 节点控制平面并发多会话

```bash
./ns3 run "rsvp-ospf-ground-control-example --fullGround300=true --multiSession=true --concurrentSessions=true --numSessions=10 --sessionPattern=column-pairs --enableRouteDump=false --enableLsdbDump=false"
```

预期：
- Route found `10/10`
- RESV established `10/10`
- cleanup `10/10`

### D. 300 节点控制平面共享瓶颈拒绝

```bash
./ns3 run "rsvp-ospf-ground-control-example --fullGround300=true --multiSession=true --concurrentSessions=true --numSessions=10 --sessionPattern=shared-bottleneck --perSessionRequestedKbps=200 --multiSessionInterfaceCapacityKbps=300 --expectAdmissionRejects=true --enableRouteDump=false --enableLsdbDump=false"
```

预期：
- admission rejects `> 0`
- over-reserved interfaces `= 0`
- 被拒绝的会话未建立
- cleanup PASS

### E. 300 节点逐跳 QoS 单流

```bash
./ns3 run "rsvp-ospf-hop-by-hop-qos-example --fullGround300=true --enableRouteDump=false --enableLsdbDump=false --enableBestEffort=false"
```

预期：
- 找到 OSPF 路径
- 安装路径上的 forwarder
- 接收端受保护字节数 `> 0`
- 受保护吞吐量接近预留值
- `PathTear` 清理 PASS

### F. 300 节点顺序多会话数据平面

```bash
./ns3 run "rsvp-ospf-hop-by-hop-qos-example --fullGround300=true --multiSessionDataPlane=true --numDataSessions=5 --dataSessionPattern=column-pairs --enableRouteDump=false --enableLsdbDump=false --enableBestEffort=false"
```

预期：
- Route found `5/5`
- Reservation established `5/5`
- 接收端收到受保护数据包 `5/5`
- 吞吐量接近预留值 `5/5`
- teardown clean `5/5`

### G. 300 节点并发 smoke 数据平面

```bash
./ns3 run "rsvp-ospf-hop-by-hop-qos-example --fullGround300=true --multiSessionDataPlane=true --concurrentDataPlane=true --numDataSessions=3 --dataSessionPattern=fixed-path-repeat --perSessionReservedKbps=100 --perSessionProtectedOfferedKbps=200 --enableRouteDump=false --enableLsdbDump=false --enableBestEffort=false"
```

预期：
- Mode: `smoke`
- effective offered rate 被限制到预留速率
- 聚合吞吐量约为 `300 Kbps`
- teardown clean `3/3`

### H. 300 节点有界 stress 数据平面

```bash
./ns3 run rsvp-ground300-bounded-stress-example
```

预期：
- Mode: `stress`
- offered `> reserved`
- 场景应在有界时间线内完成
- 接收端受保护字节数 `> 0`
- teardown clean `3/3`
- 最终结果：`PASS`（状态稳定性）
- 吞吐量可能为 WARN；除非接近目标，否则不要报告为吞吐量 PASS

## 实验矩阵

| 实验 | 例程 | 主要目的 | 拓扑 | 会话 | 数据平面？ | 预期结果 | 当前状态 | 备注 / 限制 |
|---|---|---|---|---|---|---|---|---|
| 单 forwarder token bucket baseline | `rsvp-qos-congestion-example` | baseline token-bucket QoS 语义 | 单 forwarder 路径 | 1 | 是 | 受保护接近 200 Kbps，best-effort > 0，teardown 释放 | PASS | 非 OSPF 多跳 |
| 300 节点控制平面单会话 | `rsvp-ospf-ground-control-example` | OSPF 上的 PATH/RESV/PATHTEAR/timeout 控制平面 | fullGround300 | 1 | 否 | 找到路由，安装预留，清理 PASS | PASS | 不评估吞吐量 |
| 300 节点控制平面并发会话 | `rsvp-ospf-ground-control-example` | 并发多会话控制平面稳定性 | fullGround300 | 10 concurrent | 否 | 路由和 RESV 建立 10/10，清理 10/10 | PASS | 仅控制平面 |
| 300 节点共享瓶颈准入拒绝 | `rsvp-ospf-ground-control-example` | 受限接口容量下的准入拒绝正确性 | fullGround300 | 10 concurrent | 否 | rejects > 0，无 over-reserve，被拒绝会话未建立 | PASS | 仅控制平面 |
| 4 节点逐跳 QoS | `rsvp-ospf-hop-by-hop-qos-example` | 小拓扑端到端逐跳转发健全性 | 4-node | 1 | 是 | protected bytes > 0，吞吐量接近预留值，清理 PASS | PASS | Smoke 级功能验证 |
| 300 节点逐跳 QoS 单流 | `rsvp-ospf-hop-by-hop-qos-example` | fullGround300 上的端到端单流逐跳 | fullGround300 | 1 | 是 | protected bytes > 0，吞吐量接近预留值，清理 PASS | PASS | Smoke 级吞吐量目标 |
| 300 节点顺序多会话数据平面 | `rsvp-ospf-hop-by-hop-qos-example` | 顺序多会话数据平面验证 | fullGround300 | 5 sequential | 是 | route/reservation/traffic/teardown 全部 5/5 | PASS | Smoke 级，不是大规模性能 |
| 300 节点并发 smoke 数据平面 | `rsvp-ospf-hop-by-hop-qos-example` | 并发受保护会话共存与聚合转发 | fullGround300 | 3 concurrent | 是 | smoke clamp 生效，聚合接近 300 Kbps，清理 3/3 | PASS | 功能 PASS，不是过载行为 |
| 300 节点有界 stress 数据平面 | `rsvp-ground300-bounded-stress-example` | 有界过载与状态稳定性观察 | fullGround300 | 3 concurrent | 是 | route/reservation/protected delivery/cleanup 通过；吞吐量可能 WARN | PASS（稳定性），默认不算吞吐量 PASS | 不要声称已达到吞吐量目标 |



## OSPF 辅助 MR-RSVP 实验矩阵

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
```

### OSPF 辅助 MR-RSVP example 总览

| 实验 | 例程 | 验证目标 | 推荐命令 | 关键 PASS 指标 | 当前状态 | 边界 |
|---|---|---|---|---|---|---|
| 机制拆分验证 | `rsvp-ospf-mr-redundant-forwarding-example` | 手动调用 OSPF MR path table + installer，验证 pathId 严格逐跳转发、三副本发送和接收端去重 | `./ns3 run rsvp-ospf-mr-redundant-forwarding-example` | `installedPaths=3`，`replicaTx=originalTx*3`，`uniqueRx=originalTx`，`duplicateRx>0` | PASS | 由 example 手动触发安装，不验证 Resv established 自动接入 |
| 控制面自动安装 | `rsvp-ospf-mr-control-plane-install-example` | 验证 sender 收到 base Resv 后，`RsvpApp` 自动触发 MR path install | `./ns3 run rsvp-ospf-mr-control-plane-install-example` | `sender received Resv=true`，`HasEstablishedReservation=true`，`installedPathIds=1,2,3`，`replicaTx=originalTx*installedPathCount` | PASS | 不验证 teardown 清理和重装 |
| teardown cleanup | `rsvp-ospf-mr-control-plane-teardown-example` | 验证 PathTear / ResvTear 后清理 MR pathId 与 childSessionId 状态 | `./ns3 run rsvp-ospf-mr-control-plane-teardown-example` | `installedPathIds(after tear)=<empty>`，`forwarder MR path residual=false`，`child protected residual=false`，`child receiver residual=false` | PASS | 不验证路径重算 |
| explicit reinstall | `rsvp-ospf-mr-control-plane-reinstall-example` | 验证显式调用 `ReinstallMrPathsForSession(baseSessionId,mrGroupId)` 后先清理旧状态，再安装新路径 | `./ns3 run rsvp-ospf-mr-control-plane-reinstall-example` | `first installedPathIds=1,2,3`，`second installedPathIds=1,2`，旧 `pathId=3` 状态被清理，`replicaTx=originalTx*2` | PASS | 重装是显式 API 触发，不是自动故障恢复 |
| Ground300 稀疏拓扑迁移 | `rsvp-ospf-ground300-mr-redundant-forwarding-example` | 在复刻 scratch 稀疏拓扑思想的 300 节点场景中验证 MR 数据面可迁移 | `./ns3 run "rsvp-ospf-ground300-mr-redundant-forwarding-example --horizontalRows=1 --requestedPathCount=3 --strictPathCount=false --minInstalledPaths=1"` | 至少安装 1 条路径，`uniqueRx>0`，`packet delivery ratio >= 0.90` | PASS | 稀疏拓扑通常只能降级生成少于 3 条路径；不作为三路径冗余证明 |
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

## Smoke 与 Stress 模式

Smoke：
- 用于快速且稳定的功能闭环。
- 并发 smoke 会将有效 offered rate 限制到 reserved rate。
- 适合回归检查。
- 可以报告为功能 PASS。

Stress：
- 保持 offered rate 高于 reserved rate。
- 用于观察过载/性能行为。
- 可能运行更慢。
- 有界 stress 通过限制时长/数据包预算来强制完成。
- 当前有界 stress 验证状态稳定性和清理，但吞吐量可能仍低于目标。
- 低吞吐量的有界 stress 不能标记为 QoS 吞吐量 PASS。

## 当前限制

1. `RsvpQosForwarder` 仍然是应用层逐跳 forwarder，不是 QueueDisc/NetDevice 级 QoS。
2. best-effort 逐跳路径尚未完整实现；在某些例程中，best-effort 使用固定转发或被禁用。
3. 并发 smoke 不验证 offered `> reserved` 时的过载 token-bucket 行为。
4. 有界 stress 可以完成，但吞吐量可能低于目标。
5. 尚未评估逐会话公平性。
6. FullGround300 多会话数据平面仍是 smoke 级验证，不是大规模性能基准测试。
7. 300 节点运行通常出于实用性考虑禁用完整 route/LSDB dump。
8. OSPF 路由变化和链路故障重路由尚未纳入最终数据平面验证。

## 安全结论

以下结论目前是安全的：
- RSVP 控制平面可以在 300 节点拓扑中沿自定义 OSPF 路径建立和释放预留。
- PATH / RESV / `PathTear` / 超时机制可在多跳场景中工作。
- 逐接口准入控制可以接受和拒绝预留。
- 共享瓶颈场景可以触发准入拒绝且不会过度预留。
- 应用层逐跳 `RsvpQosForwarder` 可以跨多跳传递受保护的带标签流。
- 在单流和顺序多会话数据平面 smoke 中，受保护吞吐量可以保持接近预留带宽。
- 并发 smoke 验证多个受保护会话的共存与聚合转发；stress 吞吐量仍需优化。

以下说法在当前阶段并不安全：
- 声称已经实现真实路由器 QueueDisc/IntServ 数据平面。
- 声称 best-effort 已经完整逐跳化。
- 声称并发 stress 过载吞吐量已经达到目标。
- 声称已在链路故障 / OSPF 重路由下验证 RSVP 自动迁移。
- 声称已验证逐会话公平性。

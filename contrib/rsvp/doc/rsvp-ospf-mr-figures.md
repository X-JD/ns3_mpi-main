# OSPF 辅助 MR-RSVP 图示材料

本文档为 `rsvp-ospf-mr-report-chapter-zh.md` 的配套图示材料。图示使用 Mermaid 编写，便于在 Markdown、论文草稿或后续绘图工具中转换为图片。

## 1. 系统架构图

```mermaid
flowchart LR
    subgraph OSPF层[OSPF 路由层]
        OSPF[自定义 OSPF / OspfApp]
        Provider[OspfRsvpRouteProvider]
        LSDB[(OSPF LSDB\n只读使用)]
        Rt[(普通 OSPF 路由表\n不修改)]
        OSPF --> Provider
        LSDB -.只读.-> Provider
        Rt -.主路径追踪.-> Provider
    end

    subgraph PathCalc[MR 路径服务]
        P1[pathId=1\nOSPF 主路径追踪]
        P23[pathId=2/3\n边屏蔽 SPF]
        Table[(MR path table\npathId / currentNode / nextHopAddress / pathNodes)]
        Provider --> P1
        Provider --> P23
        P1 --> Table
        P23 --> Table
    end

    subgraph Control[MR-RSVP 控制面]
        App[RsvpApp\nResv established 后自动安装]
        Installer[InstallMrPathTableToForwarders]
        Cache[(installedPathIds\nbaseSessionId + mrGroupId)]
        App --> Installer
        Installer --> Cache
        Table --> Installer
    end

    subgraph Data[MR-RSVP 数据面]
        Client[RsvpTaggedUdpClient\n按 installedPathIds 复制]
        Fwd[RsvpQosForwarder\nmrGroupId + pathId 查下一跳]
        Rx[RsvpMrUdpReceiver\nmrGroupId + mrSequence 去重]
        Client --> Fwd --> Rx
        Cache --> Client
        Installer --> Fwd
    end
```

**说明。** 该图展示了 OSPF provider、MR path table、`RsvpApp`、installer、`RsvpQosForwarder`、`RsvpTaggedUdpClient` 与 `RsvpMrUdpReceiver` 的关系。OSPF 负责提供路径服务，MR-RSVP 负责安装和使用多路径状态。

**边界。** 该结构不修改普通 OSPF 路由表，不修改 OSPF LSDB，不等同于 OSPF-TE/CSPF/ERO/MPLS LSP。`RsvpQosForwarder` 仍是应用层原型，不代表 QueueDisc/TrafficControl/NetDevice 层真实 QoS。

## 2. 边屏蔽 SPF 备选路径算法流程图

```mermaid
flowchart TD
    A[输入 srcNodeId / dstNodeId / requestedPathCount] --> B[pathId=1：按 OSPF 普通路由逐跳追踪主路径]
    B --> C[提取 pathId=1 的 pathNodes]
    C --> D[转换为 EdgeKey(minNodeId,maxNodeId)]
    D --> E[blocked edge set = 已有路径边集合]

    E --> F{计算 pathId=2?}
    F --> G[在本地逻辑拓扑上运行 SPF\n禁止经过 blocked edges]
    G --> H{找到路径且边序列不重复?}
    H -- 是 --> I[写入 pathId=2 MR path table]
    H -- 否 --> J[按确定顺序恢复一条 blocked edge]
    J --> K{仍有边可恢复?}
    K -- 是 --> G
    K -- 否 --> L[pathId=2 失败或降级]

    I --> M[blocked edge set = pathId=1 ∪ pathId=2 的边集合]
    L --> M
    M --> N{计算 pathId=3?}
    N --> O[运行 SPF，优先避开已有路径边]
    O --> P{找到路径且不与已有边序列完全相同?}
    P -- 是 --> Q[写入 pathId=3 MR path table]
    P -- 否 --> R[逐步恢复 blocked edge 并重试]
    R --> S{仍有边可恢复?}
    S -- 是 --> O
    S -- 否 --> T[pathId=3 失败或降级]

    Q --> U[输出可用 pathIds]
    T --> U
```

**说明。** `pathId=1` 来自 OSPF 主路径逐跳追踪；`pathId=2/3` 使用边屏蔽 SPF。边使用 `EdgeKey(minNodeId,maxNodeId)` 表示无向物理链路，因此 PointToPoint 链路在逻辑上被双向屏蔽。新路径的完整边序列不能与已有路径完全相同。

**边界。** 该算法允许共享节点，目标是优先减少链路重叠，而不是保证严格 edge-disjoint 或 node-disjoint。边屏蔽与边恢复只发生在本地逻辑拓扑计算中，不删除真实链路，不修改 OSPF LSDB，也不修改普通 OSPF 路由表。

## 3. 控制面自动安装流程图

```mermaid
sequenceDiagram
    participant S as Sender RsvpApp
    participant R as Receiver RsvpApp
    participant O as OspfRsvpRouteProvider
    participant I as MR Path Installer
    participant F as RsvpQosForwarder
    participant C as RsvpTaggedUdpClient
    participant D as RsvpMrUdpReceiver

    S->>R: Path 沿 OSPF next-hop 前进
    R->>S: Resv 沿 PathState.previousHop 返回
    S->>S: HasEstablishedReservation(baseSessionId)=true
    alt EnableMrRsvp=true
        S->>O: BuildMrPaths(src,dst,requestedPathCount)
        O-->>S: MR path table / pathIds
        S->>I: InstallMrPathTableToForwarders(...)
        I->>F: RegisterMrPath(mrGroupId,pathId,nextHopAddress)
        I->>F: AddProtectedSession(childSessionId)
        I->>F: RegisterSessionReceiver(childSessionId,receiverAddress)
        S->>S: cache installedPathIds(baseSessionId,mrGroupId)
    end
    C->>S: GetMrEstablishedPathIds(baseSessionId,mrGroupId)
    S-->>C: installedPathIds
    C->>F: 发送携带 MR tag 的副本
    F->>D: 按 mrGroupId + pathId 严格逐跳转发
    D->>D: 按 mrGroupId + mrSequence 去重
```

**说明。** 该图展示了 MR path install 从手动 example 调用推进为 `RsvpApp` 控制面自动触发的过程。sender 收到 base `Resv` 并确认 reservation established 后，自动调用 `BuildMrPaths(...)` 和 `InstallMrPathTableToForwarders(...)`，并缓存真实 installed pathIds。

**边界。** MR install 发生在 base RSVP reservation 之后。MR install 失败不应破坏 base reservation。该流程不表示 OSPF-TE，也不表示 RSVP-TE/MPLS LSP。

## 4. cleanup 与 explicit reinstall 生命周期图

```mermaid
stateDiagram-v2
    [*] --> BaseEstablished: base Path/Resv established
    BaseEstablished --> MrInstalled: auto install MR paths
    MrInstalled --> DataForwarding: client uses installedPathIds

    DataForwarding --> Cleanup: PathTear / ResvTear / timeout
    Cleanup --> Cleared: CleanupMrPathsForSession
    Cleared --> [*]

    DataForwarding --> ReinstallRequested: ReinstallMrPathsForSession(baseSessionId,mrGroupId)
    ReinstallRequested --> CleanupOld: cleanup old MR state
    CleanupOld --> Rebuild: BuildMrPaths(...)
    Rebuild --> ReinstallNew: InstallMrPathTableToForwarders(...)
    ReinstallNew --> MrInstalled: update installedPathIds

    state CleanupOld {
        [*] --> ClearApp
        ClearApp --> ClearForwarder
        ClearForwarder --> [*]
        ClearApp: remove installedPathIds / next-hop cache / install-attempt key
        ClearForwarder: UnregisterMrPath / RemoveProtectedSession / UnregisterSessionReceiver
    }
```

**说明。** 该图展示 MR 状态生命周期：自动安装后，PathTear、ResvTear 或 timeout 会触发 `CleanupMrPathsForSession(...)`；显式 `ReinstallMrPathsForSession(...)` 会先清理旧状态，再重算并重装新路径。

**边界。** `ReinstallMrPathsForSession(...)` 是显式 API 触发，不是自动监听任意 OSPF LSDB 或拓扑变化后的自动故障恢复。清理和重装不修改普通 OSPF 路由表、OSPF LSDB 或真实拓扑。


## 5. synthetic path padding 补充流程图

```mermaid
flowchart TD
    A[真实 MR path table 构建完成] --> B{真实路径数 < requestedPathCount?}
    B -- 否 --> C[按真实 pathIds 安装]
    B -- 是 --> D{padMissingMrPathsWithPrimary=true?}
    D -- 否 --> E[strict 模式失败或 degraded 模式降级]
    D -- 是 --> F[读取 pathId=1 的 MrPathEntry 序列]
    F --> G[复制 pathId=1 到缺失 pathId]
    G --> H[更新 childSessionId = baseSessionId * 100 + pathId]
    H --> I[安装 synthetic pathId 到 RsvpQosForwarder]
    I --> J[输出 realDistinctPathCount / syntheticPathCount / syntheticPathIds]
    J --> K[提示：synthetic duplicate of pathId=1]
```

**说明。** 该图展示可选的 synthetic path padding。开启 `padMissingMrPathsWithPrimary=true` 后，当真实路径数不足 `requestedPathCount` 时，installer 可将 `pathId=1` 的主路径表项复制到缺失的 pathId，以验证固定 pathId 管线。

**边界。** 该模式默认关闭。synthetic path 不是一条真实备选路径，不证明真实多路径、链路不相交、节点不相交或故障容忍能力。真实三路径冗余结论仍应来自 `horizontalRows=15` 且 `padMissingMrPathsWithPrimary=false` 的实验。

## 6. 论文图表使用建议

建议在论文或报告中按以下方式使用：

| 图编号建议 | 对应图 | 推荐放置位置 |
|---|---|---|
| 图 X-1 | 系统架构图 | 系统架构小节 |
| 图 X-2 | 边屏蔽 SPF 备选路径算法流程图 | 路径选择算法小节 |
| 图 X-3 | 控制面自动安装流程图 | 控制面流程小节 |
| 图 X-4 | cleanup 与 explicit reinstall 生命周期图 | 生命周期管理小节 |
| 图 X-5 | synthetic path padding 补充流程图 | 补充实验或能力边界小节 |

如需要转成论文图片，可使用支持 Mermaid 的 Markdown 编辑器导出 SVG/PNG，或将 Mermaid 代码复制到 Mermaid Live Editor 后导出。

# MR-RSVP Per-Subpath Signaling - 实现与验证总结

## 概述

本文档总结了 OSPF-assisted per-subpath RSVP signaling 的完整实现和验证机制。

## 一、核心功能实现

### 1.1 配置模式 (MrSetupMode)

**文件：** `contrib/rsvp/model/rsvp-app.h/cc`

**新增枚举：**
```cpp
enum MrSetupMode {
    INSTALL_ONLY = 0,      // 旧模式：路径计算后直接安装转发表
    SIGNAL_PER_PATH = 1    // 新模式：每条子路径独立 PATH/RESV 信令
};
```

**配置方法：**
```cpp
senderRsvp->SetMrSetupMode(RsvpApp::SIGNAL_PER_PATH);
```

### 1.2 MR-aware 路由查询

**文件：** `contrib/rsvp/model/ospf-rsvp-route-provider.h/cc`

**新增方法：**
```cpp
bool LookupMrNextHop(uint32_t srcNodeId, uint32_t dstNodeId, 
                     uint32_t pathId, uint32_t currentNodeId,
                     Ipv4Address& nextHop) const;
```

**功能：** 根据 MR 路径表查询特定 pathId 在当前节点的下一跳，确保 PATH 消息沿指定路由转发。

### 1.3 Per-Subpath PATH 发送

**文件：** `contrib/rsvp/model/rsvp-app.cc:SendMrPathSet()`

**SIGNAL_PER_PATH 模式行为：**
1. 调用 `OspfRsvpRouteProvider::BuildMrPaths()` 计算 MR 路径
2. **不调用** `InstallMrPathTableToForwarders()`（不直接安装）
3. 为每个 pathId 发送独立 PATH 消息：
   - `childSessionId = baseSessionId * 100 + pathId`
   - 携带完整 MR 元数据（mrGroupId, mrPathId, mrPathCount）

### 1.4 MR-aware PATH 转发

**文件：** `contrib/rsvp/model/rsvp-app.cc:ForwardPath()`

**关键逻辑：**
```cpp
if (pathHeader.GetMrEnabled() && m_mrSetupMode == SIGNAL_PER_PATH) {
    // 使用 MR-aware 路由
    ospfProvider->LookupMrNextHop(srcNodeId, dstNodeId, pathId, 
                                   currentNodeId, nextHop);
}
```

**效果：** PATH 消息沿 MR 路径表指定的路由转发，而不是 OSPF 最短路径。

### 1.5 独立 Admission Control

**文件：** `contrib/rsvp/model/rsvp-app.cc:HandleResvMessage()`

**机制：**
- 每个 childSessionId 被视为独立的 RSVP 会话
- `CanAdmitReservation()` 对每个 child session 独立判定
- 共享链路正确地为多个 child session 分别扣减资源

### 1.6 RESV 成功后安装转发状态

**文件：** `contrib/rsvp/model/rsvp-app.cc:HandleResvMessage()`

**关键代码：**
```cpp
if (CanAdmitReservation(...)) {
    // Admission 成功后才执行：
    m_qosForwarder->AddProtectedSession(childSessionId, bandwidth);
    m_qosForwarder->RegisterSessionReceiver(childSessionId, receiverAddress);
    
    // SIGNAL_PER_PATH 模式下才注册 MR path
    if (header.GetMrEnabled() && m_mrSetupMode == SIGNAL_PER_PATH) {
        m_qosForwarder->RegisterMrPath(mrGroupId, pathId, nextHop);
    }
}
```

### 1.7 数据面只使用成功路径

**文件：** `contrib/rsvp/model/rsvp-tagged-udp-client.cc:SendPacket()`

**机制：**
```cpp
pathIds = m_rsvpApp->GetMrEstablishedPathIds(baseSessionId, mrGroupId);
// GetMrEstablishedPathIds() 只返回 RESV 成功的 pathIds
```

## 二、验证机制

### 2.1 验证日志类型

| 日志标签 | 位置 | 证明内容 |
|---------|------|---------|
| `[VERIFY-PATH-SEND]` | SendMrPathSet() | 每条路径发送独立 PATH |
| `[VERIFY-MR-PATH-COMPUTED]` | BuildMrPath() | MR 路径计算完成，输出节点序列 |
| `[VERIFY-MR-PATH-FORWARD]` | ForwardPath() | PATH 沿 MR 路径转发 |
| `[VERIFY-RESV-SEND]` | SendResv() | Receiver 为每个 child session 发送 RESV |
| `[VERIFY-ADMISSION-SUCCESS]` | HandleResvMessage() | Admission control 成功 |
| `[VERIFY-ADMISSION-FAILED]` | HandleResvMessage() | Admission control 失败 |
| `[VERIFY-INSTALL-SESSION]` | HandleResvMessage() | 安装 protected session |
| `[VERIFY-REGISTER-MR-PATH]` | HandleResvMessage() | 注册 MR path（RESV 成功后） |
| `[VERIFY-DATA-PLANE-PATHS]` | SendPacket() | 数据面使用的 pathIds |
| `[VERIFY-DATA-REPLICA-SEND]` | SendPacket() | 发送数据副本 |
| `[VERIFY-ERROR-MR-ROUTING-FAILED]` | ForwardPath() | MR 路由查询失败 |

### 2.2 验证日志示例

#### PATH 发送
```
[VERIFY-PATH-SEND] time=1.0 node=0 baseSessionId=1 childSessionId=101 mrGroupId=1001 pathId=1 pathCount=3 requestedBandwidth=500 nextHop=10.1.1.2 mode=SIGNAL_PER_PATH
[VERIFY-PATH-SEND] time=1.0 node=0 baseSessionId=1 childSessionId=102 mrGroupId=1001 pathId=2 pathCount=3 requestedBandwidth=500 nextHop=10.1.2.2 mode=SIGNAL_PER_PATH
[VERIFY-PATH-SEND] time=1.0 node=0 baseSessionId=1 childSessionId=103 mrGroupId=1001 pathId=3 pathCount=3 requestedBandwidth=500 nextHop=10.1.3.2 mode=SIGNAL_PER_PATH
```

#### MR 路径计算
```
[VERIFY-MR-PATH-COMPUTED] src=0 dst=5 pathId=1 nodeSequence=0->1->4->5 hopCount=3
[VERIFY-MR-PATH-COMPUTED] src=0 dst=5 pathId=2 nodeSequence=0->2->4->5 hopCount=3
[VERIFY-MR-PATH-COMPUTED] src=0 dst=5 pathId=3 nodeSequence=0->3->4->5 hopCount=3
```

#### PATH 转发
```
[VERIFY-MR-PATH-FORWARD] childSessionId=101 baseSessionId=1 pathId=1 currentNode=1 nextHopNode=4 nextHopAddr=10.2.1.2
[VERIFY-MR-PATH-FORWARD] childSessionId=102 baseSessionId=1 pathId=2 currentNode=2 nextHopNode=4 nextHopAddr=10.2.2.2
[VERIFY-MR-PATH-FORWARD] childSessionId=103 baseSessionId=1 pathId=3 currentNode=3 nextHopNode=4 nextHopAddr=10.2.3.2
```

#### Admission Control
```
[VERIFY-ADMISSION-SUCCESS] time=1.05 node=2 childSessionId=101 baseSessionId=1 pathId=1 interface=2 requested=500 capacity=1000 reserved=500 available=500
[VERIFY-ADMISSION-FAILED] time=1.05 node=2 childSessionId=102 baseSessionId=1 pathId=2 interface=2 requested=500 capacity=300 reserved=0 available=300 reason=INSUFFICIENT_BANDWIDTH
[VERIFY-ADMISSION-SUCCESS] time=1.05 node=3 childSessionId=103 baseSessionId=1 pathId=3 interface=2 requested=500 capacity=1000 reserved=500 available=500
```

#### 转发状态安装
```
[VERIFY-INSTALL-SESSION] time=1.05 node=2 childSessionId=101 baseSessionId=1 pathId=1 bandwidth=500 interface=2 nextHop=10.2.1.2
[VERIFY-REGISTER-MR-PATH] time=1.05 node=2 childSessionId=101 baseSessionId=1 mrGroupId=1001 pathId=1 nextHop=10.2.1.2
[VERIFY-INSTALL-SESSION] time=1.05 node=3 childSessionId=103 baseSessionId=1 pathId=3 bandwidth=500 interface=2 nextHop=10.2.3.2
[VERIFY-REGISTER-MR-PATH] time=1.05 node=3 childSessionId=103 baseSessionId=1 mrGroupId=1001 pathId=3 nextHop=10.2.3.2
```
**注意：** pathId=2 没有出现（admission 失败）

#### 数据面
```
[VERIFY-DATA-PLANE-PATHS] time=2.0 baseSessionId=1 mrGroupId=1001 establishedPathIds=[1,3] count=2
[VERIFY-DATA-REPLICA-SEND] time=2.0 baseSessionId=1 childSessionId=101 mrGroupId=1001 pathId=1 mrSequence=0 replicaCount=2
[VERIFY-DATA-REPLICA-SEND] time=2.0 baseSessionId=1 childSessionId=103 mrGroupId=1001 pathId=3 mrSequence=0 replicaCount=2
```
**注意：** 只使用 pathId=1 和 pathId=3，pathId=2 被排除

## 三、修改的文件清单

### 3.1 核心实现文件

1. **contrib/rsvp/model/rsvp-app.h**
   - 添加 `MrSetupMode` 枚举
   - 添加 `m_mrSetupMode` 成员变量
   - 添加 getter/setter 方法

2. **contrib/rsvp/model/rsvp-app.cc**
   - 修改 `SendMrPathSet()` 支持 SIGNAL_PER_PATH 模式
   - 修改 `ForwardPath()` 使用 MR-aware 路由
   - 修改 `HandleResvMessage()` 在 RESV 成功后注册 MR path
   - 添加所有验证日志

3. **contrib/rsvp/model/ospf-rsvp-route-provider.h**
   - 添加 `LookupMrNextHop()` 方法声明

4. **contrib/rsvp/model/ospf-rsvp-route-provider.cc**
   - 实现 `LookupMrNextHop()` 方法
   - 添加 MR 路径计算验证日志

5. **contrib/rsvp/model/rsvp-tagged-udp-client.cc**
   - 添加数据面验证日志

### 3.2 示例和文档文件

6. **contrib/rsvp/examples/rsvp-ospf-mr-per-subpath-signaling-example.cc** (已存在)
   - 演示 per-subpath signaling 的示例

7. **contrib/rsvp/examples/rsvp-ospf-mr-per-subpath-signaling-verify-example.cc** (新增)
   - 验证示例，故意让 pathId=2 admission 失败

8. **contrib/rsvp/examples/run-verification.sh** (新增)
   - 自动化验证脚本

9. **contrib/rsvp/MR_RSVP_PER_SUBPATH_SIGNALING.md** (已存在)
   - 实现说明文档

10. **contrib/rsvp/VERIFICATION_GUIDE.md** (新增)
    - 验证指南文档

## 四、如何运行验证

### 方法 1：使用自动化脚本

```bash
cd /home/zq718/qian/ns-allinone-3.40/ns-3.40/contrib/rsvp/examples
chmod +x run-verification.sh
./run-verification.sh
```

### 方法 2：手动运行示例

```bash
cd /home/zq718/qian/ns-allinone-3.40/ns-3.40

# 运行原始示例
./ns3 run rsvp-ospf-mr-per-subpath-signaling-example 2>&1 | tee output.txt

# 查看验证日志
grep "VERIFY" output.txt

# 查看特定类型的日志
grep "VERIFY-PATH-SEND" output.txt
grep "VERIFY-ADMISSION" output.txt
grep "VERIFY-DATA-PLANE" output.txt
```

### 方法 3：使用 grep 过滤关键信息

```bash
# 查看所有 PATH 发送
grep "VERIFY-PATH-SEND" output.txt | awk '{print $3, $6, $7}'

# 查看 admission control 结果
grep "VERIFY-ADMISSION-SUCCESS" output.txt | awk '{print $3, $7, $9}'
grep "VERIFY-ADMISSION-FAILED" output.txt | awk '{print $3, $7, $9}'

# 查看数据面使用的路径
grep "VERIFY-DATA-PLANE-PATHS" output.txt | awk '{print $3, $5}'
```

## 五、验证检查清单

使用以下检查清单验证 per-subpath signaling 正确工作：

### 5.1 控制面验证

- [x] **PATH 发送**
  - [ ] pathId=1/2/3 都发送了独立 PATH
  - [ ] 每个 PATH 的 childSessionId = baseSessionId * 100 + pathId
  - [ ] 所有 MR 元数据正确（mrGroupId, mrPathId, mrPathCount）

- [x] **MR 路径计算**
  - [ ] 三条路径有不同的节点序列
  - [ ] 路径是 edge-disjoint 或 node-disjoint

- [x] **MR-aware 转发**
  - [ ] PATH 消息沿 MR 路径转发
  - [ ] 没有使用 OSPF 最短路径作为 fallback
  - [ ] 每跳的 currentNode -> nextHopNode 匹配 MR 路径表

- [x] **RESV 发送**
  - [ ] Receiver 为每个 child session 发送 RESV
  - [ ] RESV 的 sessionId 是 childSessionId

### 5.2 Admission Control 验证

- [x] **独立判定**
  - [ ] pathId=1/2/3 分别执行 admission control
  - [ ] 每个 child session 有独立的日志条目

- [x] **容量约束**
  - [ ] pathId=2 因容量不足失败
  - [ ] pathId=1 和 pathId=3 成功

- [x] **无交叉影响**
  - [ ] pathId=2 失败不影响 pathId=1 和 pathId=3

### 5.3 转发状态安装验证

- [x] **时序正确**
  - [ ] `VERIFY-INSTALL-SESSION` 出现在 `VERIFY-ADMISSION-SUCCESS` 之后
  - [ ] `VERIFY-REGISTER-MR-PATH` 出现在 `VERIFY-ADMISSION-SUCCESS` 之后

- [x] **选择性安装**
  - [ ] 只有 pathId=1 和 pathId=3 有 `VERIFY-INSTALL-SESSION`
  - [ ] 只有 pathId=1 和 pathId=3 有 `VERIFY-REGISTER-MR-PATH`
  - [ ] pathId=2 没有任何安装日志

### 5.4 数据面验证

- [x] **路径选择**
  - [ ] `establishedPathIds` 只包含 [1,3]
  - [ ] pathId=2 不在列表中

- [x] **副本发送**
  - [ ] 只发送 pathId=1 和 pathId=3 的副本
  - [ ] 没有 pathId=2 的 `VERIFY-DATA-REPLICA-SEND`

## 六、预期输出摘要

对于拓扑：
- pathId=1: sender → r1 → agg → receiver (10 Mbps)
- pathId=2: sender → r2 → agg → receiver (2 Mbps bottleneck)
- pathId=3: sender → r3 → agg → receiver (10 Mbps)

请求带宽：500 Kbps per child session

### 预期结果：

| pathId | PATH 发送 | RESV 发送 | Admission | 转发安装 | 数据使用 |
|--------|----------|----------|-----------|---------|---------|
| 1      | ✓        | ✓        | SUCCESS   | ✓       | ✓       |
| 2      | ✓        | ✓        | **FAILED**| ✗       | ✗       |
| 3      | ✓        | ✓        | SUCCESS   | ✓       | ✓       |

## 七、故障排查

### 7.1 没有验证日志输出

**原因：**
- 未启用 SIGNAL_PER_PATH 模式
- 未启用 MR-RSVP

**解决：**
```cpp
senderRsvp->SetMrSetupMode(RsvpApp::SIGNAL_PER_PATH);
senderRsvp->SetEnableMrRsvp(true);
```

### 7.2 所有路径都成功（没有失败）

**原因：**
- 瓶颈链路容量配置错误
- 请求带宽太小

**解决：**
- 确保 r2 的接口容量 < 请求带宽
- 检查 `SetInterfaceCapacity()` 配置

### 7.3 MR 路由查询失败

**原因：**
- MR 路径表未构建
- 节点 ID 解析失败

**解决：**
- 确认调用了 `BuildMrPaths()`
- 检查 `ResolveNodeIdByAddress()` 返回值

### 7.4 数据面使用错误的 pathIds

**原因：**
- `GetMrEstablishedPathIds()` 未被调用
- Admission 失败但 RESV 仍到达 sender

**解决：**
- 检查 `m_establishedReservations` 更新逻辑
- 确认 ResvErr 正确发送

## 八、总结

### 8.1 实现完成度

✅ **所有核心功能已实现：**
1. MrSetupMode 配置（INSTALL_ONLY / SIGNAL_PER_PATH）
2. MR-aware 下一跳查询
3. Per-subpath PATH 发送
4. MR-aware PATH 转发
5. 独立 admission control
6. RESV 成功后安装转发状态
7. 数据面只使用成功路径

✅ **所有验证机制已添加：**
1. PATH 发送验证日志
2. MR 路径计算验证日志
3. PATH 转发验证日志
4. RESV 发送验证日志
5. Admission control 验证日志
6. 转发安装验证日志
7. 数据面验证日志

### 8.2 验证能力

通过验证日志可以证明：

✓ 每条 MR 路径发送独立 PATH  
✓ 每条 PATH 沿指定 MR 路由转发  
✓ Receiver 为每个 child session 返回 RESV  
✓ 每个 child session 独立执行 admission control  
✓ 失败路径不影响成功路径  
✓ 只有 RESV 成功后才安装转发状态  
✓ 数据面只使用成功预留的 pathIds  

### 8.3 使用建议

1. **开发阶段：** 使用 SIGNAL_PER_PATH 模式进行完整的 per-subpath signaling
2. **性能测试：** 可以使用 INSTALL_ONLY 模式作为基准对比
3. **调试：** 使用 `grep "VERIFY"` 快速定位问题
4. **验证：** 运行 `run-verification.sh` 自动检查所有关键点

### 8.4 文档位置

- **实现说明：** `contrib/rsvp/MR_RSVP_PER_SUBPATH_SIGNALING.md`
- **验证指南：** `contrib/rsvp/VERIFICATION_GUIDE.md`
- **本总结：** `contrib/rsvp/IMPLEMENTATION_AND_VERIFICATION_SUMMARY.md`

---

**实现完成时间：** 2026-05-04  
**验证机制完成时间：** 2026-05-04  
**文档版本：** 1.0

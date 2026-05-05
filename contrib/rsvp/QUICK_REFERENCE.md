# MR-RSVP Per-Subpath Signaling - 快速参考

## 验证日志快速查询

### 查看所有验证日志
```bash
./ns3 run <example> 2>&1 | grep "VERIFY"
```

### 按类型查看

```bash
# 1. PATH 发送
grep "VERIFY-PATH-SEND" output.txt

# 2. MR 路径计算
grep "VERIFY-MR-PATH-COMPUTED" output.txt

# 3. PATH 转发
grep "VERIFY-MR-PATH-FORWARD" output.txt

# 4. RESV 发送
grep "VERIFY-RESV-SEND" output.txt

# 5. Admission 成功
grep "VERIFY-ADMISSION-SUCCESS" output.txt

# 6. Admission 失败
grep "VERIFY-ADMISSION-FAILED" output.txt

# 7. 转发安装
grep "VERIFY-INSTALL-SESSION" output.txt
grep "VERIFY-REGISTER-MR-PATH" output.txt

# 8. 数据面
grep "VERIFY-DATA-PLANE-PATHS" output.txt
grep "VERIFY-DATA-REPLICA-SEND" output.txt

# 9. 错误
grep "VERIFY-ERROR" output.txt
```

## 验证检查点

### ✓ 每条路径发送独立 PATH
```bash
grep "VERIFY-PATH-SEND" output.txt | wc -l
# 应该 = pathCount (例如 3)
```

### ✓ 每条路径有不同的路由
```bash
grep "VERIFY-MR-PATH-COMPUTED" output.txt | awk '{print $5}'
# 应该看到不同的 nodeSequence
```

### ✓ PATH 沿 MR 路径转发
```bash
grep "VERIFY-MR-PATH-FORWARD" output.txt | head -10
# 检查 currentNode -> nextHopNode 是否匹配 MR 路径
```

### ✓ 独立 admission control
```bash
# 成功的路径
grep "VERIFY-ADMISSION-SUCCESS" output.txt | awk '{print $7}' | sort -u

# 失败的路径
grep "VERIFY-ADMISSION-FAILED" output.txt | awk '{print $7}' | sort -u
```

### ✓ 只有成功路径安装转发
```bash
# 查看哪些 pathId 安装了转发
grep "VERIFY-REGISTER-MR-PATH" output.txt | awk '{print $9}'
# 应该只包含 admission 成功的 pathId
```

### ✓ 数据面只使用成功路径
```bash
grep "VERIFY-DATA-PLANE-PATHS" output.txt | head -1
# establishedPathIds 应该只包含 admission 成功的 pathId
```

## 预期输出模式

### 正常流程（pathId=1 成功）

```
[VERIFY-PATH-SEND] ... pathId=1 childSessionId=101 ...
[VERIFY-MR-PATH-COMPUTED] ... pathId=1 nodeSequence=0->1->4->5 ...
[VERIFY-MR-PATH-FORWARD] ... pathId=1 currentNode=1 nextHopNode=4 ...
[VERIFY-RESV-SEND] ... pathId=1 childSessionId=101 ...
[VERIFY-ADMISSION-SUCCESS] ... pathId=1 ... requested=500 available=500 ...
[VERIFY-INSTALL-SESSION] ... pathId=1 childSessionId=101 ...
[VERIFY-REGISTER-MR-PATH] ... pathId=1 mrGroupId=1001 ...
[VERIFY-DATA-PLANE-PATHS] ... establishedPathIds=[1,...] ...
[VERIFY-DATA-REPLICA-SEND] ... pathId=1 childSessionId=101 ...
```

### 失败流程（pathId=2 失败）

```
[VERIFY-PATH-SEND] ... pathId=2 childSessionId=102 ...
[VERIFY-MR-PATH-COMPUTED] ... pathId=2 nodeSequence=0->2->4->5 ...
[VERIFY-MR-PATH-FORWARD] ... pathId=2 currentNode=2 nextHopNode=4 ...
[VERIFY-RESV-SEND] ... pathId=2 childSessionId=102 ...
[VERIFY-ADMISSION-FAILED] ... pathId=2 ... requested=500 available=300 reason=INSUFFICIENT_BANDWIDTH
# 注意：没有 VERIFY-INSTALL-SESSION
# 注意：没有 VERIFY-REGISTER-MR-PATH
# 注意：establishedPathIds 不包含 2
# 注意：没有 pathId=2 的 VERIFY-DATA-REPLICA-SEND
```

## 常见问题快速诊断

### 问题：没有验证日志

**检查：**
```bash
# 1. 检查是否启用 SIGNAL_PER_PATH
grep "mode=SIGNAL_PER_PATH" output.txt

# 2. 检查是否启用 MR-RSVP
grep "EnableMrRsvp" <your-example>.cc
```

### 问题：所有路径都成功

**检查：**
```bash
# 1. 查看 admission 结果
grep "VERIFY-ADMISSION" output.txt | grep "pathId=2"

# 2. 检查容量配置
grep "capacity=" output.txt | grep "pathId=2"
```

### 问题：数据面使用错误路径

**检查：**
```bash
# 1. 查看建立的路径
grep "VERIFY-DATA-PLANE-PATHS" output.txt

# 2. 查看实际发送的副本
grep "VERIFY-DATA-REPLICA-SEND" output.txt | awk '{print $9}' | sort -u
```

## 文档位置

| 文档 | 路径 | 用途 |
|------|------|------|
| 实现说明 | `contrib/rsvp/MR_RSVP_PER_SUBPATH_SIGNALING.md` | 详细实现文档 |
| 验证指南 | `contrib/rsvp/VERIFICATION_GUIDE.md` | 完整验证说明 |
| 实现总结 | `contrib/rsvp/IMPLEMENTATION_AND_VERIFICATION_SUMMARY.md` | 中文总结 |
| 快速参考 | `contrib/rsvp/QUICK_REFERENCE.md` | 本文档 |

## 示例运行

```bash
cd /home/zq718/qian/ns-allinone-3.40/ns-3.40

# 运行示例
./ns3 run rsvp-ospf-mr-per-subpath-signaling-example 2>&1 | tee output.txt

# 快速验证
echo "=== PATH 发送 ==="
grep "VERIFY-PATH-SEND" output.txt | wc -l

echo "=== Admission 成功 ==="
grep "VERIFY-ADMISSION-SUCCESS" output.txt | wc -l

echo "=== Admission 失败 ==="
grep "VERIFY-ADMISSION-FAILED" output.txt | wc -l

echo "=== 数据面路径 ==="
grep "VERIFY-DATA-PLANE-PATHS" output.txt | head -1
```

## 关键验证点总结

| # | 验证点 | 命令 | 预期结果 |
|---|--------|------|---------|
| 1 | PATH 发送 | `grep "VERIFY-PATH-SEND" \| wc -l` | = pathCount |
| 2 | 路径不同 | `grep "VERIFY-MR-PATH-COMPUTED"` | 不同 nodeSequence |
| 3 | MR 转发 | `grep "VERIFY-MR-PATH-FORWARD"` | 匹配 MR 路径 |
| 4 | RESV 发送 | `grep "VERIFY-RESV-SEND" \| wc -l` | = pathCount |
| 5 | 独立 AC | `grep "VERIFY-ADMISSION"` | 独立判定 |
| 6 | 选择性安装 | `grep "VERIFY-REGISTER-MR-PATH"` | 只有成功路径 |
| 7 | 数据面正确 | `grep "VERIFY-DATA-PLANE-PATHS"` | 只包含成功路径 |

---

**快速参考版本：** 1.0  
**最后更新：** 2026-05-04

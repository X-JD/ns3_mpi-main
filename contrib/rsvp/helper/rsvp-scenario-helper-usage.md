# RsvpScenarioHelper 使用说明（第四阶段收尾）

## 1. 定位

`RsvpScenarioHelper` 是 **example/scenario 层** 的 helper，用于减少 `RsvpApp` 安装与调度样板代码。

它主要负责：

- 批量安装 `RsvpApp`；
- 注入 route provider；
- 配置默认/按接口 capacity；
- 配置单播 session；
- 调度 `SendPath` / `PathTear`；
- 返回已安装 `RsvpApp` 供 example 继续检查。

它不负责：

- 改变 RSVP 协议语义（Path/Resv/PathTear/timeout/admission control）；
- 充当新的 RSVP 状态机；
- 计算 OSPF 路由；
- 安装或管理 QoS 数据面；
- QueueDisc/TrafficControl/NetDevice 层 QoS；
- 完整自动 failure recovery。

## 2. 与 RsvpAppHelper 的关系

- `RsvpAppHelper`：低层 helper，聚焦单 app 工厂与安装。
- `RsvpScenarioHelper`：高层 helper，面向 example 的安装/注入/调度组合。
- `RsvpAppHelper` 保留，旧代码可继续使用。
- 对单一职责的新 example，优先使用 `RsvpScenarioHelper`。

## 3. 已迁移 example

基础控制面：

- `rsvp-path-resv-minimal-example`
- `rsvp-path-tear-example`
- `rsvp-soft-state-timeout-example`
- `rsvp-admission-accept-example`
- `rsvp-admission-reject-example`

OSPF / failure：

- `rsvp-ospf-control-plane-example`
- `rsvp-ospf-failure-reroute-example`

QoS：

- `rsvp-qos-protected-flow-example`
- `rsvp-qos-best-effort-competition-example`

说明：

- OSPF example 仍显式控制 OSPF 拓扑、路由计算和 provider 创建。
- failure example 仍显式控制 `SetLinkDown` 与显式 re-establish（PathTear + delayed SendPath）。
- QoS example 仍显式控制 `RsvpQosForwarder`、UDP flow、token bucket 参数和统计逻辑。

## 4. 常见使用模式

### 模式一：最小 Path/Resv session

```cpp
RsvpScenarioHelper scenario;
scenario.SetDefaultInterfaceCapacity(DataRate("1000Kbps"));
scenario.SetRouteProviders(routeProviders);

RsvpInstallResult install = scenario.Install(nodes);
install.apps.Start(Seconds(0.0));
install.apps.Stop(Seconds(stopTime));

RsvpSessionConfig s;
s.sessionId = 1;
s.sender = senderNode;
s.receiver = receiverNode;
s.reservedRate = DataRate("200Kbps");
s.startTime = Seconds(0.1);
scenario.AddUnicastSession(s);

Simulator::Run();
```

### 模式二：admission reject

```cpp
RsvpScenarioHelper scenario;
scenario.SetRouteProvider(senderNode, senderProvider);
scenario.SetRouteProvider(routerNode, routerProvider);

RsvpInstallResult install = scenario.Install(nodes);
install.apps.Start(Seconds(0.0));
install.apps.Stop(Seconds(stopTime));

// 容量小于请求，触发 reject
scenario.SetInterfaceCapacity(routerNode, outIf, DataRate("150Kbps"));

RsvpSessionConfig s;
s.sessionId = 1;
s.sender = senderNode;
s.receiver = receiverNode;
s.reservedRate = DataRate("300Kbps");
s.startTime = Seconds(0.1);
scenario.AddUnicastSession(s);

// example 继续显式检查：未建立、收到 ResvErr、无错误占用
```

### 模式三：OSPF route provider 注入

```cpp
std::map<uint32_t, Ptr<RsvpRouteProvider>> providers;
for (uint32_t i = 0; i < nodes.GetN(); ++i)
{
    Ptr<OspfRsvpRouteProvider> p = CreateObject<OspfRsvpRouteProvider>();
    p->SetNode(nodes.Get(i));
    p->SetOspfApp(FindOspfApp(nodes.Get(i)));
    providers[i] = p;
}

RsvpScenarioHelper scenario;
scenario.SetRouteProviders(providers);
RsvpInstallResult install = scenario.Install(nodes);

RsvpSessionConfig s;
s.sessionId = sessionId;
s.sender = nodes.Get(senderIndex);
s.receiver = nodes.Get(receiverIndex);
s.reservedRate = DataRate(std::to_string(requestedKbps) + "Kbps");
s.startTime = Seconds(rsvpStart);
scenario.AddUnicastSession(s);

// OSPF 拓扑创建/收敛检查/路径打印仍由 example 显式控制
```

## 5. 边界说明

`RsvpScenarioHelper` 不会自动：

- 发现拓扑；
- 生成 OSPF route provider；
- 处理 OSPF route change；
- 安装 QoS forwarder；
- 执行 failure recovery；
- 改变 soft-state timeout 语义。

特别注意：

- soft-state timeout 实验依赖 refresh 开关时序；
- helper 只做安装与调度组合，example 仍需显式控制关键时间点。

## 6. 后续扩展建议（本次不做）

可单独评估，但不建议直接塞进 `RsvpScenarioHelper`：

- 静态 route provider 批量装配工具；
- 更统一的 example-level path 打印工具；
- 更统一的 PASS/WARN/FAIL 输出工具；
- 独立 `QoSScenarioHelper`（若未来确有必要）。

收尾建议：

- 继续保持 `RsvpScenarioHelper` 单一职责；
- 避免将 OSPF runtime、QoS 数据面、failure 自动恢复混入同一 helper。

# 自动生成 LocalCommRes 流程总结

自动生成发生在 **本端 Initialize**，选边和创建传输 endpoint 发生在 **Connect**。

## 先读这里

用户不手写通信资源时，本端在 `Initialize` 先算出一份候选链路清单（`endpoint_list`）。`Connect` 时两端交换各自的清单，再从中选出一条或几条，创建真正用来传数据的 endpoint。

本文解决的场景是：调用方没有给出完整的手工 `endpoint_list` 时，**HixlEngine（HixlCS）** 如何根据本机芯片、拓扑和 `protocol_desc` 生成这份清单，以及 `Connect` 时 `EndpointMatcher` 如何选边建链。读本文之前，知道 `Initialize` 和 `Connect` 各做一步即可。协议字节、topo 和 EID 放在第 4.2–4.4 节，标了「进阶」，可以后读。

`LocalCommRes` 非空且版本不是 `1.3` 时，`EngineFactory` 强制落到 `CommEngine`，不走本文的自动生成。完全未配 `LocalCommRes` 时仍可能进入 `HixlEngine`（见第 1 节条件表），这时才会自动生成。

本文跟着当前实现写。生成逻辑有改动时，先改代码，再按「维护者回写表」回写对应小节，不要只改结果表。从初始化到建链前选边的总时序见 [自动生成与选边时序](#自动生成与选边时序)。

### 怎么读

| 读者 | 建议路径 |
| --- | --- |
| 只想知道会生成什么、最后怎么建上链 | 术语 → [第 1 节](#1-从初始化到建链) → [时序图](#自动生成与选边时序) → [第 4.1 节](#41-按常见-protocol_desc-看最终边) → [第 5 节](#5-从创建-endpoint-到建链) |
| 要对照源码改生成逻辑 | 上面的路径看完后，再读第 4.2–4.4 节，并使用第 5 节之后的 [维护者回写表](#维护者回写表) |

### 术语

正文里的名词按这张表理解。后面第一次写到某个词时，不再重复定义。

| 术语 | 含义 |
| --- | --- |
| `LocalCommRes` | 本端通信资源。可以是用户写好的 JSON，也可以由本文的自动生成填出来。能跳过自动生成的手工资源，要同时有字符串 `net_instance_id` 和非空 `endpoint_list`。 |
| endpoint / 边 | `endpoint_list` 里的一条候选链路，类型是 `EndpointConfig`。它说明用哪种协议、本端地址是什么、对端地址是什么。`Initialize` 时会为每一条边创建一个用于监听的 endpoint；`Connect` 选中后，再为选中的边另建一个用于传输的 endpoint。 |
| `protocol` | 这条边使用的通信协议，例如 `ub_ctp`、`uboe`、`ub_rtp`、`roce`、`hccs`、`ubmem`。 |
| `placement` | 网卡在 host 还是 device，不是用户 buffer 的内存类型。和协议写成 `protocol:placement`，例如 `ub_ctp:device`。 |
| `comm_id` / `dst_eid` | `comm_id` 是本端这条边的地址，可以是 IP、EID 或设备号。`dst_eid` 是对端地址。为空表示生成时还不确定对端，建链时再配对。 |
| `plane` | UB 交换平面的名字，例如 `plane_pg_0`，用来区分走哪一张交换平面。 |
| `net_instance_id` | 这条边所属的网络实例。自动生成的 ScaleOut 和 UB CTP 写成 `superpod_<id>`。`Connect` 只比较两边列表的第一条是否相同，用来区分同实例还是跨实例。 |
| rootinfo | 从驱动 topo 和设备信息整理出的本机 UB 地址表，只在生成 UB CTP 边时查询。 |
| ScaleOut | 按互联类型生成的设备侧边，协议是 `uboe:device` 或 `ub_rtp:device`。这条路径不读 topo 文件。 |
| UB CTP | 基于 topo 的 UB 传输边，`placement` 可以是 device 或 host。生成时会读 topo、NPU 和 rootinfo。 |
| PG EID | 一个 port group 的终点标识（EID）。UB 边的 `comm_id` 经常是某个 PG 的 EID。 |
| mesh / CLOS | topo 里的两种连接。mesh（`PEER2PEER`）是设备直连，边上带 `dst_eid`。CLOS（`PEER2NET`）经过交换平面，边上带 `plane`。 |

---

## 1. 从初始化到建链

```text
Hixl::Initialize / AdxlEngine::Initialize / HixlTransferEngine::Initialize
  -> EngineFactory::CreateEngine
       HixlOptions::Parse
         解析 GlobalResourceConfig、protocol_desc、topo_file_path
         OPTION_LOCAL_COMM_RES 优先；否则读 local_comm_res_path 文件
       按 version、protocol_desc、BufferPool、SoC 决定 HixlEngine 还是 CommEngine
  -> HixlEngine::Initialize          只有选中 HixlEngine 才走到这里
       EndpointGenerator::BuildEndpointList
         已有合法 endpoint_list：解析后按 protocol_desc 过滤，不再自动生成
         否则：本机有 NPU 才 AutoGen，再 PopulateLocalDeviceInfo
       把 endpoint_list_ 交给 HixlServer 监听
  -> Connect(remote)
       HixlClient 用控制面拉回对端 endpoint_list
       EndpointMatcher::MatchEndpoints 选出一对或多对
       ClientHandlerFactory 把 EndpointConfig 转成 EndpointDesc
       HixlCSClientCreate 创建真正的传输 endpoint
```

两端各自在 Initialize 生成自己的列表。Connect 时，控制面交换两个 engine 已经生成好的 `EndpointConfig`。

解析 options 和选择引擎发生在 `EngineFactory::CreateEngine`，三条初始化入口都先调用它：

| 入口                       | 调用方                              |
| ------------------------ | -------------------------------- |
| `Hixl::Initialize`       | `HixlImpl::Initialize`           |
| `AdxlEngine::Initialize` | `AdxlEngineImpl::Initialize`     |
| LLM-DataDist 的 Hixl 后端   | `HixlTransferEngine::Initialize` |

`CreateEngine` 先执行 `HixlOptions::Parse`。这一步解析 `GlobalResourceConfig`、`protocol_desc`、`topo_file_path`，并在 option 里没有 `LocalCommRes` 时把 `local_comm_res_path` 的文件内容读进 `LocalCommRes`。解析失败则 `CreateEngine` 返回空指针，初始化失败。解析成功后按下一张表选出 `HixlEngine` 或 `CommEngine`，只构造对象，不生成 `endpoint_list`。随后入口调用 `engine->Initialize(parsed_options)`。

`EngineFactory` 选 HixlEngine 的条件（按顺序）：

| 条件                                                           | 结果         |
| ------------------------------------------------------------ | ---------- |
| options 键 `EnableUseFabricMem` 为 `1`（解析后 `EnableUbMem()` 为真） | HixlEngine |
| LocalCommRes JSON 的 `version == "1.3"`                       | HixlEngine |
| LocalCommRes 非空但版本不是 1.3                                     | CommEngine |
| `protocol_desc` 已配置且非空                                       | HixlEngine |
| `BufferPool` 为 `0:0` 且 hcomm >= 9.1.0                        | HixlEngine |
| SoC 为 `kDefault`                                             | HixlEngine |
| 其余                                                           | CommEngine |

`protocol_desc` 为空本身不会强制选 HixlEngine。空描述下仍可能因为 BufferPool、SoC，或 options 键 `EnableUseFabricMem=1`（解析后的 `EnableUbMem()`）进入 HixlEngine。

HixlEngine会在初始化时调用`EndpointGenerator::BuildEndpointList`去获取创建endpoint所需要的通信资源信息。

如果创建的是CommEngine，`CommEngine::Initialize` 会把已解析的 options 交给 ADXL 内部引擎，不调用 `BuildEndpointList`。

`EndpointGenerator::BuildEndpointList` 的生产调用者只有 `HixlEngine::Initialize` 一处，位于 TLS 初始化和 `HixlServer` 监听之前。`BuildEndpointList` 的工作流程如下图所示：

`BuildEndpointList` 先看手工列表，没有才查本机 NPU，再决定要不要 AutoGen。两条成功路径最后都会给 device 边补本机信息。

```mermaid
sequenceDiagram
    participant Eng as HixlEngine
    participant Gen as EndpointGenerator
    participant ACL as ACL Runtime

    Eng->>Gen: BuildEndpointList
    Gen->>Gen: 读 LocalCommRes JSON
    alt 同时有字符串 net_instance_id 和非空 endpoint_list
        Gen->>Gen: 解析手工列表，并按 protocol_desc 过滤
        opt HCCL_INTRA_ROCE_ENABLE=1
            Gen->>Gen: 只保留 protocol=roce
        end
        Gen->>ACL: 给 device 边补 phy_device_id 等本机信息
        Gen-->>Eng: 返回，不再 AutoGen
    else 没有可用的 endpoint_list
        Gen->>ACL: aclrtGetDeviceCount
        alt 设备数为 0
            Gen-->>Eng: PARAM_INVALID，要求用户提供带 endpoint_list 的 LocalCommRes
        else 能看到 NPU
            Gen->>Gen: AutoGenEndpointList
            Note over Gen: kGen1 或 kGen2 用 EndpointGeneratorV1<br/>其余（含 kDefault，A5 走这里）用 EndpointGeneratorV2
            alt 生成结果为空
                Gen-->>Eng: PARAM_INVALID
            else 生成结果非空
                Gen->>ACL: 给 device 边补 phy_device_id 等本机信息
                Gen-->>Eng: 返回 endpoint_list
            end
        end
    end
```

`protocol_desc` 把手工列表全部滤掉时，过滤函数直接返回 `PARAM_INVALID`，不会改走 AutoGen。`HCCL_INTRA_ROCE_ENABLE=1` 若把剩下的边也删空，仍走手工这条返回，不再 AutoGen。补本机信息只处理 `placement=device` 的边：`phy_device_id` 总会写；`super_device_id`、`super_pod_id` 和有效的 super pod `server_id` 只在 `kGen2` 上查询。列表里没有 device 边时，这一步直接成功，不再查设备。

---

## 2. localcommres自动生成的相关参数

localcommres自动生成用到的参数都从 `Initialize` 的 options 进来。具体如下所示：

### protocol_desc

通过`GlobalResourceConfig.comm_resource_config.protocol_desc`参数设置，类型是一个字符串，或字符串数组。一个字符串会被当成只有一个元素的数组。解析在 `HixlOptions::ParseGlobalResourceConfig`（`hixl_options.cc`）。

这个字段声明本次初始化允许使用哪些通信协议、以及网卡在 host 还是 device。它不描述用户 buffer 的内存类型。不配、配成空数组，都表示未指定：生成器走自己的默认集合，也不按这个字段删边。

配了之后做两件事。生成阶段按这些取值决定要不要去产生某一类边。列表出来之后，无论是手工 `endpoint_list` 还是自动生成的结果，都只保留取值里点到的边；滤完一条都不剩则 `PARAM_INVALID`。

合法取值没有单独的枚举表。协议名和位置常量在 `hixl_inner_types.h`，能不能组合在 `EndpointGeneratorBase::IsSupportedProtocolDesc` 和 `ParseProtocolDesc`（`endpoint_generator_base.cc`）里判断。通过判断的取值如下。

| 取值              | 含义                       |
| --------------- | ------------------------ |
| `roce:device`   | Device 侧 RoCE            |
| `roce:host`     | Host 侧 RoCE              |
| `hccs:device`   | Device 侧 HCCS            |
| `ub_ctp:device` | Device 侧 UB CTP          |
| `ub_ctp:host`   | Host 侧 UB CTP            |
| `ub_ctp`        | 同时包含上面两条 UB CTP，不需要再写位置  |
| `uboe:device`   | Device 侧 UBoE            |
| `ub_rtp:device` | Device 侧 UB_RTP          |
| `ubmem`         | Fabric Memory。只写协议名，不写位置 |

`ubmem:device`、`ubmem:host`、`uboe:host`、`ub_rtp:host` 不合法。缺冒号、冒号两侧为空、或出现第二个冒号，同样返回 `PARAM_INVALID`。

配置之后对 V2 自动生成的影响：

| 取值                                             | 作用                                                                                        |
| ---------------------------------------------- | ----------------------------------------------------------------------------------------- |
| 未指定                                            | ScaleOut 按 DSMI InterconType 选择；再生成 device UB CTP。不生成 Host RoCE，也不补 ubmem。生成结果不过滤         |
| `uboe:device` 或 `ub_rtp:device`                | 按该取值生成对应的 ScaleOut 边，不再查 InterconType 做选择。两个同时出现则 `PARAM_INVALID`。和本机 InterconType 不一致则失败 |
| 已指定，但没有 `ub_ctp`、`ub_ctp:device`、`ub_ctp:host` | 不生成 UB CTP                                                                                |
| `ub_ctp:device`                                | 只按 device 模式生成 UB CTP，过滤后只留 device 边                                                      |
| `ub_ctp:host`                                  | 生成时仍走 device 加 host 模式，过滤后只留 host 边                                                       |
| `ub_ctp`                                       | 与同时写 `ub_ctp:device` 和 `ub_ctp:host` 相同。过滤后两边都必须还在，否则 `PARAM_INVALID`                     |
| `roce:host`                                    | 在 ScaleOut 和 UB CTP 之后再生成 Host RoCE                                                       |
| `ubmem`                                        | 再补一条 device ubmem 边                                                                       |
| `roce:device`、`hccs:device`                     | V2 不会为它们单独生成边。它们只参与最后的过滤，用来留下手工列表里已有的对应边                                                  |

options 键 `EnableUseFabricMem` 为 `1` 且原来没有 `ubmem` 时，会把整个 `protocol_desc` 改成只有 `ubmem`。还要别的协议时，必须自己把 `ubmem` 和其他取值写在一起。`HCCL_INTRA_ROCE_ENABLE=1` 时，V2 自动生成忽略这里的取值，只出 Host RoCE。

### topo_file_path

通过`GlobalResourceConfig.topo_file_path`参数配置，用于让用户自己指定自动生成使用的topo。只服务 V2 的AutoGen中的 UB CTP 自动生成。

- 非空：用这个 JSON 作为硬件 topo。自动生成路径上会检查它是普通文件，且不超过 1 MiB。已经提供了手工 `endpoint_list` 时跳过检查，因为不会读 topo。
- 空或未配：`GenerateLocalCommRes` 用物理设备的 mainboard id，到 `/usr/local/Ascend/driver/topo/950/` 里找默认 topo。找不到则 UB 生成失败。

topo 里的 `link_type`（`PEER2PEER` / `PEER2NET`）和 `topo_type`（`1DMESH` / `CLOS`）决定生成哪些 UB 边，和下面的 `link_priority` 不是同一个字段。

### 其他会改生成结果或选边的字段

| 参数                                   | 位置                     | 作用                                                                                                                                                                               |
| ------------------------------------ | ---------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `LocalCommRes`                       | option                 | 完整 JSON（有 `net_instance_id` + 非空 `endpoint_list`）时跳过自动生成。没有 `endpoint_list` 时，V2 仍会自动生成，但会读其中的顶层 `server_id`                                                                     |
| `local_comm_res_path`                | GlobalResourceConfig   | 文件内容填进 `LocalCommRes`。option 里已经有 `LocalCommRes` 时忽略该路径。文件上限 1 MiB                                                                                                               |
| `comm_resource_config.nic_topo_path` | GlobalResourceConfig   | Host RoCE 用的网卡 topo。配了就按 topo 选 NIC；没配则走 DCMI 亲和网卡。同样 1 MiB，手工 `endpoint_list` 时不校验                                                                                              |
| `comm_resource_config.link_priority` | GlobalResourceConfig   | **不参与生成**。只在同实例 UB D2D 选边时使用。只接受一个值：`PEER2NET` 或 `PEER2PEER`。缺省是 `PEER2NET`                                                                                                      |
| `HCCL_INTRA_ROCE_ENABLE=1`           | 环境变量                   | V2 自动生成只出 Host RoCE，后面的 ScaleOut / UB / ubmem 都不跑。手工列表会被滤成只留 `protocol=roce`                                                                                                    |
| `EnableUseFabricMem`                 | Initialize 的 options 键 | 常量名 `OPTION_ENABLE_USE_FABRIC_MEM`。`ParseUbMemOptions` 写入 `enable_ubmem_`，用 `EnableUbMem()` 读取。为 `1` 时选 HixlEngine；若 `protocol_desc` 里没有 `ubmem`，会把 `protocol_desc` 改成只有 `ubmem` |

`placement` 表示网卡在 host 还是 device，不是用户 buffer 的内存类型。

---

## 3. 按照不同的芯片类型选择自动生成的逻辑

`BuildEndpointList` 只有在没有可用手工 `endpoint_list`、并且 `aclrtGetDeviceCount` 大于 0 时，才调用 `EndpointGenerator::AutoGenEndpointList`。手工列表会按 `protocol_desc` 过滤，请求了 `ubmem` 时还会补一条 ubmem 边，然后返回。那不是自动生成。

A2、A3、A5机型有不同的生成localcommres逻辑，后续简称A2、A3的生成逻辑为V1；A5使用的逻辑为V2。

创建 `HixlEngine` 的时候不会选定 V1 还是 V2。`EngineFactory` 里的 SoC 判断只决定 `HixlEngine` 还是 `CommEngine`。A2/A3 也可以因为 `protocol_desc`、`LocalCommRes` 1.3、`BufferPool=0:0` 且 hcomm >= 9.1.0，或 options 键 `EnableUseFabricMem=1` 进入 `HixlEngine`，自动生成时仍然走 V1。`CommEngine` 不会调用 `AutoGenEndpointList`。`hixl_tool` 不经过 `HixlEngine::Initialize`，但直接调用同一个 `AutoGenEndpointList`，选择规则相同。

`AutoGenEndpointList` 里没有直接写出 `EndpointGeneratorV1::AutoGen` 或 `EndpointGeneratorV2::AutoGen`。它先取 SoC，再拿基类指针做虚调用：

```text
AutoGenEndpointList
  SocTypeUtil::GetSocType          aclrtGetSocName，按前缀映射
  EndpointGeneratorBase::Create    按 SocType 构造 V1 或 V2
  generator->AutoGen               虚函数，运行时进对应子类
```

`GetSocType` 的前缀表在 `soc_type.cc`。`aclrtGetSocName` 返回空指针或空字符串时，这一步失败，不会继续选生成器。非空但匹配不到前缀的型号落到 `kDefault`。`Create`（`endpoint_generator_base.cc`）只看这个枚举：

| `aclrtGetSocName` 前缀 | `SocType`  | `Create` 返回的对象        | `generator->AutoGen` 实际进入             |
| -------------------- | ---------- | --------------------- | ------------------------------------- |
| `Ascend910B`         | `kGen1`    | `EndpointGeneratorV1` | `EndpointGeneratorV1::AutoGen`        |
| `Ascend910_93`       | `kGen2`    | `EndpointGeneratorV1` | `EndpointGeneratorV1::AutoGen`        |
| 其他，含 A5              | `kDefault` | `EndpointGeneratorV2` | `EndpointGeneratorV2::AutoGen`，见第 4 节 |

V2 的生成顺序和每条边的字段来源从第 4 节开始。本文不展开 V1 的生成步骤。

---

## 4. 自动生成localcommres的选择逻辑

第 3 节在 `SocType` 为 `kDefault` 时进入这里。入口是 `EndpointGeneratorV2::AutoGen`，也就是 A5 场景的 localcommres 自动生成入口。

只想了解整体流程，读 4.1 和其中的例子即可。4.2、4.3、4.4 是进阶，讲每条边的字段从哪来，可以跳过，直接看第 5 节。

```text
HCCL_INTRA_ROCE_ENABLE=1 ?
  是 -> 只生成 Host RoCE，返回
  否 -> ScaleOut
      -> AppendUbCtpEndpoints
      -> 若含 roce:host，再生成 Host RoCE
      -> 若含 ubmem，再补 ubmem
      -> 按 protocol_desc 过滤
```

### 4.1 按常见 protocol_desc 看最终边

下面都假设没开 `HCCL_INTRA_ROCE_ENABLE`，且本步之前没有失败。

| 配置                                         | 生成过程                                           | 过滤后大致结果                              |
| ------------------------------------------ | ---------------------------------------------- | ------------------------------------ |
| 不配 / 空                                     | InterconType 的 ScaleOut（可 fallback）+ device UB | ScaleOut 边（若有）+ `ub_ctp:device`      |
| `ub_ctp`                                   | 不生成 ScaleOut；UB 为 device+host                  | `ub_ctp:device` 和 `ub_ctp:host`，缺一失败 |
| `ub_ctp:device`                            | 只生成 device UB                                  | 只留 device UB                         |
| `ub_ctp:host`                              | 仍按 device+host 生成，再滤掉 device                   | 只留 host UB。不要求 device 边还在            |
| `uboe:device`                              | 校验 InterconType 后生成 UBoE；不生成 UB                | 一条 `uboe:device`                     |
| `ub_rtp:device`                            | 同上，生成 UB_RTP                                   | 一条 `ub_rtp:device`                   |
| `uboe:device` + `ub_ctp`                   | ScaleOut 成功后继续生成 device+host UB                | UBoE + 两侧 UB。ScaleOut 失败则 UB 不跑      |
| `roce:host`                                | 不生成 ScaleOut / UB，只生成 Host RoCE                | `roce:host`                          |
| `roce:device`                              | V2 没有对应生成器                                     | 过滤后为空，初始化失败                          |
| `hccs:device`                              | V2 不生成 HCCS                                    | 过滤后为空，初始化失败                          |
| `ubmem`                                    | 不生成 ScaleOut / UB，只补 ubmem                     | 一条 `ubmem`                           |
| `ubmem` + `ub_ctp:device`                  | device UB，再补 ubmem                             | 两者都留                                 |
| `uboe:device` + `ub_rtp:device`            | 解析阶段冲突                                         | 失败，不生成                               |
| options 键 `EnableUseFabricMem=1` 且未写 ubmem | 描述被改成只有 `ubmem`                                | 同 `ubmem` 一行                         |

#### 一条从头走到尾的例子

机器是 A5，不配 `protocol_desc`，不设 `HCCL_INTRA_ROCE_ENABLE`，也没有手工 `endpoint_list`。

1. **Initialize，选引擎。** SoC 是 `kDefault`。完全未配 `LocalCommRes` 时，第 1 节条件表选 `HixlEngine`。
2. **生成。** 本机能看到 NPU，第 3 节进入 V2 的 `AutoGen`。空描述对应上表第一行：按 InterconType 尝试一条 ScaleOut（`uboe:device` 或 `ub_rtp:device`；互联类型不适合时可以没有这条边），再生成 `ub_ctp:device`。不生成 Host RoCE。过滤保留这些边。
3. **监听。** `BuildEndpointList` 返回后，第 5 节为清单里的每一条边做一次 `EndpointCreate`，然后本端开始监听。这一步还不和对端建链。
4. **Connect。** 控制面交换两边的 `EndpointConfig`。自动生成的 ScaleOut 和 UB CTP 都写成 `superpod_<id>`。两边列表的第一条相同，就走同实例。5.1 通常先选一对 device `ub_ctp`，而不是先选 ScaleOut。选中后 `HixlCSClientCreate`，再 `HixlCSClientConnect` 完成建链。

进阶从这里开始。`AutoGen` 在判断 `HCCL_INTRA_ROCE_ENABLE` 之后有三个生成入口，外加一个 ubmem 追加和一次过滤：

1. `GenAutoScaleOutEndpoints`：ScaleOut，不读 topo。
2. `AppendUbCtpEndpoints` → `GenerateLocalCommRes`：UB CTP，读 topo，建 rootinfo，再出边。
3. `HostRoceEndpointGenerator::GenerateHostRoceEndpoints`：Host RoCE，读 `nic_topo_path` 或 DCMI 网卡亲和。

下面按代码把这三步的字段从哪来写清楚。UB CTP 是其中唯一走 topo / NPU / rootinfo 的入口。

### 4.2 ScaleOut（进阶）：`GenAutoScaleOutEndpoints`

入参 `device_id` 是 `aclrtGetDevice` 拿到的 user device id。函数内部再 `aclrtGetLogicDevIdByUserDevId` 得到 logic id。这条路径不打开 topo 文件。

ScaleOut 只认两个取值：`uboe:device` 和 `ub_rtp:device`。`protocol_desc` 为空，和已经写了别的取值，进的不是同一个函数。

| `protocol_desc`                     | 调用                                       | ScaleOut 做什么                   |
| ----------------------------------- | ---------------------------------------- | ------------------------------ |
| 空                                   | `GenerateScaleOutEndpointByInterconType` | 查本机 InterconType，最多追加一条边       |
| 同时有 `uboe:device` 和 `ub_rtp:device` | `GenScaleOutByProtocolDesc`              | 直接 `PARAM_INVALID`，UB CTP 不再执行 |
| 有其中一个                               | `GenScaleOutByProtocolDesc`              | 按这个取值生成一条边，并和 InterconType 核对  |
| 非空，但两个都没有                           | `GenScaleOutByProtocolDesc`              | 直接成功返回，不查 InterconType，不出边     |

最后一行不会挡住后面的 UB CTP。只有本函数返回失败时，`AutoGen` 才停住。

#### `protocol_desc` 为空

这一步的结果用「有没有 ScaleOut 边」和「UB CTP 还跑不跑」来看。查不到、或者不适合出 ScaleOut 时，多数情况是成功返回：列表里没有 ScaleOut 边，UB CTP 照常做。

| 现场                                        | ScaleOut 边         | 后面的 UB CTP        |
| ----------------------------------------- | ------------------ | ----------------- |
| DSMI 还不支持查询 InterconType                  | 没有，打警告             | 继续                |
| 类型是 4（UB_RTP over NPU），EID 和 SuperPoD 都拿到 | 一条 `ub_rtp:device` | 继续                |
| 类型是 0 或 2（UBoE），IP 和 SuperPoD 都拿到         | 一条 `uboe:device`   | 继续                |
| 类型是 4、0 或 2，但 EID、IP 或 SuperPoD 没拿到       | 没有，打 EVENT，不当成失败   | 继续                |
| 类型是 1 或 3（RoCE）                           | 没有，打 EVENT         | 继续                |
| `GetInterconType` 调用失败                    | 没有                 | 不再执行，`AutoGen` 失败 |
| 类型不是 0、1、2、3、4                            | 没有                 | 不再执行，返回 `FAILED`  |

类型 4 用 `GenDefaultUbgEndpointConfig`，类型 0 或 2 用 `GenDefaultUboeEndpointConfig`。空 `protocol_desc` 下，这两个函数失败只跳过 ScaleOut，不让初始化失败。显式写了取值时没有这个退路，见下一小节。

`GenDefaultUbgEndpointConfig` 的字段：

- `protocol=ub_rtp`，`placement=device`。
- `comm_id`：`GetUbgEidFromDcmi`。对 logic id 的每个 URMA 设备调 `GetEidList`，跳过全 0 EID，取第一条 `raw[7] & 0xC0 == 0x80` 的 EID，格式化成连续十六进制字符串。一条都没有则本函数失败。
- `net_instance_id`：`GetScaleOutNetInstanceId`，DCMI `SPOD_INFO` 的 `super_pod_id`，拼成 `superpod_<id>`。
- `plane`、`dst_eid`、`server_id` 留空。

`GenDefaultUboeEndpointConfig` 的字段：

- `protocol=uboe`，`placement=device`。
- `comm_id`：`GetUboeIp`。先 `DsmiProxy::GetDevSlotId`，失败则用 logic id 当 slot，再 `GetBondIpAddress`。IP 取不到则本函数失败。
- `net_instance_id` 与 UBG 相同，来自本机 SuperPoD。
- `plane`、`dst_eid`、`server_id` 留空。

#### 显式写了 `uboe:device` 或 `ub_rtp:device`

走 `GenScaleOutByProtocolDesc`。这里没有「生成失败就跳过」的退路。

1. DSMI 支持 InterconType 时必须读到类型，并且和取值一致：`ub_rtp:device` 对类型 4，`uboe:device` 对类型 0 或 2。不一致返回 `FAILED`，UB CTP 不再执行。
2. DSMI 还不支持查询时，跳过这道核对，仍按写的取值调用对应的 `GenDefault*`。
3. EID、IP 或 `net_instance_id` 任一失败，整次 ScaleOut 失败，UB CTP 不执行。
4. 成功时 `endpoint_list` 追加这一条。字段与上面两个 `GenDefault*` 相同。

### 4.3 UB CTP（进阶）：`AppendUbCtpEndpoints` → `GenerateLocalCommRes`

`ResolveUbCtpNeedAndMode` 决定要不要进这个入口，以及 host 边是不是硬需求：

| protocol_desc                                 | 是否进入 | `LocalCommResGenerateMode`                 |
| --------------------------------------------- | ---- | ------------------------------------------ |
| 空                                             | 进入   | `kDeviceOnly`                              |
| 含裸 `ub_ctp`                                   | 进入   | `kDeviceAndHost`                           |
| 含 `ub_ctp:host`                               | 进入   | `kDeviceAndHost`。生成时仍含 device 边，过滤后只留 host |
| 只有 `ub_ctp:device`                            | 进入   | `kDeviceOnly`                              |
| 非空，且没有 `ub_ctp`、`ub_ctp:device`、`ub_ctp:host` | 不进入  | —                                          |

这一列是 `GenerateLocalCommRes` 的生成模式，不是最终 `endpoint_list`。只写 `ub_ctp:host` 时，`ResolveUbCtpNeedAndMode` 看到 host 取值就把模式设成 `kDeviceAndHost`。`CollectForwardEdges` 仍会先做 D2D/D2U 这些 device 边，再做 route 和 H2U/H2D/D2H。`AppendUbCtpEndpoints` 会把这些边全部并进列表。随后 `FilterEndpointsByProtocolDescList` 只保留 `ub_ctp:host`，device 边被丢掉。不带位置的 `ub_ctp` 才会在过滤后检查 device 和 host 是否都还在；`ub_ctp:host` 不做这道检查。device 边生成失败时，过滤还没执行，初始化已经失败。

`AppendUbCtpEndpoints` 把 `aclrtGetPhyDevIdByLogicDevId` 得到的物理号、`topo_file_path`（缺省为空串）和用户 `LocalCommRes` 原文传进去。`topo_file_path` 为空时，`ResolveDefaultLocalCommResPaths` 用物理号查 mainboard id，再在 `/usr/local/Ascend/driver/topo/950/` 里按产品形态找文件：

| mainboard id                                     | 默认文件                   |
| ------------------------------------------------ | ---------------------- |
| `0x3` / `0x5` / `0x7`                            | `atlas_950_1.json`     |
| `0x2D` / `0x2F`                                  | `atlas_950_2.json`     |
| `0x44`                                           | `atlas_850_3.json`     |
| `0x46`                                           | `atlas_550EL_100.json` |
| `0x48`                                           | `atlas_550EL_200.json` |
| Server 区间（`0x21`–`0x2B` 的奇数，或 `0x40`–`0x42` 的偶数） | `atlas_850_1.json` |
| 其他                                               | 找不到，UB 生成失败            |

下面几项和 hcomm master 的 `TopoGetFilePath` 还不一致，本次不改，留待讨论：

- Server 判定仍包含 `0x21`、`0x40`、`0x42`。hcomm 不把这三个 id 当 Server。
- `0x05` 仍映射到 `atlas_950_1.json`。hcomm 没有这个 id。
- 未接入 `0x68`、`0x6A`、`0x6C`（`atlas_350_1.json`、`atlas_350_2.json`、`atlas_350_3.json`）和 `0x33`（`atlas_650E.json`）。

显式路径不受产品形态映射约束，仍需是普通文件且不超过 1 MiB。mainboard id 同时决定 `is_server`，后面只用于 H2D/D2H 的 remote EID 搜索策略。

总顺序在 `GenerateLocalCommRes` → `BuildLocalCommResResult`：

```text
ParseTopoFile
CollectRelatedNpuIds
BuildNpuRootinfos
CollectClosPgEids
CollectForwardEdges          D2D、D2U
kDeviceAndHost 才继续:
  GenerateRouteDataViaDsmi   再解析一次同一份 topo
  CollectRouteDependentEdges H2U、H2D、D2H
FillLocalCommResOutput       version=1.3，CLOS net_instance_id
ResolveLocalCommResServerId
```

`kDeviceAndHost` 下 route 失败会使 `GenerateLocalCommRes` 失败。已经算出来的 D2D/D2U 不会 append 进 `AutoGen` 的列表。一条边都没有则 `PARAM_INVALID`。成功后 `AppendUbCtpEndpoints` 把 `server_id` 写到每一条 UB 边上再并入 `endpoint_list`。内部的 `version` 只存在 `LocalCommRes` 结构里，不会回写用户的 `LocalCommRes` option。

#### 从 topo 取什么

`ParseTopoFile` 只读 JSON 的 `edge_list`。每条边进 `TopoLink`：

| 字段                              | 缺省     | 谁用                                |
| ------------------------------- | ------ | --------------------------------- |
| `net_layer`                     | 0      | 只在 CLOS 上取该 NPU 的最小层              |
| `link_type`                     | 空      | D2D 要求等于 `PEER2PEER`              |
| `topo_type`                     | 空      | `1DMESH` 或 `CLOS`                 |
| `local_a`、`local_b`             | 0      | 边的两端物理 NPU 号。D2D 两端都会用            |
| `remote_a`、`remote_b`           | -1     | 解析后当前生成逻辑不读                       |
| `local_a_ports`、`local_b_ports` | 缺字段则为空 | 端口字符串，格式 `die/port`，die 只能是 0 或 1 |

`die/port` 必须整段是十进制，例如 `1/7`。解析失败的端口在定 die、收集 CLOS key 时跳过并打 EVENT，不单独让初始化失败。CLOS 边约定没有 `local_b`，die 和端口只从 `local_a_ports` 取，并且只保留 `local_a == npu_id` 的边。

#### 如何选择 NPU

`CollectRelatedNpuIds` 不做 topo 上的邻居搜索。它：

1. `aclrtGetDeviceCount` 得到 user id `0 .. count-1`。
2. 每个 user id 经 `AclrtProxy::GetPhyDevIdByUserDevId` 转成物理号。单次转换失败只跳过该号。
3. 得到的集合就是“本进程可见 NPU”。当前 `phy_dev_id` 不在集合里则失败。

后续两处用法不同：

- **CLOS rootinfo、D2U、H2U** 只用当前物理号。
- **mesh rootinfo** 用 `CollectFullMeshNpuIds`：扫 `topo_type=1DMESH` 且一端是当前物理号的边，把当前号和对端号放进集合，再与可见 NPU 求交。这里不看 `link_type`。没有任何这样的边时，mesh rootinfo 整段跳过，D2D 也不会有。
- **route（仅 `kDeviceAndHost`）** 对可见集合里的每个物理号各做一条 route。H2D 会把这些 entry 都变成边；D2H 再滤成当前物理号。

#### 如何生成 rootinfo

`BuildNpuRootinfos` 先做当前 NPU 的 CLOS，再做 mesh。URMA 设备来自 DCMI：物理号转 logic id，`GetUrmaDeviceCnt` + `GetEidList`。全 0 EID 丢掉。EID 的第 6 字节（十六进制字符串下标 10 的两个字符）决定分类：高半字节是 `0x3` 或 `0x7` 为 PG EID；高半字节 bit `0x4` 置位则 die 为 1，否则为 0；低半字节是 port，mesh/CLOS 物理口只认 `0..8`。

**CLOS，只对当前物理号，查询失败是硬错误：**

1. `ResolveClosDieIdFromTopo`：在该 NPU 最小 `net_layer` 的 CLOS 边上数 die0/die1 的可解析端口，取端口更多的 die。没有 CLOS 边或没有可解析端口时 die 保持 -1，函数仍成功。这个 die 目前只打日志，不参与下面的分组。
2. `CollectClosPortKeys`：同一批 CLOS 边的 `local_a_ports` 收成 `die/port` 集合。
3. `LoadNpuUrmaDevices`：当前 NPU 必须至少有一个带 EID 的 URMA 设备。
4. `FillNpuClosRootInfo`：一个 URMA 设备要同时有 PG EID 和物理口，并且它的每个物理口都落在 CLOS key 集合里，才算一个 CLOS 组。按组内 CLOS 口数量从多到少稳定排序。第一组的 PG EID 是 `plane_pg_0`，第二组是 `plane_pg_1`。没有合格组则 `clos_pg_eids` 为空，后面跳过 D2U/H2U，不失败。

**Mesh，对可见 fullmesh 端点，对端查询失败是跳过：**

1. `ResolveMeshDieIdFromTopo`：找第一条能解析出 `die/port` 的 `1DMESH` 边，用该边第一端口的 die。没有 mesh 边或端口都解析不了时 die 为 -1，函数仍成功。
2. 当前物理号复用刚才 CLOS 已经加载的 URMA 列表。对端走 `TryLoadNpuUrmaDevices`，设备数查询失败只打 EVENT 并跳过该 NPU。
3. `FillNpuMeshRootInfo`：丢掉 PG EID，留下 die 等于 mesh die、port 在 `0..8` 的 EID，key 为 `die/port`。die 为 -1 或一个口都对不上时 map 为空，该 NPU 不写入 rootinfo。

根信息因此是两张表，都挂在 `NpuRootInfo` 上：

- `port_to_eid`：mesh 口到 EID，D2D 用。可能包含当前号和对端号。
- `clos_pg_eids`：最多两条 PG EID，只挂在当前号上。`CollectClosPgEids` 原样取出 `[0]`、`[1]` 作为两个 plane。

#### 如何生成边

每条边的 `protocol` 都是 `ub_ctp`。`net_instance_id` 在最后统一写成 `superpod_<super_pod_id>`，来自 DCMI `SPOD_INFO`，按物理号转 logic id 查询。

**D2D，`GenerateD2DEdges`，不依赖 route。** 当前号没有 rootinfo，或 `port_to_eid` 为空，则成功返回且没有 D2D。否则扫 topo：

1. 丢掉 `link_type != PEER2PEER` 或 `topo_type != 1DMESH` 的边。
2. 当前物理号必须是 `local_a` 或 `local_b`，另一端是 peer。端口列表两边都非空且等长，否则失败。
3. peer 不在 rootinfo 里：打日志跳过。可见集合外的对端、以及 URMA 查询被跳过的对端，都走这里。
4. 按端口下标配对。本端端口在自己的 `port_to_eid` 里找不到，或对端端口在 peer 的 map 里找不到，则失败。
5. 命中后追加一条边：`placement=device`，`comm_id` 为本端口 EID，`dst_eid` 为对端端口 EID，`plane` 为空。选边时因为 `dst_eid` 非空，算 PEER2PEER。

**D2U，`GenerateD2UEdges`，不依赖 route。** `plane_pg_0` 非空就出一条，`plane_pg_1` 非空再出一条。`placement=device`，`comm_id` 为对应 PG EID，`plane` 为字面量 `plane_pg_0` 或 `plane_pg_1`，`dst_eid` 为空。选边时算 PEER2NET。

**route，仅 `kDeviceAndHost`。** `GenerateRouteDataViaDsmi` 用同一 topo 路径再解析一遍，再收集一次可见 NPU。然后：

1. 执行 `urma_admin show`。按 UDMA 设备名分组。组内有 PG EID 的，记下“设备名 → PG EID”。一组都没有则失败。
2. EID 数不少于 8 的组，从设备名抽出 `cXdY`，记下“CPU die → 该组 PG EID”，作为 host 8-port PG。抽不出来则跳过该组。所有组都取不到 host 8-port PG 时才失败。
3. 当前物理号经 DSMI `GetUbDevName` 得到 UB 设备名，用它的 `cXdY` 取出 `host_pg_eid`。这一步失败则 route 失败。
4. 对每个可见 NPU：mesh die 必须能从 topo 解析出来，否则失败。DSMI 取该 NPU 的 UB 设备名，用第 1 步的表得到 `local_eid`。再用 DCMI 的 URMA 列表在 **非 mesh die**（`1 - mesh_die`）上找 `remote_eid`：
   - Server：恰好 1 个 EID、且不是 PG 的设备。
   - 非 Server：恰好 3 个 EID（2 个物理口 + 1 个 PG），PG 落在非 mesh die 上，`remote_eid` 取这个 PG。
5. 一条 `RouteEntry` 是 `{device_id, local_eid, remote_eid}`。`local_eid` 是 host 侧 PG，`remote_eid` 是设备侧 EID。

**H2U，`GenerateH2UEdges`。** 两个 plane PG 都空则跳过。否则 `host_pg_eid` 不能空。每个已有的 plane 出一条：`placement=host`，`comm_id=host_pg_eid`，`plane` 为 `plane_pg_0` 或 `plane_pg_1`，`dst_eid` 为空。

**H2D，`GenerateH2DEdges`。** route entry 有几条就出几条，包含其他可见 NPU。`placement=host`，`comm_id=local_eid`，`dst_eid=remote_eid`，`plane` 为空。

**D2H，`GenerateD2HEdges`。** 只保留 `device_id == 当前物理号` 的 entry。`placement=device`，`comm_id=remote_eid`，`dst_eid=local_eid`。相对 H2D，`comm_id` 和 `dst_eid` 对调。

`kDeviceOnly` 到 D2D/D2U 为止，不调用 route，因此没有 H2U/H2D/D2H，`server_id` 也留空，除非用户 `LocalCommRes` JSON 里已经写了顶层 `server_id`。`kDeviceAndHost` 的 `server_id` 优先级是：用户 JSON 里的字符串、ACL `ACL_DEV_ATTR_SUPER_POD_SERVER_ID`（值不是 `65535`）、两个 host 8-port PG EID 用 `_` 拼接。最后一种要求 map 里恰好两个 EID。

### 4.4 Host RoCE 与 ubmem（进阶）

Host RoCE 的入口是 `GenerateHostRoceEndpoints`。`HCCL_INTRA_ROCE_ENABLE=1` 时它是 `AutoGen` 的唯一生成步骤。否则只有 `protocol_desc` 含 `roce:host` 才调用。V2 没有 `roce:device` 的生成函数。

步骤：

1. `aclrtGetDevice` 取 user id，再转 logic id。任一失败返回 `PARAM_INVALID`。
2. 选网卡名。
   - 配了 `nic_topo_path`：文件必须是不超过 1 MiB 的非空 JSON 对象。键为 `npu:<user_id>`，值是两段数组 `[preferred, avail]`。`preferred` 恰好一个网卡名，长度 1 到 63；`avail` 必须是空数组。用当前 user id 取出这一个名字。这个名字后面查不到 IPv4 则失败，不会换下一张卡。
   - 没配路径：DCMI 的按网卡名查 topo 必须可用。`IbverbsProxy::ListNicNames` 列出网卡后按名字排序。`GetTopoInfoByNicName` 返回 `-8255` 直接失败；返回 0 且 topo 类型为 UB（8）才保留；其余跳过。再丢掉没有 IPv4 的名字。最后用 `logic_id % 剩余网卡数` 留一张。可用网卡少于 NPU 数时，不同 logic id 会落到同一张卡。
3. `net_instance_id` 仍是 DCMI SuperPoD 的 `superpod_<id>`。查询失败则 Host RoCE 失败。
4. 每张留下的网卡用网卡名再查一次 IPv4，追加一条边：`protocol=roce`，`placement=host`，`comm_id` 为该 IPv4。一条都没有则失败。

ubmem 不是 topo 生成。`AppendRequestedUbMemEndpoint` 只在 `protocol_desc` 里有字面量 `ubmem` 时追加一条：

- `protocol=ubmem`，`placement=device`，`comm_id` 为物理设备号的十进制字符串。
- `net_instance_id` 重新调用 `GetScaleOutNetInstanceId`，不借用已有边的值。
- `endpoint_list` 非空时，`server_id` 抄列表第一条。ScaleOut 在 UB 之前，所以第一条通常是 ScaleOut 边；ScaleOut 没产出时，第一条是 UB 边。

过滤在三个入口都结束之后。空 `protocol_desc` 保留 ScaleOut 和 UB 的全部结果。非空则只保留取值里写到的 `protocol:placement`；`ubmem` 按协议名保留。滤完为空则失败。不带位置的 `ub_ctp` 还要求结果里同时还有 device 和 host 的 `ub_ctp`。`ub_ctp:host` 会先生成两侧，再滤掉 device，并且不做“两侧都要在”的检查。

---

## 5. 从创建 endpoint 到建链

`EndpointCreate` 有两次，本端 `HixlEngine::Initialize` 在 `BuildEndpointList` 之后，对本地 `endpoint_list` 里的每一条都创建 endpoint，然后才监听。对端进程初始化时同样做一遍，两边互不等待，也不看对方的列表。日志里的函数名是 `Endpoint::Initialize`：

```text
[endpoint.cc:78] Initialize:EndpointCreate start, protocol=ub_ctp, addr=EID[...], devPhyId=0
```

这条日志出现在 `Connect` 之前。列表里有几条边，这里就会创建几个，包括后来不会被选中的 ScaleOut 边。

```text
HixlEngine::Initialize
  BuildEndpointList
  HixlServer::Initialize
    HixlCSServerCreate
      HixlCSServer::Initialize
        对每一条 EndpointConfig 调用 CreateEndpoint
          Endpoint::Initialize -> EndpointCreate
        注册 kMatchEndpointReq、kCreateChannelReq 等
    port > 0 时 HixlServer::RegisterProcessors
      注册 kGetEndpointInfoReq
      HixlCSServerListen
```

`kGetEndpointInfoReq` 不由 `HixlCSServer::Initialize` 注册。`HixlCSServerCreate` 返回之后，只有 `port > 0` 才进入 `HixlServer::RegisterProcessors`，随后监听。

用户调用 `Connect` 之后才交换列表、选边、为选中的那条再创建 client endpoint，然后建链：

```text
HixlClient::Initialize
  TCP 连到对端
  发送 kGetEndpointInfoReq
  对端把 data_endpoint_config_list_ 序列化成 JSON 发回
  EndpointMatcher::MatchEndpoints
  ClientHandlerFactory::Create
    只为选中的边再执行一次 EndpointCreate
HixlClient::Connect
  HixlCSClientConnect
```

TCP 上传的不是已经 `EndpointCreate` 得到的 handle，而是生成阶段的 `EndpointConfig` 列表。选边只在发起 `Connect` 的这一端做。`net_instance_id` 不逐条比较，只比较两边列表的第一条是否相同，用来决定走同实例规则还是跨实例规则。同实例才会尝试 `ub_ctp`；跨实例跳过 `ub_ctp`、HCCS 和 ubmem，从 `uboe:device`、`ub_rtp:device`、RoCE 里选。

自动生成的 ScaleOut 和 UB CTP 都写成 `superpod_<super_pod_id>`，来自 DCMI `SPOD_INFO`。这两类边谁排在前面，都不会改变同实例或跨实例。手工列表只有第一条的 `net_instance_id` 和对端第一条不同时，才会切到跨实例。

### 5.1 同实例，且两边的 ub_ctp 全是 device

先试一条专用规则，成功就不再看后面的表。它要求配出恰好一对，并且双方都是 `ub_ctp`、类型是 D2D。handler 用 DIRECT，链路类型是 `UB_D2D`。空 `protocol_desc` 的 V2 默认结果通常走这里，所以 device UB 会先于 ScaleOut 的 UBoE / UB_RTP。配不出这一对，才进入 5.2。

D2D 怎么从多条 `ub_ctp` 里留一对，见 5.3。`link_priority` 只在这里起作用，缺省 `PEER2NET`，不改变 5.2 的协议顺序。

### 5.2 按优先级选一条规则

表里每一行是一条候选规则，从上到下试。这一行在两边都找到符合的边，就停，不再看后面的行。都找不到则 `Connect` 失败。

「选中的链路」是停下来之后交给 handler 的 `CommType`。它不是函数返回码，也不是这一行会把列表里所有边都建上。DIRECT 只用各自找到的第一条。UB 那一行可以留下最多 4 对，每对一个方向。

同实例：

| 顺序  | 两边都要有                        | handler | 选中的链路                  |
| --- | ---------------------------- | ------- | ---------------------- |
| 1   | `ubmem` 且 `placement=device` | DIRECT  | 一条 `UBMEM`             |
| 2   | 能配上的 `ub_ctp`                | UB      | 最多 4 对：D2D、H2D、D2H、H2H |
| 3   | `hccs:device`                | DIRECT  | 一条 `HCCS`              |
| 4   | `uboe:device`                | DIRECT  | 一条 `UBOE`              |
| 5   | `ub_rtp:device`              | DIRECT  | 一条 `UBG`               |
| 6   | `roce:device`                | DIRECT  | 一条 `ROCE`              |
| 7   | `roce:host`                  | DIRECT  | 一条 `ROCE`              |

跨实例没有前三行。从高到低是 `uboe:device`、`ub_rtp:device`、`roce:device`、`roce:host`，handler 都是 DIRECT。所以跨 SuperPoD 时 ScaleOut 先于 RoCE；同实例时 device UB 先于 ScaleOut。

`num_workers > 1` 时，DIRECT 和 UB 都改用对应的 multi-channel handler。ubmem 即使 worker 数大于 1 仍走单通道 Direct handler。

### 5.3 UB 组怎么配

UB 只认 `protocol == ub_ctp`。对端索引用 `(dst_eid, plane, placement)`，`MatchKey` 允许空字段互相匹配。

1. **D2D**：只看 device 对 device。候选按 `link_priority` 排序后取第一对配得上的。
   - `dst_eid` 非空：PEER2PEER（mesh 直连）。
   - 否则 `plane` 非空：PEER2NET（CLOS D2U）。
   - 两者都空：OTHER。优先级为 `PEER2NET` 时，OTHER 排在 PEER2PEER 后面。
   - 同一链路类型内再按 `plane` 字符串升序。
2. D2D 尝试过后，其余方向不再因为优先级重选。本地边按“有 `dst_eid` 的优先，再按 `plane`”排序。
3. **H2H**：两边都是 host、同一 `plane`、同一非空 `server_id`。本地 `comm_id` 会改成对端的 `comm_id`，表示 loopback。
4. **H2D / D2H**：用本地 `comm_id + plane` 去对端 map 里找另一种 placement。`ParseCommType` 由两侧 placement 决定类型。
5. 四种类型每种最多一对，总数不超过 4。一对都没有则这条组规则失败，继续 5.2 的下一行。

### 5.4 选中之后再建 client endpoint

选中的 `EndpointConfig` 在 handler 里变成 `EndpointDesc`：

| 字段                                                       | 转换                                                                    |
| -------------------------------------------------------- | --------------------------------------------------------------------- |
| `placement=device/host`                                  | `ENDPOINT_LOC_TYPE_DEVICE` / `HOST`。device 再填设备位置                     |
| `roce` / `ub_ctp` / `uboe` / `ub_rtp` / `hccs` / `ubmem` | `COMM_PROTOCOL_ROCE` / `UBC_CTP` / `UBOE` / `UBG` / `HCCS` / `UB_MEM` |
| `roce`、`uboe`                                            | `comm_id` 解析成 IP                                                      |
| `hccs`、数字形式的 `ubmem`                                     | `comm_id` 解析成 device id                                               |
| `ub_ctp`、`ub_rtp`                                        | `comm_id` 解析成 EID                                                     |

单通道 `DirectClientHandler` 对这一对调用一次 `HixlCSClientCreate`。`num_workers` 大于 1 且类型不是 `ubmem` 时，`DirectMultiChannelHandler` 按 `num_workers` 各创建一次。UB handler 按每对 `CommType` 各调用一次。`HixlCSClient::InitBaseClient` 对选中的本地边再执行 `Endpoint::Initialize`，日志同样是 `EndpointCreate start`。这是建链用的 client endpoint，和初始化时为监听创建的那批不是同一个对象。

`HixlClient::Initialize` 返回后，`HixlClient::Connect` 调用 `HixlCSClientConnect` 完成建链。UB lazy 模式不在这一步建链，把 `HixlCSClientConnect` 推迟到传输。

---

## 维护者回写表

改生成或选边逻辑时，先改代码，再按下表回写，不要只改第 4.1 节的结果表。

| 改动落点                             | 回写位置    | 源文件                                                                                                   |
| -------------------------------- | ------- | ----------------------------------------------------------------------------------------------------- |
| 引擎选择                             | 第 1 节   | `engine_factory.cc`                                                                                   |
| 是否进入自动生成、选 V1 还是 V2              | 第 3 节   | `endpoint_generator.cc` 的 `AutoGenEndpointList`、`endpoint_generator_base.cc` 的 `Create`、`soc_type.cc` |
| `protocol_desc`、topo、nic topo 解析 | 第 2 节   | `hixl_options.cc`、`endpoint_generator_base.cc`                                                        |
| 常见 `protocol_desc` 的最终边          | 第 4.1 节 | 随第 4.2–4.4 节的行为一起改结果表                                                                                  |
| ScaleOut 边                       | 第 4.2 节 | `endpoint_generator_v2.cc` 的 `GenAutoScaleOutEndpoints` 及 `GenDefaultUbg/UboeEndpointConfig`          |
| UB CTP 的 topo、NPU、rootinfo、边     | 第 4.3 节 | `local_comm_res_generator_v1.cc`、`rootinfo_builder_generator_v1.cc`                                   |
| Host RoCE、ubmem、过滤               | 第 4.4 节 | `host_roce_endpoint_generator.cc`、`AppendRequestedUbMemEndpoint`、`FilterEndpointsByProtocolDescList`  |
| 选边和创建 endpoint                   | 第 5 节   | `endpoint_matcher.cc`、`hixl_client.cc`、`client_handler_factory.cc`                                    |

---

## 自动生成与选边时序

范围是 HixlEngine：初始化时得到 `endpoint_list`，`Connect` 之前由 `EndpointMatcher` 选边并创建 client endpoint。不展开 V1 的生成步骤。

```mermaid
sequenceDiagram
    autonumber
    actor App
    participant Factory as EngineFactory
    participant Eng as HixlEngine
    participant Gen as EndpointGenerator
    participant V2 as EndpointGeneratorV2
    participant Srv as HixlServer
    participant Cli as HixlClient
    participant Match as EndpointMatcher

    App->>Factory: Initialize(options)
    Factory->>Factory: HixlOptions::Parse
    Note over Factory: 解析 GlobalResourceConfig、protocol_desc、topo_file_path<br/>没有 LocalCommRes 时读 local_comm_res_path

    alt EnableUseFabricMem=1
        Factory-->>Eng: 构造 HixlEngine，此时还不生成边
    else LocalCommRes 非空
        alt version 为 1.3
            Factory-->>Eng: 构造 HixlEngine，此时还不生成边
        else 版本不是 1.3
            Factory-->>App: CommEngine。不再看 protocol_desc、BufferPool、SoC
        end
    else protocol_desc 非空
        Factory-->>Eng: 构造 HixlEngine，此时还不生成边
    else BufferPool=0:0 且 hcomm >= 9.1.0
        Factory-->>Eng: 构造 HixlEngine，此时还不生成边
    else SoC=kDefault
        Factory-->>Eng: 构造 HixlEngine，此时还不生成边
    else 其余情况
        Factory-->>App: CommEngine，不调用 BuildEndpointList
    end
    Note over Eng,Gen: 下面只在选中 HixlEngine 时继续

    Eng->>Gen: BuildEndpointList
    alt JSON 同时有字符串 net_instance_id 和非空 endpoint_list
        Gen->>Gen: 解析手工列表，按 protocol_desc 过滤
        opt HCCL_INTRA_ROCE_ENABLE=1
            Gen->>Gen: 只保留 protocol=roce
        end
        Note over Gen: 滤空返回 PARAM_INVALID，不改走 AutoGen
    else 没有可用的 endpoint_list
        Gen->>Gen: aclrtGetDeviceCount
        alt 设备数为 0
            Gen-->>Eng: PARAM_INVALID，要求用户提供 endpoint_list
        else 能看到 NPU
            Gen->>Gen: AutoGenEndpointList
            Gen->>Gen: GetSocType，再 EndpointGeneratorBase::Create
            alt Ascend910B 或 Ascend910_93
                Note over Gen: EndpointGeneratorV1，本文不展开
            else 其他型号，含 A5
                V2->>V2: EndpointGeneratorV2::AutoGen
                alt HCCL_INTRA_ROCE_ENABLE=1
                    V2->>V2: 只生成 roce:host，ScaleOut、UB、ubmem 都不跑
                else 未开 intra RoCE
                    V2->>V2: GenAutoScaleOutEndpoints
                    alt protocol_desc 为空
                        V2->>V2: 按 InterconType 最多一条 uboe 或 ub_rtp
                        Note over V2: 查不到或不适合出边则跳过，UB 继续<br/>GetInterconType 失败或类型非法则 AutoGen 失败
                    else 同时写了 uboe:device 和 ub_rtp:device
                        V2-->>Eng: PARAM_INVALID，UB 不再执行
                    else 只写了其中一个
                        V2->>V2: 按该取值生成，并与 InterconType 核对
                        Note over V2: 不一致或 EID、IP、net_instance_id 失败则 UB 不跑
                    else 非空但两个都没有
                        V2->>V2: 不出 ScaleOut 边，UB 继续
                    end
                    Note over V2: 下面只在 ScaleOut 成功返回后继续。冲突或核对失败时 UB、Host RoCE、ubmem 都不跑
                    V2->>V2: AppendUbCtpEndpoints
                    alt 非空且没有 ub_ctp、ub_ctp:device、ub_ctp:host
                        Note over V2: 不进入 UB
                    else 进入 UB
                        alt topo_file_path 为空
                            V2->>V2: 按 mainboard id 在 driver/topo/950 选默认文件
                        else 用户指定了 topo
                            V2->>V2: 使用该 JSON。须为不超过 1 MiB 的普通文件
                        end
                        V2->>V2: GenerateLocalCommRes
                        Note over V2: 空或只有 ub_ctp:device 为 device 边<br/>ub_ctp 或 ub_ctp:host 为 device 加 host<br/>没有 CLOS 不单独失败
                    end
                    opt protocol_desc 含 roce:host
                        V2->>V2: 按 nic_topo_path 或 DCMI 生成 roce:host
                    end
                    opt protocol_desc 含 ubmem，或 EnableUseFabricMem 把它改成只有 ubmem
                        V2->>V2: 追加一条 device ubmem，comm_id 为物理设备号
                    end
                    V2->>V2: 按 protocol_desc 过滤
                    Note over V2: 空描述保留 ScaleOut 和 UB<br/>非空只留写到的取值，滤空则失败<br/>裸 ub_ctp 还要求 device 和 host 都在
                end
            end
            alt 生成结果为空
                Gen-->>Eng: PARAM_INVALID
            else 生成结果非空
                Gen->>Gen: 给 placement=device 的边补本机信息
            end
        end
    end

    Eng->>Srv: HixlServer::Initialize(endpoint_list)
    Srv->>Srv: HixlCSServerCreate，进入 HixlCSServer::Initialize
    loop 本地每一条 EndpointConfig
        Srv->>Srv: Endpoint::Initialize，日志 EndpointCreate start
    end
    Note over Srv: HixlCSServer 注册 kMatchEndpointReq、kCreateChannelReq 等
    opt port 大于 0
        Srv->>Srv: RegisterProcessors 注册 kGetEndpointInfoReq
        Srv->>Srv: HixlCSServerListen
    end
    Note over Eng,Srv: 对端进程各自做完上面的初始化，两边互不等待

    App->>Cli: Connect(remote)
    Cli->>Srv: TCP，kGetEndpointInfoReq
    Srv-->>Cli: 序列化后的 EndpointConfig 列表，不是已创建的 handle
    Cli->>Match: MatchEndpoints(本端列表, 对端列表)
    Match->>Match: 只比较两边第一条 net_instance_id

    alt 第一条相同，同实例
        opt 两边 ub_ctp 全是 device，且能配出一对 D2D
            Match->>Match: 直接选 UB_D2D，不再看优先级表
            Note over Match: link_priority 只决定这条 D2D<br/>缺省 PEER2NET，dst_eid 非空是 mesh
        end
        opt 上面没有配出
            Match->>Match: ubmem，然后 ub_ctp 组，再 hccs:device
            Match->>Match: uboe:device，ub_rtp:device，roce:device，roce:host
            Note over Match: 某一行两边都有就停<br/>UB 组最多 D2D、H2D、D2H、H2H 四对
        end
    else 第一条不同，跨实例
        Match->>Match: 跳过 ub_ctp、HCCS、ubmem
        Match->>Match: uboe:device，ub_rtp:device，roce:device，roce:host
    end

    alt 一条规则都没配上
        Match-->>App: Connect 失败
    else 已选出一对或多对
        Cli->>Cli: 只为选中的本地边再 EndpointCreate
        Cli->>Cli: HixlCSClientConnect 建链
        Note over Cli: UB lazy 把这一步推迟到传输
    end
```

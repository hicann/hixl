# HIXL接口

## 产品支持情况

<!-- npu="950" id1 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1 -->
<!-- npu="A3" id2 -->
- Atlas A3系列产品：支持
<!-- end id2 -->
<!-- npu="910b" id3 -->
- Atlas A2 推理系列产品/Atlas A2 训练系列产品：支持
<!-- end id3 -->

<!-- npu="910b" id37 -->
说明：针对Atlas A2系列产品，仅支持Atlas 800I A2推理服务器、A200I A2 Box异构组件。
<!-- end id37 -->

## Hixl构造函数

**功能说明**

创建Hixl对象。

**函数原型**

```python
__init__()
```

**参数说明**

无

**调用示例**

```python
import hixl
engine = hixl.Hixl()
```

**返回值说明**

正常情况下返回Hixl实例。

**约束说明**

- 如果Hixl对象在销毁前未调用finalize，析构函数会自动调用finalize进行资源清理。但仍建议显式调用finalize以确保资源按预期释放。

## initialize

**功能说明**

初始化HIXL，在调用其他接口前需要先调用该接口。

**函数原型**

```python
initialize(local_engine: str, options: Dict[str, str] = {}) -> int
```

**参数说明**

| 参数名称 | 数据类型 | 取值说明 |
| --- | --- | --- |
| local_engine | str | HIXL标识，在所有参与建链的范围内需要确保唯一。如果是ipv4，格式为host\_ip:host\_port或host\_ip。如果是ipv6，格式为[host\_ip]:host\_port或[host\_ip]。不建议配置为回环IP，在多个HIXL交互场景，回环IP容易冲突。<br>当设置host\_port且host\_port>0时代表当前HIXL作为Server端，需要对配置端口进行侦听。如果没设置host\_port或者host\_port<=0代表是Client，不启动侦听。<br>named engine：传入非ip:port格式的唯一字符串（如node-0；IPv6 地址形式 [ip] 或 [ip]:port 视为地址），未配置 connect_config.listen_info 时初始化自动探测IP并自动分配端口，始终作为Server端侦听，实际地址通过export\_local\_md导出；名字不含':'、'/'、空格、制表符及控制字符，长度1~255字节；可通过GlobalResourceConfig的connect\_config.listen\_info指定侦听地址。 |
| options | Dict[str, str] | HIXL初始化参数字典（key-value均为字符串）。支持的选项及取值见 [options选项说明](#options选项说明)。 |

<a id="options选项说明"></a>

**options选项说明**

`options` 为 key-value 字符串字典，key 为下表的"选项键"，value 均为字符串。取值与约束见后续各选项小节，各产品支持的选项见下方的"各产品支持的选项"。

**表 1** options清单

| 选项键 | 常量 | 取值格式 | 必选/可选 | 默认值 | 说明 |
| --- | --- | --- | --- | --- | --- |
| `"EnableUseFabricMem"` | `OPTION_ENABLE_USE_FABRIC_MEM` | `"0"`/`"1"` | 可选 | 不配置（不开启） | 开启Fabric Mem模式，见 [EnableUseFabricMem](#option_enable_use_fabric_mem)。 |
| `"BufferPool"` | `OPTION_BUFFER_POOL` | `"${BUFFER_NUM}:${BUFFER_SIZE}"`，单位MB | 可选 | `"4:8"` | 中转内存池配置，见 [BufferPool](#option_buffer_pool)。 |
| `"RdmaTrafficClass"` | `OPTION_RDMA_TRAFFIC_CLASS` | 整数，[0,255]且为4的整数倍 | 可选 | `132` | RDMA网卡traffic class，见 [RDMA配置](#option_rdma)。 |
| `"RdmaServiceLevel"` | `OPTION_RDMA_SERVICE_LEVEL` | 整数，[0,7] | 可选 | `4` | RDMA网卡service level，见 [RDMA配置](#option_rdma)。 |
| `"AutoConnect"` | `OPTION_AUTO_CONNECT` | `"0"`/`"1"` | 可选 | 不配置（不开启） | 自动建链模式，见 [AutoConnect](#option_auto_connect)。 |
| `"GlobalResourceConfig"` | `OPTION_GLOBAL_RESOURCE_CONFIG` | JSON字符串 | 可选 | 不配置 | 全局资源配置，见 [GlobalResourceConfig](#option_global_resource_config)。 |
| `"LocalCommRes"` | `OPTION_LOCAL_COMM_RES` | JSON字符串 | 可选 | 不配置 | 本地通信资源，见 [LocalCommRes](#option_local_comm_res)。 |

**各产品支持的选项**

<!-- npu="910b" id59 -->
- Atlas A2系列产品：`BufferPool`、`RdmaTrafficClass`、`RdmaServiceLevel`、`AutoConnect`、`GlobalResourceConfig`、`LocalCommRes`。
<!-- end id59 -->
<!-- npu="A3" id60 -->
- Atlas A3系列产品：`EnableUseFabricMem`、`BufferPool`、`RdmaTrafficClass`、`RdmaServiceLevel`、`AutoConnect`、`GlobalResourceConfig`、`LocalCommRes`。
<!-- end id60 -->
<!-- npu="950" id61 -->
- Ascend 950PR&950DT系列产品：`EnableUseFabricMem`、`RdmaTrafficClass`、`RdmaServiceLevel`、`AutoConnect`、`GlobalResourceConfig`、`LocalCommRes`。
<!-- end id61 -->

> 说明：`RdmaTrafficClass`、`RdmaServiceLevel` 仅适用于RoCE场景。

> 说明：环境变量请参考[HCCL环境变量参考](https://gitcode.com/cann/hccl/blob/master/docs/zh/user_guide/hccl_env/README.md)，ranktable请参考《[HCCL集合通信库](https://gitcode.com/cann/hccl/blob/master/docs/zh/user_guide/README.md)》。

<a id="option_enable_use_fabric_mem"></a>

**EnableUseFabricMem（OPTION_ENABLE_USE_FABRIC_MEM）**

- 选项键：`"EnableUseFabricMem"`。
- 取值：`"0"`表示不开启Fabric Mem模式；`"1"`表示开启Fabric Mem模式。
- 默认值：不配置（不开启）。
- 作用：开启Fabric Mem模式，适用于需要使用HCCS进行D2RH、RH2D传输的场景。
- 约束：
  - 集群场景下，所有节点的配置值需保持一致。
  - 与 `"BufferPool"` 同时配置时，`"BufferPool"` 仅支持 `"0:0"`（关闭中转内存池）。
- 示例：

```python
import hixl

options = {
    hixl.OPTION_ENABLE_USE_FABRIC_MEM: "1"
}
```

<a id="option_buffer_pool"></a>

**BufferPool（OPTION_BUFFER_POOL）**

- 选项键：`"BufferPool"`。
- 取值：`"${BUFFER_NUM}:${BUFFER_SIZE}"`，单位MB；配置为 `"0:0"` 时关闭中转内存池。
- 默认值：`"4:8"`。
- 作用：配置中转内存池并开启中转传输模式，适用于需要使用中转buffer进行传输的场景，例如RDMA注册Host内存大小受限，或多个小块内存（如128K）需要经中转提升性能。
- 约束：
  - 与 `"EnableUseFabricMem"` 同时配置时，本选项仅支持 `"0:0"`（关闭中转内存池）。
  - 所有使用该配置的位置需填写相同的值。
  - 并发场景下建议增大 `${BUFFER_NUM}`。
  <!-- npu="A3,910b" id51 -->
  - 配置为 `"0:0"` 且hcomm/toolkit版本大于等于9.1.0时，HIXL使用HixlCS能力进行建链，默认不限制链路数，可通过 channel_pool.max_channel 限制本端作为 client 主动建出的链路数。
  - Atlas A2系列产品场景下，若不配置本选项，Server侧采用HCCS传输协议时仅支持D2D。
  <!-- end id51 -->
- 示例：

```python
import hixl

options = {
    hixl.OPTION_BUFFER_POOL: "4:8"
}
```

<a id="option_rdma"></a>

**RDMA配置（OPTION_RDMA_TRAFFIC_CLASS / OPTION_RDMA_SERVICE_LEVEL）**

- 选项键：`"RdmaTrafficClass"`、`"RdmaServiceLevel"`。
- 取值：
  - `"RdmaTrafficClass"`：整数，取值范围[0,255]，且必须为4的整数倍。
  - `"RdmaServiceLevel"`：整数，取值范围[0,7]。
- 默认值：`"RdmaTrafficClass"` 默认 `132`；`"RdmaServiceLevel"` 默认 `4`。
- 作用：配置RDMA网卡的traffic class与service level，分别与环境变量 `HCCL_RDMA_TC`、`HCCL_RDMA_SL` 功能相同。两者同时配置时以本选项为准；仅配置一方时以配置的一方为准。
- 约束：适用于RoCE场景。
- 示例：

```python
import hixl

options = {
    hixl.OPTION_RDMA_TRAFFIC_CLASS: "132",
    hixl.OPTION_RDMA_SERVICE_LEVEL: "4"
}
```

<a id="option_auto_connect"></a>

**AutoConnect（OPTION_AUTO_CONNECT）**

- 选项键：`"AutoConnect"`。
- 取值：`"0"`表示不开启Auto Connect模式；`"1"`表示开启Auto Connect模式。
- 默认值：不配置（不开启）。
- 作用：开启后可跳过建链直接进行传输。
- 约束：传输发生异常或对端销毁后会自动清理异常链路；对端销毁依赖心跳机制检测，心跳间隔默认10s。
- 示例：

```python
import hixl

options = {
    hixl.OPTION_AUTO_CONNECT: "1"
}
```

<a id="option_global_resource_config"></a>

**GlobalResourceConfig（OPTION_GLOBAL_RESOURCE_CONFIG）**

- 选项键：`"GlobalResourceConfig"`。
- 取值：JSON字符串。
- 默认值：不配置。
- 作用：配置HIXL全局资源，包含通信资源与建链、数据传输批次、Fabric Mem、异步建链/断链连接池、链路池，以及本地通信资源文件（与 [LocalCommRes](#option_local_comm_res) 配套）等，全部字段见下表。

**表 GlobalResourceConfig 字段清单**

| 字段名 | 数据类型 | 必选/可选 | 简介 |
| --- | --- | --- | --- |
| comm_resource_config.protocol_desc | 字符串或字符串数组 | 可选 | 限定可用的通信协议与通信设备位置范围，详见 [protocol_desc](#grc_protocol_desc)。 |
| comm_resource_config.link_priority | 字符串或单元素字符串数组 | 可选 | 同实例UB CTP的D2D链路优先级，严格大写，默认`"PEER2NET"`，详见[link_priority](#grc_link_priority)。 |
| comm_resource_config.listen_port | JSON数字或纯数字字符串 | 可选 | device侧网卡监听端口，详见 [listen_port](#grc_listen_port)。 |
| comm_resource_config.qos | 数字 | 可选 | 通信协议qos，详见 [qos](#grc_qos)。 |
| comm_resource_config.max_active_channels | 数字 | 可选 | CS场景下设备侧同时活跃传输通道数量，详见 [max_active_channels](#grc_max_active_channels)。 |
| roce_config.hixl_backend | 布尔 | 可选 | 控制`roce:host`是否使用HIXL原生verbs路径，默认false，详见 [hixl_backend](#grc_hixl_backend)。 |
| roce_config.retry_cnt | 数字或十进制数字字符串 | 可选 | RDMA重传次数上限，范围[1, 7]，默认7，优先级高于环境变量`HCCL_RDMA_RETRY_CNT`，详见 [roce](#grc_roce)。 |
| roce_config.timeout | 数字或十进制数字字符串 | 可选 | RDMA重传超时指数，范围[5, 20]，默认20，优先级高于环境变量`HCCL_RDMA_TIMEOUT`，详见 [roce](#grc_roce)。 |
| comm_resource_config.multi_channel.num_workers | 数字 | 可选 | 多通道并发传输的worker数，详见 [multi_channel](#grc_multi_channel)。 |
| comm_resource_config.multi_channel.split_batch_size | 数字 | 可选 | 多通道并发传输的buffer拆分粒度，详见 [multi_channel](#grc_multi_channel)。 |
| comm_resource_config.nic_topo_path | 字符串 | 可选 | 指定Host RoCE网卡与device设备的亲和关系，详见[nic_topo_path](#grc_nic_topo_path)。 |
| transfer_config.max_transfer_count_per_batch | 数字或十进制数字字符串 | 可选 | 单个内部传输批次最多包含的buffer数量，详见 [max_transfer_count_per_batch](#grc_transfer_batch)。 |
| fabric_memory.max_capacity | 数字或数字字符串 | 可选 | 虚拟内存池大小，详见 [fabric_memory](#grc_fabric_memory)。 |
| fabric_memory.start_address | 数字或数字字符串 | 可选 | 虚拟内存池起始地址，详见 [fabric_memory](#grc_fabric_memory)。 |
| fabric_memory.task_stream_num | 数字或数字字符串 | 可选 | 单个任务使用的流数量，详见 [fabric_memory](#grc_fabric_memory)。 |
| fabric_memory.enable_aicpu_unfold | 布尔 | 可选 | 是否由AI CPU展开，详见 [fabric_memory](#grc_fabric_memory)。 |
| connect_pool.thread_num | 数字或数字字符串 | 可选 | 连接池线程数量，详见 [connect_pool](#grc_connect_pool)。 |
| connect_pool.task_queue_capacity | 数字或数字字符串 | 可选 | 连接池任务队列容量，详见 [connect_pool](#grc_connect_pool)。 |
| channel_pool.max_channel | 数字或数字字符串 | 可选 | 最大链路个数，详见 [channel_pool](#grc_channel_pool)。 |
| channel_pool.high_waterline | 数字或数字字符串 | 可选 | 链路回收高水位阈值，仅通信域模式，详见 [channel_pool](#grc_channel_pool)。 |
| channel_pool.low_waterline | 数字或数字字符串 | 可选 | 链路回收低水位阈值，仅通信域模式，详见 [channel_pool](#grc_channel_pool)。 |
| connect_config.listen_info | 字符串 | 可选 | named engine 的侦听地址，端口 [1,65535]，建议使用非通配、非回环、非链路本地的地址，详见 [connect_config](#grc_connect_config)。 |
| connect_config.timeout | 整数或数字字符串 | 可选 | 内部隐式建链的超时时间（ms），[1,3600000]，默认 3000，`TransferSync` 未配置时沿用其 `timeout_in_millis` 入参，详见 [connect_config](#grc_connect_config)。 |
| tls_config.cert_file | 字符串 | TLS启用时必选 | 控制面TCP TLS证书文件路径，详见 [tls_config](#grc_tls_config)。 |
| tls_config.key_pem | 字符串 | TLS启用时必选 | 控制面TCP TLS私钥PEM内容，单份内容最大64KB，超过时返回参数错误，详见 [tls_config](#grc_tls_config)。 |
| tls_config.ca_file | 字符串 | TLS启用时必选 | 用于校验对端证书的CA文件路径，详见 [tls_config](#grc_tls_config)。 |
| tls_config.ciphers | 字符串 | 可选 | OpenSSL加密套件，仅对TLS 1.2生效，详见 [tls_config](#grc_tls_config)。 |
| local_comm_res_path | 字符串 | 可选 | 本地通信资源JSON文件路径，与LocalCommRes配套，详见 [local_comm_res_path](#grc_local_comm_res_path)。 |
| topo_file_path | 字符串 | 可选 | 自动生成LocalCommRes时使用的硬件拓扑JSON文件路径，详见 [topo_file_path](#grc_topo_file_path)。 |

**产品支持情况**

<!-- npu="950" id70 -->
- `comm_resource_config.link_priority`：仅支持Ascend 950PR&950DT系列产品。
<!-- end id70 -->
<!-- npu="950" id69 -->
- `comm_resource_config.nic_topo_path`：仅支持Ascend 950PR&950DT系列产品。
<!-- end id69 -->
<!-- npu="950,A3" id67 -->
- `fabric_memory.*`：仅支持Atlas A3系列产品、Ascend 950PR&950DT系列产品。
<!-- end id67 -->
<!-- npu="A3,910b" id68 -->
- `channel_pool.high_waterline`、`channel_pool.low_waterline`：仅通信域模式下支持Atlas A2系列产品、Atlas A3系列产品。
<!-- end id68 -->

**详细说明与使用示例**

**通信资源与建链（`comm_resource_config.*`）**

<a id="grc_protocol_desc"></a>

- **protocol_desc**：配置可使用的通信协议以及通信设备位置范围。UB CTP纯URMA模式可使用 `ub_ctp`，其他配置使用 `${protocol}:${placement}`。
  - 支持值：`"ub_ctp"`、`"ubmem"`、`"roce:device"`、`"hccs:device"`、`"ub_ctp:device"`、`"ub_ctp:host"`、`"uboe:device"`、`"ub_rtp:device"`、`"roce:host"`。
  - 过滤行为：配置后会对 `LocalCommRes` 中显式配置的 `endpoint_list` 和自动生成的 `endpoint_list` 按该范围进行过滤；显式配置的 `LocalCommRes` 在未配置本字段时不进行额外过滤。
  <!-- npu="950" id62 -->
  - Ascend 950PR&950DT系列产品说明：
    - 未配置该字段或`protocol_desc`配置为空时，HIXL会尝试生成`"ub_ctp:device"`、`"uboe:device"`、`"ub_rtp:device"`所需的LocalCommRes资源，且不对生成结果过滤。
    - 仅配置`"ub_ctp:device"`时，自动生成Device UB资源，Host内存通过UBMEM映射到Device地址后使用Device UB链路传输；同时配置`"ub_ctp:device"`和`"ub_ctp:host"`时，自动生成Device+Host UB资源并使用纯URMA路径；配置`"ub_ctp"`与上述组合等价；单独配置`"ub_ctp:host"`时仅保留Host UB CTP Endpoint。
    - 显式配置`"roce:host"`时，hixl engine会生成Host RoCE所需的资源。可配置`nic_topo_path`指定亲和关系；满足部分条件时，未配置`nic_topo_path`将按DCMI接口探测结果自动选择，具体详见[nic_topo_path](#grc_nic_topo_path)。
    - 显式配置`"ubmem"`时，自动生成Device ubmem endpoint。
    - 环境变量中设置`HCCL_INTRA_ROCE_ENABLE=1`时，表示仅使用RoCE进行传输，此时无论protocol_desc配置了什么，都只使用RoCE进行传输。
  <!-- end id62 -->
  - 手工配置 `LocalCommRes` 时，`"ub_ctp"` 要求同时提供Device和Host UB CTP Endpoint。
  <!-- npu="950,A3" id66 -->
  - `ubmem` 仅支持超节点内传输，仅支持Atlas A3系列产品、Ascend 950PR&950DT系列产品（当前仅支持单server内），对于Atlas A3系列产品，如果要使能跨超节点自动选择roce协议，需要同时配置为 `["ubmem", "roce:device"]`；
  <!-- end id66 -->

<a id="grc_link_priority"></a>

- **link_priority**：配置同实例`ub_ctp`的D2D建链优先级。取值严格大写，仅支持`"PEER2NET"`（CLOS）和`"PEER2PEER"`（fullmesh直连），不转换大小写或去除空白。
  - 支持字符串或单元素字符串数组，例如`"PEER2NET"`或`["PEER2NET"]`。空字符串、空数组、多元素数组、非法值或类型均返回`PARAM_INVALID`。
  - 未配置时默认`"PEER2NET"`，双类型可匹配时优先CLOS；配置`"PEER2PEER"`可恢复原有直连优先行为。优先类型无法匹配时自动回落，同类型内沿用既有平面选择顺序。
  - 在默认生成设备侧UB CTP资源的场景下，未配置`comm_resource_config.protocol_desc`时，本字段同样生效，无需显式指定协议。
  - 当前每个通信方向仍只选择一条链路。本字段仅影响同实例UB CTP的D2D链路选择。
  - 默认行为变更：同时存在可匹配的CLOS与fullmesh链路时，默认由fullmesh优先改为CLOS优先。

```python
options = {
    "GlobalResourceConfig": '{"comm_resource_config.protocol_desc":["ub_ctp:device"],'
                            '"comm_resource_config.link_priority":"PEER2PEER"}'
}
```

仅配置链路优先级、保留默认协议选择的示例：

```python
options = {
    "GlobalResourceConfig": '{"comm_resource_config.link_priority":"PEER2PEER"}'
}
```

<a id="grc_listen_port"></a>

- **listen_port**：配置device侧网卡监听端口，取值范围[1, 65535]。使用说明如下。

<!-- npu="910b" id56 -->
  - Atlas A2系列产品：未配置时，固定使用 `16666` 端口。
<!-- end id56 -->
<!-- npu="A3" id57 -->
  - Atlas A3系列产品：未配置时，固定使用 `16666` 端口。
<!-- end id57 -->
<!-- npu="950" id58 -->
  - Ascend 950PR&950DT系列产品：未配置时，由底层通信组件自动选择可用端口，HIXL自动查询实际监听端口。
<!-- end id58 -->

<a id="grc_qos"></a>

- **qos**：配置通信协议qos，取值范围[0, 7]，未配置时默认为0。

<a id="grc_max_active_channels"></a>

- **max_active_channels**：CS场景下配置设备侧同时活跃传输通道数量，取值范围[1, 8192]，未配置时默认值为128。每个active channel消耗2个Stream资源，配置值需结合当前卡形态的Stream资源上限及业务中已创建的Stream数量预留余量；不同卡形态的Stream资源上限参见《[Runtime运行时API](https://gitcode.com/cann/runtime/blob/master/docs/zh/api_ref/README.md)》中的aclrtCreateStream。超出[1, 8192]时initialize返回参数错误。

<a id="grc_hixl_backend"></a>

- **roce_config.hixl_backend**：控制Host RoCE（`roce:host`）通信路径是否使用HIXL原生RDMA verbs实现。
  - 取值：布尔值（`true`或`false`），未配置时默认为`false`。传入非布尔类型时初始化返回`PARAM_INVALID`。
  - 生效范围：仅对`roce:host`端点生效；设为`false`时沿用原有HCOMM实现，设为`true`时由HIXL直接调用RDMA verbs执行建链与单边传输。其他协议（如`roce:device`、`hccs:device`、`ub_ctp`、`ubmem`）不受本字段影响。
  - 建链约束：通信两端（服务端与客户端）的该配置须保持一致，且两端端点均为`roce:host`；配置不一致或对端非`roce:host`时，建链或客户端创建将返回失败。

使用示例：

```json
{
    "comm_resource_config.protocol_desc": ["roce:host"],
    "roce_config.hixl_backend": true
}
```

<a id="grc_roce"></a>

- **roce_config.retry_cnt / roce_config.timeout**：RoCE RDMA重传配置。
  - `retry_cnt`：取值范围[1, 7]，默认7。配置RDMA RC QP硬重传次数上限（对应`ibv_qp_attr.retry_cnt`）；显式配置时优先级高于环境变量`HCCL_RDMA_RETRY_CNT`，未配置时回退读取`HCCL_RDMA_RETRY_CNT`（仍未设置则使用默认值7）。
  - `timeout`：取值范围[5, 20]，默认20。配置RDMA RC QP ACK超时指数（对应`ibv_qp_attr.timeout`，单次ACK超时约为 $4.096\ \mu\text{s} \times 2^{\text{timeout}}$）；显式配置时优先级高于环境变量`HCCL_RDMA_TIMEOUT`，未配置时回退读取`HCCL_RDMA_TIMEOUT`（仍未设置则使用默认值20）。

使用示例：

```json
{
    "comm_resource_config.protocol_desc": ["roce:host"],
    "roce_config.hixl_backend": true,
    "roce_config.retry_cnt": 7,
    "roce_config.timeout": 20
}
```

<a id="grc_multi_channel"></a>

- **multi_channel.num_workers / multi_channel.split_batch_size**：多通道并发传输配置。
  - `num_workers`：取值范围[1, 16]，默认值1（关闭多通道）。配置后，对UBOE、UB_RTP、Host RoCE、UB_CTP、HCCS和Device RoCE协议在建链时创建N个独立CS client，同步传输和异步传输均支持多通道并发，提升小包场景带宽。worker数越大占用的线程、Stream等设备资源越多，建议不超过8。
  - `split_batch_size`：取值范围[1, 4294967295]，默认值128。当单次传输的buffer数量大于split_batch_size时启用多通道拆分，拆分后的实际worker数由num_workers和buffer数量共同决定，不超过num_workers。

使用示例：

```sh
{
    "comm_resource_config.protocol_desc": ["ub_ctp:device", "ub_ctp:host"], //可选，限定可用的通信协议与通信设备位置范围
    "comm_resource_config.listen_port": "26666", //可选，device侧网卡监听端口，取值范围[1, 65535]
    "comm_resource_config.qos": 0, //可选，通信协议qos，取值范围[0, 7]，默认0
    "comm_resource_config.max_active_channels": "128", //可选，CS场景下设备侧同时活跃传输通道数量，取值范围[1, 8192]，默认128
    "comm_resource_config.multi_channel.num_workers": 1, //可选，多通道并发传输的worker数，取值范围[1, 16]，默认1
    "comm_resource_config.multi_channel.split_batch_size": 128 //可选，多通道并发传输的buffer拆分粒度，取值范围[1, 4294967295]，默认128
}
```

<a id="grc_nic_topo_path"></a>

- **nic_topo_path**（`comm_resource_config.nic_topo_path`）：指定Host RoCE网卡与device设备的亲和关系，取值为主机网卡拓扑JSON文件路径。空串视为未配置。本字段仅未指定LocalCommRes时生效；已通过`LocalCommRes`或`local_comm_res_path`指定本地通信资源时，不会读取本字段，也不校验该路径。
  - 配置非空路径时，使用该JSON文件指定亲和关系。目标文件必须是大小在[1字节,1MiB]范围内的普通文件。文件不存在、不是普通文件、为空、超出大小或无法打开时，Initialize失败。JSON内容在生成Host RoCE端点时校验，内容不合法则生成失败。
  - 不配置或配置为空串时，会尝试使用DCMI接口探测网卡亲和性。仅server、pod产品形态且HDK版本不低于`26.2.RC1.B082`、1825版本不低于`SP560 1.0.1.1.B031`时，hixl engine按DCMI探测结果自动选择Host RoCE网卡。如果DCMI不支持或选不出可用IPv4网卡时，生成失败。
  - JSON文件为对象，每个成员描述一张NPU对应的网卡亲和关系。

| 字段 | 含义 | 约束 |
| --- | --- | --- |
| key | `npu:<user_device_id>` | `user_device_id`为用户可见设备号（`aclrtGetDevice`的返回值，受`ASCEND_RT_VISIBLE_DEVICES`影响），须为十进制非负整数。重复key以后出现的值为准 |
| value | 长度为2的数组`[preferred, avail]` | `preferred`为优先网卡，仅支持配置1个。网卡名为ibverbs设备名（例如`hrn5_0`，可通过`hiroce5 gids`查看NPU对应的ib_dev名），不能为空，长度不超过63个字符。`avail`为备选网卡，预留字段，当前不支持配置，填写空数组`[]` |

使用示例：

```json
{
    "comm_resource_config.nic_topo_path": "/path/to/nic_topo.json",
    "comm_resource_config.protocol_desc": ["roce:host"]
}
```

`nic_topo.json`内容示例：

```json
{
    "npu:0": [["hrn5_0"], []],
    "npu:1": [["hrn5_1"], []]
}
```

**数据传输批次（`transfer_config.*`）**

<a id="grc_transfer_batch"></a>

- **max_transfer_count_per_batch**：单个内部传输批次最多包含的buffer数量，超过该值时HIXL保持原始顺序自动分批。默认值1920，Host RoCE默认值为1022，对应Client的SQ/SCQ默认深度为1024。HIXL全局校验范围为[1, 32766]，HCCS/FabricMem范围为[1, 1920]。FabricMem两种模式都执行[1, 1920]校验：`fabric_memory.enable_aicpu_unfold=true` 时，该值控制AI CPU展开的逻辑批次和Notify边界；`false` 时，Host逐条连续提交 `aclrtMemcpyAsync`，不按该值分批或在该值边界同步。RoCE/URMA队列深度：Client的SQ/SCQ深度按 `max(64, nextPowerOfTwo(配置值 + 2))` 计算；Server的SQ/SCQ深度固定为64；RQ/RCQ不由HIXL下发，由Hcomm按协议和平台默认策略设置；队列深度的协议和硬件能力校验由Hcomm负责。CANN 9.2.0及以上版本支持该配置。

使用示例：

```sh
{
    "transfer_config.max_transfer_count_per_batch": 1920 //可选，单个内部传输批次最多包含的buffer数量，默认1920，Host RoCE默认1022
}
```

**Fabric Mem（`fabric_memory.*`）**

<a id="grc_fabric_memory"></a>

- **max_capacity**：虚拟内存池的大小，取值范围：(0, 1024]之间的整数，默认值32，单位TB，实际可用范围由底层决定。A3平台未显式配置`start_address`时默认限制在[40 TB, 80 TB)安全窗口内（上限40 TB，超过需显式配置`start_address`并确认驱动支持VA >= 80 TB）；若降级为2 TB分段预留，单块连续注册/申请的内存上限为2 TB。
- **start_address**：虚拟内存池起始地址，取值范围：[0, 1024]之间的整数，默认值40，单位TB。
- **task_stream_num**：单个任务使用的流数量，取值范围：[1, 8]，默认值1；enable_aicpu_unfold为true时仅支持1。
- **enable_aicpu_unfold**：是否由AI CPU展开，布尔类型，默认true。

使用示例：

```sh
{
    "fabric_memory.max_capacity": "128", //虚拟内存池的大小。取值范围：(0, 1024]之间的整数，默认值：32，单位TB，实际可用范围由底层决定
    "fabric_memory.start_address": "40", //虚拟内存池起始地址。取值范围：[0, 1024]之间的整数，默认值：40，单位TB
    "fabric_memory.task_stream_num": "1", //单个任务使用的流数量，取值范围：[1, 8]，默认值：1；enable_aicpu_unfold为true时仅支持1
    "fabric_memory.enable_aicpu_unfold": true //是否由AI CPU展开，布尔类型，默认true
}
```

**异步建链/断链连接池（`connect_pool.*`）**

<a id="grc_connect_pool"></a>

- **thread_num**：连接池线程数量，取值范围：[1, 64]之间的整数，默认值2。
- **task_queue_capacity**：连接池任务队列容量，取值范围：[1, 65535]之间的整数，默认值128。

使用示例：

```sh
{
    "connect_pool.thread_num": "2", //连接池线程数量。取值范围：[1, 64]之间的整数，默认值：2
    "connect_pool.task_queue_capacity": "256" //连接池任务队列容量。取值范围：[1, 65535]之间的整数，默认值：128
}
```

**控制面TLS（`tls_config.*`）**

<a id="grc_tls_config"></a>

同一进程中的多个HIXL实例必须使用一致的控制面TLS配置（包括TLS开关），否则初始化返回参数错误。如需更换配置，须先销毁进程内所有相关对象，再重新初始化。

- **cert_file**：控制面TCP TLS证书文件路径，字符串类型，TLS启用时必选。必须与key_pem成对配置；不成对时initialize返回参数错误，不会降级为明文。不配置任何`tls_config.*`字段时TLS关闭。
- **key_pem**：控制面TCP TLS私钥PEM内容，字符串类型，TLS启用时必选。必须与cert_file成对配置；不成对时initialize返回参数错误，不会降级为明文。单份PEM内容最大64KB，超过时initialize返回参数错误。
- **ca_file**：用于校验对端证书的CA文件路径，字符串类型，TLS启用时必选。
- **ciphers**：OpenSSL加密套件，字符串类型，可选，仅对TLS 1.2生效。例如`ECDHE-RSA-AES256-GCM-SHA384`，非法取值时initialize返回参数错误。

使用示例：

```jsonc
{
    "tls_config.cert_file": "/path/to/cert.pem", //TLS启用时必选，证书文件路径，必须与key_pem成对配置
    "tls_config.key_pem": "<PEM private key content>", //TLS启用时必选，私钥PEM内容，必须与cert_file成对配置
    "tls_config.ca_file": "/path/to/ca.pem" //TLS启用时必选，用于校验对端证书的CA文件路径
}
```

**链路池（`channel_pool.*`）**

<a id="grc_channel_pool"></a>

- **max_channel**：最大链路个数，取值范围：(0, 512]之间的整数，通信域模式下默认值512，HIXL_CS模式下不配置时不限制链路个数。
- **high_waterline**：链路回收的高水位阈值，取值范围：(0, 1)之间的小数，需要和channel_pool.low_waterline同时配置，仅通信域模式。
- **low_waterline**：链路回收的低水位阈值，即回收后保留的链路数比例，取值范围：(0, 1)之间的小数，需要小于高水位、与高水位同时配置，仅通信域模式。

HIXL_CS模式下只需配置max_channel，高低水位配置不生效。此时本端作为client最多保留max_channel条链路。已建立链路与在途建链合计达到max_channel时，建新链路前会销毁最久未使用的空闲链路（正在传输的链路不会被销毁）。如果池内链路全部在传输，或在途建链已占满名额，则本次建链返回RESOURCE_EXHAUSTED。显式 connect 会重建已销毁的链路。

通信域模式下链路池工作时，当链路数达到高水位阈值，选取 (当前链路数 - 低水位阈值对应的链路数) 条链路进行销毁（其中正在传输的链路不会被销毁）。相关参数计算如下：

```sh
高水位线对应的链路数 = max(1, floor(channel_pool.max_channel × channel_pool.high_waterline))
低水位线对应的链路数 = max(1, floor(channel_pool.max_channel × channel_pool.low_waterline))
```

在以下配置示例中，高水位对应的链路数=3，低水位对应的链路数=1。每次建链前检查当前链路数是否已达到3条，若已达到，则选取 (当前链路数 - 1) 条链路进行销毁（其中正在传输的链路不会被销毁）。

通信域模式使用示例：

```sh
{
    "channel_pool.max_channel": "10", //最大链路个数。取值范围：(0, 512]之间的整数，默认值：512
    "channel_pool.high_waterline": "0.3", //链路回收的高水位阈值，取值范围：(0, 1)之间的小数，需要和channel_pool.low_waterline同时配置
    "channel_pool.low_waterline": "0.1" //链路回收的低水位阈值，即回收后保留的链路数比例，取值范围：(0, 1)之间的小数，且需要小于高水位、与高水位同时配置
}
```

HIXL_CS模式使用示例，本端最多与100个远端engine保持链路：

```python
options = {
    hixl.OPTION_GLOBAL_RESOURCE_CONFIG: '{"channel_pool.max_channel": "100"}'
}
```

- 链路池约束：
  - 启用链路池机制时，集群内所有HIXL Engine均需配置本选项。
  - 调用transfer_sync或transfer_async接口时，若不存在可用链路，链路池会自动执行建链操作。
  - 链路池机制会引入额外的传输与建链开销，可能导致性能下降。
  - 高低水位回收仅通信域模式下支持配置，HIXL_CS等其他模式下只支持max_channel。
  - HIXL_CS模式下链路池只约束本端作为client建立的链路，不约束本端作为server接受的链路。

**本地通信资源文件（与 [LocalCommRes](#option_local_comm_res) 配套）**

<a id="grc_local_comm_res_path"></a>

- **local_comm_res_path**：本地通信资源JSON文件路径，文件内容格式与 `LocalCommRes` 相同。支持绝对路径和相对路径，相对路径基于进程当前工作目录解析。目标文件必须是大小在[1字节, 1MiB]范围内的普通文件。与 `LocalCommRes` 同时配置且 `LocalCommRes` 非空时，以 `LocalCommRes` 为准。

<a id="grc_topo_file_path"></a>

- **topo_file_path**：自动生成LocalCommRes时使用的硬件拓扑JSON文件路径。不配置或配置为空串时，HIXL按mainboard_id在默认拓扑目录中查找拓扑文件；配置非空路径时使用该文件。目标文件必须是大小在[1字节, 1MiB]范围内的普通文件，文件不存在、类型非法、超出大小或解析失败则initialize失败。已通过 `LocalCommRes` 或 `local_comm_res_path` 提供非空endpoint_list时（手动配置local_comm_res信息时），不会读取本字段，也不校验该路径。

使用示例：

```json
{
    "local_comm_res_path": "/path/to/local_comm_res.json"
}
```

```json
{
    "topo_file_path": "/path/to/topo.json"
}
```

<a id="grc_connect_config"></a>

- **connect_config.listen_info**：named engine 的侦听地址，格式 `ip:port`（IPv6 为 `[ip]:port`），端口必须为 [1,65535]，端口 0 返回参数错误；建议使用非通配（`0.0.0.0`/`::`）、非回环（`127.x`/`::1`）、非链路本地（`169.254.x`/`fe80:`）的地址，否则对端可能无法拨通。不配置时自动探测 IP（优先物理网卡、同优先级内 IPv4 优先，均不可用时才使用虚拟网卡）并自动分配端口。仅 named engine 生效，ip:port 形式的引擎或 CommEngine 配置该字段返回 PARAM_INVALID。
- **connect_config.timeout**：内部隐式建链（`TransferSync` / `TransferAsync` 自动建链、`ImportRemoteMD` 内部建链）的超时时间，单位 ms，取值范围 [1, 3600000]，默认 3000；`TransferSync` 未配置时沿用其 `timeout_in_millis` 入参。`Connect` 接口的显式 `timeout_in_millis` 入参不受本配置影响。仅 HixlEngine 生效，CommEngine 配置该字段返回 PARAM_INVALID。

<a id="option_local_comm_res"></a>

**LocalCommRes（OPTION_LOCAL_COMM_RES）**

- 选项键：`"LocalCommRes"`。
- 取值：JSON字符串，本地通信资源信息。
- 默认值：不配置。
- 作用：向HIXL提供本地可用的通信资源。它与 `GlobalResourceConfig` 的 `local_comm_res_path`、`topo_file_path`、`comm_resource_config.protocol_desc` 配合决定实际使用的本地通信资源，字段见下表。

本地通信资源的提供方式及优先级如下：

| 提供方式 | 配置位置 | 说明 |
| --- | --- | --- |
| 内联JSON | `options["LocalCommRes"]`（本选项） | 直接传入本地通信资源JSON。 |
| JSON文件 | `GlobalResourceConfig` 的 `local_comm_res_path` | 指定文件路径，HIXL读取文件内容，文件内容格式与本选项相同。与本选项同时配置且本选项非空时，以本选项为准。 |
| 自动生成 | 不配置以上两者 | 由HIXL自动生成，适用产品与限制见 [version](#lcr_version) 说明。 |

**表 LocalCommRes 字段清单**

| 字段名 | 数据类型 | 必选/可选 | 简介 |
| --- | --- | --- | --- |
| version | 字符串 | 必选 | 版本号，决定建链方式，详见 [version](#lcr_version)。 |
| net_instance_id | 字符串 | 必选 | 当前超节点的唯一标识，详见 [net_instance_id](#lcr_net_instance_id)。 |
| server_id | 字符串 | 可选 | 本机服务器标识，详见 [server_id](#lcr_server_id)。 |
| endpoint_list | 数组 | 必选 | 可以使用的通信设备列表，详见 [endpoint_list](#lcr_endpoint_list)。 |
| endpoint_list[].protocol | 字符串 | 必选 | 通信协议，详见 [endpoint_list](#lcr_endpoint_list)。 |
| endpoint_list[].comm_id | 字符串 | 必选 | 通信标识，详见 [endpoint_list](#lcr_endpoint_list)。 |
| endpoint_list[].placement | 字符串 | 必选 | 通信设备位置，详见 [endpoint_list](#lcr_endpoint_list)。 |
| endpoint_list[].plane | 字符串 | 可选 | 通信设备平面，详见 [endpoint_list](#lcr_endpoint_list)。 |
| endpoint_list[].dst_eid | 字符串 | 可选 | 与当前通信设备连接的对端通信设备的${eid}，详见 [endpoint_list](#lcr_endpoint_list)。 |

**详细说明与使用示例**

<a id="lcr_version"></a>

- **version**：版本号，决定建链方式。支持以下配置方式：
  <!-- npu="A3,910b" id65 -->
  - `"1.0"` 或 `"1.2"`（ranktable格式）：使用集合通信的通信域方式进行建链，建议单卡建链数量不超过512。仅需配置ranktable中当前llm datadist所使用的Device信息，无需配置 `server_count` 和 `rank_id` 字段。
  <!-- end id65 -->
  - `"1.3"`（推荐）：使用HixlCS能力进行建链，默认不限制链路数，可通过 channel_pool.max_channel 限制本端作为 client 主动建出的链路数。仅配置 `version` 字段即可，其余字段自动生成。需要HDK版本大于等于25.5.0且toolkit包版本大于等于9.1.0。

自动生成的适用产品与限制：

<!-- npu="A3,910b" id52 -->
- Atlas A2系列产品、Atlas A3系列产品：不配置或配置为空串时由HIXL自动生成，使用集合通信的通信域方式进行建链。由于Device侧Stream资源有限且建链占用内存，建议单卡建链数量不超过512。
<!-- end id52 -->
<!-- npu="950" id53 -->
- Ascend 950PR&950DT系列产品：不配置或配置为空串时由HIXL自动生成。自动生成的注意事项见下方"Ascend 950PR&950DT系列产品注意事项"。
<!-- end id53 -->

<a id="lcr_net_instance_id"></a>

- **net_instance_id**：当前超节点的唯一标识，每个超节点唯一即可。

<a id="lcr_server_id"></a>

- **server_id**：本机服务器标识，用于判断传输任务是否跨机。该字段用于判断H2H传输是否出框，仅用于 protocol_desc 为 ub_ctp:host 的场景；用户可自行配置server_id，如果不配置该选项，当 protocol_desc 中包含 `ub_ctp:host` 选项时，会自动生成server_id。

<a id="lcr_endpoint_list"></a>

- **endpoint_list**：可以使用的通信设备列表，其元素字段如下。
  - `protocol`：通信协议，支持 `"roce"`、`"ub_ctp"`、`"uboe"`、`"ub_rtp"`。
  - `comm_id`：通信标识。protocol为ub_ctp/ub_rtp时填${eid}；protocol为roce时填ipv4/ipv6网卡地址；protocol为uboe时填device uboe网卡ip地址。
  - `placement`：通信设备位置，支持 `"host"`、`"device"`。
  - `plane`：通信设备平面（可选），protocol为ub_ctp时，设备区分平面则填写，每个平面唯一（如 `"plane-a"`/`"plane-b"`）。
  - `dst_eid`：与当前通信设备连接的对端通信设备的${eid}（可选），protocol为ub_ctp时，存在full-mesh直连对端则填写对端${eid}。
  - 与 `protocol_desc` 的配合：`GlobalResourceConfig` 的 `comm_resource_config.protocol_desc` 会按协议与placement范围过滤本列表（内联配置和自动生成的均会过滤）。

<!-- npu="950" id54 -->
**Ascend 950PR&950DT系列产品注意事项**

1. 自动生成LocalCommRes要求LCNE版本不低于 `LCNE: UBM_2.0.0.B011`（可前往1213前台执行 `dis startup` 查看LCNE版本信息），HDK版本不低于 `25.1.RC1.B108`（可通过 `npu-smi info` 查看HDK版本信息）。
2. 目前仅UB场景支持自动生成 `net_instance_id` 与 `endpoint_list`。如需自行配置LocalCommRes，可使用工具辅助生成指定NPU的信息，详见 [scripts/tools/hixl_tool/readme.md](../../../../scripts/tools/hixl_tool/readme.md)。
3. UB场景下，若 `endpoint_list` 仅配置placement为device的UB endpoint，则仅支持Device地址的注册和传输；若仅配置placement为host的UB endpoint，则仅支持Host地址的注册和传输。需要同时使用Device和Host地址时，需同时配置对应placement的UB endpoint。
<!-- end id54 -->

**配置样例**

UB——最小配置（仅配置 `version` 字段，其他字段自动生成）：

```json
{
    "version": "1.3"
}
```

UB——完整配置：

```json
{
  "version": "1.3",
  "net_instance_id": "superpod1_1",
  "server_id": "server_0",
  "endpoint_list": [
    {
      "protocol": "ub_ctp",
      "comm_id": "00000000007f020000100000df149001",
      "placement": "host",
      "dst_eid": "00000000007f030000100000df141c01"
    }
  ]
}
```

ROCE：

```json
{
  "version": "1.3",
  "net_instance_id": "superpod1_1",
  "endpoint_list": [
    {
      "protocol": "roce",
      "comm_id": "192.168.100.100",
      "placement": "host"
    }
  ]
}
```

UBOE：

```json
{
  "version": "1.3",
  "net_instance_id": "superpod1_1",
  "endpoint_list": [
    {
      "protocol": "uboe",
      "comm_id": "192.168.100.123",
      "placement": "device"
    }
  ]
}
```

UB_RTP：

```json
{
  "version": "1.3",
  "net_instance_id": "superpod_1",
  "endpoint_list": [
    {
      "protocol": "ub_rtp",
      "comm_id": "0000000000ff0a80000000000a140200",
      "placement": "device"
    }
  ]
}
```

> **说明：** 以上配置样例中的具体值仅为格式参考示例，实际使用时必须从当前环境上查询真实的通信资源配置信息进行替换，直接拷贝样例值将导致通信失败。

**调用示例**

请参考[样例运行](../../../../examples/python/hixl/hixl_d2rd_multiproc_sample.py)。

**返回值说明**

- SUCCESS：成功
- PARAM\_INVALID：参数错误
- 其他：失败

**约束说明**

- 需要和finalize配对使用，初始化成功后，任何退出前都需要先调用finalize保证资源释放，否则会出现资源释放顺序不符合预期而导致问题。
- 初始化前需要先调用aclrtSetDevice。
- 重复调用initialize将返回SUCCESS并忽略重复调用。

## finalize

**功能说明**

HIXL资源清理函数。

**函数原型**

```python
finalize() -> None
```

**参数说明**

无

**调用示例**

```python
import hixl
engine = hixl.Hixl()
engine.initialize("127.0.0.1:16000")
# ... 业务逻辑 ...
engine.finalize()
```

**返回值说明**

无

**约束说明**

- 需要和initialize配对使用。
- 建议在调用finalize前，链路进行断链以及对注册的内存进行解注册。
- Server需要等所有Client完成断链后调用，如果Server提前退出，Client断链以及数据传输过程会发生报错。
- 当Client需要操作Server端地址进行远端读写，Server端需要等Client完成远端读写之后才调用该接口，否则会出现失败。
- 该接口不能和其他接口并发调用。

## register\_mem

**功能说明**

注册内存地址。用于transfer\_sync调用指定本地内存地址和远端内存地址，transfer\_sync指定的地址可以为注册的地址子集，其中本地内存地址需在当前HIXL进行注册，远端内存地址需要在远端HIXL进行注册。对同一内存区域（相同addr和相同len）重复调用register\_mem，将返回SUCCESS并返回与首次注册相同的mem\_handle，不会创建新的底层资源。

**函数原型**

```python
register_mem(mem_desc: MemDesc, mem_type: MemType) -> Tuple[int, int]
```

**参数说明**

| 参数名称 | 数据类型 | 取值说明 |
| --- | --- | --- |
| mem_desc | MemDesc | 需要注册的内存的描述信息。 |
| mem_type | MemType | 需要注册的内存的类型。 |

**调用示例**

```python
import hixl
engine = hixl.Hixl()
engine.initialize("127.0.0.1:16000")
mem_desc = hixl.MemDesc(addr=dev_addr, len=buf_size)
ret, handle = engine.register_mem(mem_desc, hixl.MemType.MEM_DEVICE)
```

**返回值说明**

返回一个元组(ret, mem\_handle)：

- ret：状态码，SUCCESS表示成功，PARAM\_INVALID表示参数错误，其他表示失败。
- mem\_handle：注册成功返回的内存handle（int类型），可用于内存解注册。

**约束说明**

- 在调用connect与对端建链之前需要完成所有local内存的注册。
- 建议单个Hixl实例注册的内存个数不超过4K个。注册数量过多可能存在device OOM风险；同时注册个数越多，建链耗时越长，过多易出现建链超时问题；需用户根据业务场景自行管控内存注册数量和大小。
<!-- npu="A3,910b" id8 -->
- 最大注册50GB的Device内存。当HDK版本低于25.5时，最大注册20GB的Host内存；当HDK版本大于等于25.5时，最大注册1TB的Host内存。注册内存越大，占用的OS内存越多。该约束支持的型号如下：
  <!-- npu="910b" id9 -->
  - Atlas A2系列产品
  <!-- end id9 -->
  <!-- npu="A3" id10 -->
  - Atlas A3系列产品
  <!-- end id10 -->
<!-- end id8 -->
  <!-- npu="A3,910b" id11 -->
- 注册Host内存需使用"aclrtMallocHost"进行申请，该接口申请的内存地址自动对齐。该约束支持的型号如下：
  <!-- npu="910b" id12 -->
  - Atlas A2系列产品
  <!-- end id12 -->
  <!-- npu="A3" id13 -->
  - Atlas A3系列产品
  <!-- end id13 -->
<!-- end id11 -->
<!-- npu="A3" id35 -->
- FabricMem场景的Host内存存在以下约束：HDK 25.5不支持`aclrtMemRetainAllocationHandle`，必须使用ADXL的`AdxlEngine::MallocMem`申请，并使用`AdxlEngine::FreeMem`释放；HDK 26.0及以上版本可以直接使用ACL接口管理。该约束支持的型号如下：
  <!-- npu="A3" id36 -->
  - Atlas A3系列产品
  <!-- end id36 -->
<!-- end id35 -->
- 注册Device内存使用"aclrtMalloc"进行申请，如通过HCCS传输，则内存分配规则需配置为ACL\_MEM\_MALLOC\_HUGE\_ONLY。
<!-- npu="950" id14 -->
- Ascend 950PR&950DT系列产品场景下，使用host RoCE网卡当前不支持注册"aclrtMallocHost"申请出来的内存，可使用malloc等方式。
<!-- end id14 -->

## deregister\_mem

**功能说明**

解注册内存。对同一mem\_handle重复调用deregister\_mem，第一次会正确释放资源，后续调用返回SUCCESS但不执行实际操作。传入未通过register\_mem获取的handle（非0）时返回SUCCESS但不执行实际操作；传入0时返回PARAM\_INVALID。

**函数原型**

```python
deregister_mem(mem_handle: int) -> int
```

**参数说明**

| 参数名称 | 数据类型 | 取值说明 |
| --- | --- | --- |
| mem_handle | int | 调用register\_mem接口注册内存返回的内存handle。 |

**调用示例**

```python
ret = engine.deregister_mem(handle)
```

**返回值说明**

- SUCCESS：成功
- PARAM\_INVALID：参数错误
- 其他：失败

**约束说明**

- 调用该接口前需要先调用disconnect将所有链路进行断链，确保所有内存不再使用。

## connect

**功能说明**

与远端HIXL进行建链。

**函数原型**

```python
connect(remote_engine: str, timeout_in_millis: int = 1000) -> int
```

**参数说明**

| 参数名称 | 数据类型 | 取值说明 |
| --- | --- | --- |
| remote_engine | str | 远端HIXL的唯一标识。 |
| timeout_in_millis | int | 建链的超时时间，单位：ms，默认值：1000。 |

**调用示例**

```python
ret = engine.connect("127.0.0.1:16001", timeout_in_millis=5000)
```

**返回值说明**

- SUCCESS：成功
- PARAM\_INVALID：参数错误
- TIMEOUT：建链超时
- ALREADY\_CONNECTED：重复建链
- 其他：失败

**约束说明**

- 需要在Client和Server的initialize接口初始化完成后调用。
  <!-- npu="A3,910b" id15 -->
- 当OPTION\_LOCAL\_COMM\_RES配置为空、version为"1.0"或"1.2"时，使用集合通信的通信域方式进行建链，允许创建的最大通信数量=512，建链数量过多存在内存OOM及KV Cache传输的性能风险。该约束支持的型号如下：
  <!-- npu="910b" id16 -->
  - Atlas A2系列产品
  <!-- end id16 -->
  <!-- npu="A3" id17 -->
  - Atlas A3系列产品
  <!-- end id17 -->
  <!-- end id15 -->
- 当OPTION\_LOCAL\_COMM\_RES配置version为"1.3"时（推荐使用，需要HDK版本大于等于25.5.0且toolkit包版本大于等于9.1.0），使用HixlCS能力进行建链，默认不限制链路数，可通过 channel_pool.max_channel 限制本端作为 client 主动建出的链路数。
- 建议超时时间配置200ms以上。
- 调用该接口前需提前注册所有本地以及远端内存，否则建链后注册不支持远端访问。
  <!-- npu="A3,910b" id18 -->
- 容器场景需在容器内映射"/etc/hccn.conf"文件或者确保默认路径"/usr/local/Ascend/driver/tools"下存在hccn\_tool，如果两者都不能满足，则需要用户将hccn\_tool所在路径配置到PATH中。配置实例如下，hccn\_tool\_install\_path表示hccn\_tool所在路径。该约束支持的型号如下：
  <!-- npu="910b" id19 -->
  - Atlas A2系列产品
  <!-- end id19 -->
  <!-- npu="A3" id20 -->
  - Atlas A3系列产品
  <!-- end id20 -->

  ```sh
  export PATH=$PATH:{hccn_tool_install_path}
  ```
  <!-- end id18 -->

<!-- npu="A3,910b" id42 -->
- 对于使用Device RoCE场景，同一通信集群内Device RoCE地址配置需保持一致，不支持IPv6-only节点与IPv4/IPv6双栈节点混合接入。该约束支持的型号如下：
  <!-- npu="910b" id43 -->
  - Atlas A2系列产品
  <!-- end id43 -->
  <!-- npu="A3" id44 -->
  - Atlas A3系列产品
  <!-- end id44 -->
<!-- end id42 -->

## disconnect

**功能说明**

与远端HIXL进行断链。

**函数原型**

```python
disconnect(remote_engine: str, timeout_in_millis: int = 1000) -> int
```

**参数说明**

| 参数名称 | 数据类型 | 取值说明 |
| --- | --- | --- |
| remote_engine | str | 远端HIXL的唯一标识。 |
| timeout_in_millis | int | 断链的超时时间，单位：ms，默认值：1000。 |

**调用示例**

```python
ret = engine.disconnect("127.0.0.1:16001", timeout_in_millis=5000)
```

**返回值说明**

- SUCCESS：成功
- PARAM\_INVALID：参数错误
- NOT\_CONNECTED：没有与对端创建连接
- 其他：失败

**约束说明**

- 调用该接口之前，需要先调用initialize接口完成初始化。

## connect\_async

**功能说明**

与远端HIXL进行异步建链。

**函数原型**

```python
connect_async(remote_engine: str, timeout_in_millis: int = 1000) -> int
```

**参数说明**

| 参数名称 | 数据类型 | 取值说明 |
| --- | --- | --- |
| remote_engine | str | 远端HIXL的唯一标识。 |
| timeout_in_millis | int | 建链的超时时间，单位：ms，默认值：1000。 |

**调用示例**

```python
ret = engine.connect_async("127.0.0.1:16001", timeout_in_millis=5000)
```

**返回值说明**

- SUCCESS：成功
- PARAM\_INVALID：参数错误（timeout\_in\_millis <= 0）
- RESOURCE\_EXHAUSTED：任务队列已满
- 其他：失败

**约束说明**

- 继承connect接口的所有约束。
- 线程池线程数量和任务队列长度通过Hixl的initialize接口进行配置。
<br>- "GlobalResourceConfig": "{"connect_pool.thread_num":"2","connect_pool.task_queue_capacity":"256"}"
- connect\_async/disconnect\_async接口不与connect/disconnect接口混用。
- 对同一remote\_engine下发多个任务时，按下发顺序执行；不同remote\_engine的任务允许并发执行。获取的任务状态为最新下发任务的状态。

## disconnect\_async

**功能说明**

与远端HIXL进行异步断链。

**函数原型**

```python
disconnect_async(remote_engine: str, timeout_in_millis: int = 1000) -> int
```

**参数说明**

| 参数名称 | 数据类型 | 取值说明 |
| --- | --- | --- |
| remote_engine | str | 远端HIXL的唯一标识。 |
| timeout_in_millis | int | 断链的超时时间，单位：ms，默认值：1000。 |

**调用示例**

```python
ret = engine.disconnect_async("127.0.0.1:16001", timeout_in_millis=5000)
```

**返回值说明**

- SUCCESS：成功
- PARAM\_INVALID：参数错误（timeout\_in\_millis <= 0）
- RESOURCE\_EXHAUSTED：任务队列已满
- 其他：失败

**约束说明**

- 继承disconnect接口的所有约束。
- 线程池线程数量和任务队列长度通过Hixl的initialize接口进行配置。
<br>- "GlobalResourceConfig": "{"connect_pool.thread_num":"2","connect_pool.task_queue_capacity":"256"}"
- connect\_async/disconnect\_async接口不与connect/disconnect接口混用。
- 对同一remote\_engine下发多个任务时，按下发顺序执行；不同remote\_engine的任务允许并发执行。获取的任务状态为最新下发任务的状态。

## get\_async\_connect\_status

**功能说明**

获取指定异步连接状态。

**函数原型**

```python
get_async_connect_status(remote_engine: str) -> Tuple[int, AsyncConnectStatus]
```

**参数说明**

| 参数名称 | 数据类型 | 取值说明 |
| --- | --- | --- |
| remote_engine | str | 远端HIXL的唯一标识。 |

**调用示例**

```python
ret, status = engine.get_async_connect_status("127.0.0.1:16001")
if status == hixl.AsyncConnectStatus.CONNECTED:
    print("Connected")
```

**返回值说明**

返回一个元组(ret, status)：

- ret：状态码，SUCCESS表示成功，其他表示失败。
- status：异步连接状态，枚举值参见[AsyncConnectStatus](HIXL-data-structure.md#asyncconnectstatus)。

**约束说明**

- 调用该接口之前，需要先调用initialize接口完成初始化。
- 接口的返回值仅表示接口调用是否成功，异步建链/断链任务状态由输出参数表示。

## get\_all\_async\_connect\_status

**功能说明**

获取全部异步连接状态。

**函数原型**

```python
get_all_async_connect_status() -> Tuple[int, Dict[str, AsyncConnectStatus]]
```

**参数说明**

无

**调用示例**

```python
ret, statuses = engine.get_all_async_connect_status()
for remote, status in statuses.items():
    print(f"{remote}: {status}")
```

**返回值说明**

返回一个元组(ret, statuses)：

- ret：状态码，SUCCESS表示成功，其他表示失败。
- statuses：字典，key为远端HIXL标识（str），value为异步连接状态（AsyncConnectStatus）。

**约束说明**

- 调用该接口之前，需要先调用initialize接口完成初始化。
- 接口的返回值仅表示接口调用是否成功，异步建链/断链任务状态由输出参数表示。

## transfer\_sync

**功能说明**

与远端HIXL进行内存传输。

**函数原型**

```python
transfer_sync(remote_engine: str, op: TransferOp, op_descs: List[TransferOpDesc], timeout_in_millis: int = 1000) -> int
```

**参数说明**

| 参数名称 | 数据类型 | 取值说明 |
| --- | --- | --- |
| remote_engine | str | 远端HIXL的唯一标识。 |
| op | TransferOp | 将远端内存读到本地或者将本地内存写到远端。 |
| op_descs | List[TransferOpDesc] | 批量操作的本地以及远端地址。 |
| timeout_in_millis | int | 传输的超时时间，单位：ms，默认值：1000。 |

**调用示例**

```python
op_descs = [hixl.TransferOpDesc(local_addr=local, remote_addr=remote, len=size)]
ret = engine.transfer_sync("127.0.0.1:16001", hixl.TransferOp.READ, op_descs, timeout_in_millis=30000)
```

**返回值说明**

- SUCCESS：成功
- PARAM\_INVALID：参数错误
- NOT\_CONNECTED：没有与对端创建连接
- TIMEOUT：传输超时
- RESOURCE\_EXHAUSTED：资源耗尽
- 其他：失败

**约束说明**

  <!-- npu="A3,910b" id21 -->
- 调用该接口之前，需要先调用connect接口完成与对端的建链或者在HIXL初始化时开启了链路池机制（通过配置options中的OPTION\_GLOBAL\_RESOURCE\_CONFIG参数进行开启）。该约束支持的型号如下：
  <!-- npu="910b" id22 -->
  - Atlas A2系列产品
  <!-- end id22 -->
  <!-- npu="A3" id23 -->
  - Atlas A3系列产品
  <!-- end id23 -->
  <!-- end id21 -->
- 开启自动建链时，建链阶段的超时时间由 `connect_config.timeout` 配置，未配置时使用本接口的 `timeout_in_millis`；`timeout_in_millis` 同时也是传输阶段的超时时间。
  <!-- npu="A3,910b" id24 -->
- 系统默认开启中转内存池，在开启中转内存池情况下，op\_desc中本地内存和远端内存有一个未注册就会判断为需要走中转传输模式，且没有注册过的内存判断为Host内存，用户需保证地址合法。该约束支持的型号如下：
  <!-- npu="910b" id25 -->
  - Atlas A2系列产品
  <!-- end id25 -->
  <!-- npu="A3" id26 -->
  - Atlas A3系列产品
  <!-- end id26 -->
  <!-- end id24 -->
  <!-- npu="A3,910b" id27 -->
- 在中转传输模式下，所有op\_desc的传输类型需要相同，举例：所有的op\_desc都是本地Host内存往远端Host内存写。该约束支持的型号如下：
  <!-- npu="910b" id28 -->
  - Atlas A2系列产品
  <!-- end id28 -->
  <!-- npu="A3" id29 -->
  - Atlas A3系列产品
  <!-- end id29 -->
  <!-- end id27 -->
  <!-- npu="A3" id30 -->
- 在Fabric Mem传输模式下, 所有op\_descs的传输类型需要相同，系统会根据第一个op\_desc的内存类型判定传输方向。该约束支持的型号如下：
  - Atlas A3系列产品
  <!-- end id30 -->

## transfer\_async

**功能说明**

与远端HIXL进行批量异步内存传输。

**函数原型**

```python
transfer_async(remote_engine: str, op: TransferOp, op_descs: List[TransferOpDesc], args: TransferArgs = TransferArgs()) -> Tuple[int, int]
```

**参数说明**

| 参数名称 | 数据类型 | 取值说明 |
| --- | --- | --- |
| remote_engine | str | 远端HIXL的唯一标识。 |
| op | TransferOp | 将远端内存读到本地或者将本地内存写到远端。 |
| op_descs | List[TransferOpDesc] | 批量操作的本地以及远端地址。 |
| args | TransferArgs | 可选参数。user_data 会随请求登记并在批量 GetTransferStatus 的 TransferResult.user_data 中原样返回。 |

**调用示例**

```python
op_descs = [hixl.TransferOpDesc(local_addr=local, remote_addr=remote, len=size)]
ret, req_id = engine.transfer_async("127.0.0.1:16001", hixl.TransferOp.WRITE, op_descs)
```

**返回值说明**

返回一个元组(ret, req\_id)：

- ret：状态码，SUCCESS表示成功，NOT\_CONNECTED表示没有与对端创建连接，RESOURCE\_EXHAUSTED表示资源耗尽，其他表示失败。
- req\_id：请求的句柄（int类型），用于查询传输的请求状态。

**约束说明**

- 调用该接口之前，存在如下约束：
  - 需要先调用connect接口完成与对端的建链。
  <!-- npu="A3,910b" id31 -->
  - 或者在HIXL初始化时开启了链路池机制（通过配置options中的OPTION\_GLOBAL\_RESOURCE\_CONFIG参数进行开启）。该约束支持的型号如下：
    <!-- npu="910b" id32 -->
    - Atlas A2系列产品
    <!-- end id32 -->
    <!-- npu="A3" id33 -->
    - Atlas A3系列产品
    <!-- end id33 -->
  <!-- end id31 -->
- 当前异步传输仅支持直传，暂不支持中转传输，默认直传。
  <!-- npu="A3" id34 -->
- 在Fabric Mem传输模式下, 所有op\_descs的传输类型需要相同，系统会根据第一个op\_desc的内存类型判定传输方向。该约束支持的型号如下：
  - Atlas A3系列产品
  <!-- end id34 -->

## get\_transfer\_status

**功能说明**

获取异步内存传输的状态。

**函数原型**

```python
get_transfer_status(req_id: int) -> Tuple[int, TransferStatus]
```

**参数说明**

| 参数名称 | 数据类型 | 取值说明 |
| --- | --- | --- |
| req_id | int | 请求的句柄，通过调用transfer\_async产生。 |

**调用示例**

```python
ret, status = engine.get_transfer_status(req_id)
if status == hixl.TransferStatus.COMPLETED:
    print("Transfer completed")
```

**返回值说明**

返回一个元组(ret, status)：

- ret：状态码，SUCCESS表示成功，PARAM\_INVALID表示参数错误，NOT\_CONNECTED表示没有与对端创建连接，其他表示失败。
- status：传输状态，枚举值参见[TransferStatus](HIXL-data-structure.md#transferstatus)。

**约束说明**

- 调用该接口之前，需要先调用connect接口完成与对端的建链。
- 在调用transfer\_async接口进行异步传输后，需要使用该接口查询对应请求状态，如果查询状态是COMPLETED或FAILED，将释放相关资源。该场景下不支持再次查询。
- 异步传输时，用户自行判断是否超时，如果用户判断任务超时，需要调用disconnect接口销毁链路，清理相关资源。

## get\_all\_transfer\_status

**功能说明**

获取所有异步内存传输的状态。

**函数原型**

```python
get_all_transfer_status(args: GetTransferStatusArgs = GetTransferStatusArgs()) -> Tuple[int, List[TransferResult]]
```

**参数说明**

| 参数名称 | 数据类型 | 取值说明 |
| --- | --- | --- |
| args | GetTransferStatusArgs | 获取所有异步传输请求的状态参数。 |

**调用示例**

```python
args = hixl.GetTransferStatusArgs(max_query_count=4, skip_waiting=True)
ret, results = engine.get_all_transfer_status(args)
for result in results:
    print(f"req={result.req}, status={result.status}")
```

**返回值说明**

返回一个元组(ret, results)：

- ret：状态码，SUCCESS表示成功，UNSUPPORTED表示Hixl初始化的options未配置LocalCommRes的version为1.3且未配置GlobalResourceConfig的comm\_resource\_config.protocol\_desc包含uboe:device或ub\_rtp:device时不支持通过该接口查询，其他表示失败。
- results：TransferResult列表，每个元素包含传输请求的状态信息。

**约束说明**

- 调用该接口之前，需要先调用connect接口完成与对端的建链。
- 在调用transfer\_async接口进行异步传输后，需要使用该接口查询所有请求状态，如果某请求状态是COMPLETED或FAILED，将释放相关资源。该场景下再次查询将不再返回该请求状态。
- 异步传输时，用户自行判断是否超时，如果用户判断任务超时，建议调用disconnect接口销毁链路，清理相关资源。

## send\_notify

**功能说明**

向远端engine发送Notify信息。

**函数原型**

```python
send_notify(remote_engine: str, notify: NotifyDesc, timeout_in_millis: int = 1000) -> int
```

**参数说明**

| 参数名称 | 数据类型 | 取值说明 |
| --- | --- | --- |
| remote_engine | str | 远端Hixl的唯一标识。 |
| notify | NotifyDesc | 要发送的Notify内容。内容中的notify\_msg和name经UTF-8编码后的长度上限均为1024字节，按 `len(value.encode("utf-8"))` 计量，而非Python字符串的字符数。 |
| timeout_in_millis | int | 发送超时时间，单位：ms，默认值：1000。 |

**调用示例**

```python
notify = hixl.NotifyDesc(name="cache_ready", notify_msg="block_0")
ret = engine.send_notify("127.0.0.1:16001", notify, timeout_in_millis=1000)
```

**返回值说明**

- SUCCESS：成功
- PARAM\_INVALID：参数错误（timeout\_in\_millis <= 0，或notify.name/notify\_msg长度超过1024）
- 其他：失败

**约束说明**

- 调用该接口之前，需要先调用connect接口完成与对端的建链。
- 每条链路中最多存在4096条Notify，需要确保远端Hixl及时调用get\_notifies接口消费Notify防止触发上限导致发送失败。

## get\_notifies

**功能说明**

获取当前Hixl内所有Server收到的Notify信息，并清空已收到信息。

**函数原型**

```python
get_notifies() -> Tuple[int, List[NotifyDesc]]
```

**参数说明**

无

**调用示例**

```python
ret, notifies = engine.get_notifies()
for n in notifies:
    print(f"name={n.name}, msg={n.notify_msg}")
```

**返回值说明**

返回一个元组(ret, notifies)：

- ret：状态码，SUCCESS表示成功，其他表示失败。
- notifies：NotifyDesc列表。

**约束说明**

无

## get\_capability

**功能说明**

查询库能力特性。上层可在initialize之前调用该接口，探测当前Hixl库是否支持特定能力（如Auto Connect、Client/Server通信），避免硬编码默认值或与旧版.so不兼容。

**函数原型**

```python
hixl.get_capability(feature_type: FeatureType) -> Tuple[int, int]
```

**参数说明**

| 参数名称 | 数据类型 | 取值说明 |
| --- | --- | --- |
| feature_type | FeatureType | 特性类型，取值参见[FeatureType](HIXL-data-structure.md#featuretype)。 |

**调用示例**

```python
ret, value = hixl.get_capability(hixl.FeatureType.AUTO_CONNECT)
supports_auto_connect = (value == hixl.FEATURE_SUPPORTED)
```

**返回值说明**

返回一个元组(ret, value)：

- ret：状态码，SUCCESS表示成功。未知或不支持的特性类型时，value为FEATURE\_NOT\_SUPPORTED。PARAM\_INVALID表示参数非法（feature\_type为负数）。
- value：特性支持情况。1表示支持（FEATURE\_SUPPORTED），0表示不支持（FEATURE\_NOT\_SUPPORTED）。

**约束说明**

- 模块级函数，不依赖Hixl实例。

## export\_local\_md

**功能说明**

导出本端引擎元数据（JSON 格式：version、engine_name、listen_info、mem），供对端通过 import\_remote\_md 导入。mem 为本端当前全部已注册内存的列表，每项为 {addr, size}；未注册任何内存时为空数组。

**函数原型**

```python
  ret, md = engine.export_local_md()
```

**参数说明**

本接口无输入参数。

**调用示例**

```python
  engine = hixl.Hixl()
  ret = engine.initialize("node-A", options)
  ret, md = engine.export_local_md()
  # md: {"version":"1.0","engine_name":"node-A","listen_info":"10.0.0.12:38521",
  #       "mem":[{"addr":"0x7f0000001000","size":1048576}]}
```

**返回值说明**

- ret：状态码。成功为 SUCCESS；未处于监听状态时返回 UNSUPPORTED。
- md：导出的元数据 JSON 字符串。

**约束说明**

- 需先调用 initialize；未处于监听状态时返回 UNSUPPORTED；本端已注册内存超过 4096 条时返回参数错误。
- md 为 JSON 字符串，可经应用控制面传递给对端。
- named engine 仅 hixl\_cs 引擎支持。
  <!-- npu="910b" id88 -->
  - Atlas A2系列产品：需通过 EnableUbMem/LocalCommRes(1.3)/protocol_desc/BufferPool=0:0 选中 hixl_cs；若依赖自动生成 endpoint，local_engine 仍需为 IP（此时请使用 ip:port 格式）。
  <!-- end id88 -->

## import\_remote\_md

**功能说明**

导入远端引擎元数据并建立或复用链路，使本端可访问对端注册的内存；需要重新同步远端内存时断链重建（后续版本将支持活链路增量导入）。

**函数原型**

```python
  ret, remote_engine = engine.import_remote_md(md)
```

**参数说明**

| 参数名称 | 数据类型 | 取值说明 |
| --- | --- | --- |
| md | str | 远端通过 export\_local\_md 导出的元数据。 |

**调用示例**

```python
  ret, remote_engine = engine_b.import_remote_md(md)
  desc = hixl.TransferOpDesc(local_addr=local_addr, remote_addr=remote_addr, len=length)
  ret = engine_b.transfer_sync(remote_engine, hixl.WRITE, [desc], 3000)
```

**返回值说明**

- ret：状态码。成功为 SUCCESS；参数错误返回 PARAM\_INVALID；其他失败返回相应错误码，详见约束说明。
- remote\_engine：解析出的远端引擎名，后续传输以其为目标。

**约束说明**

- 需先调用 initialize；不暴露超时参数，内部建链超时由 `connect_config.timeout` 配置，未配置时为 3000 ms；调用方需自行保证本接口与 connect/disconnect 不在同一引擎上并发调用。
- md 非法、自导入返回参数错误；未知字段忽略（前向兼容），version 须为 `1.0`；链路存活时 listen\_info 与链路拨号地址不一致（含首次导入前已按该引擎名建链的情况）返回参数错误，需先 disconnect 清理旧链路，再 import\_remote\_md 新 md 恢复。
- md 长度不超过 1 MB，`mem` 条目数不超过 4096，`engine\_name` 须满足引擎名规则（ip:port 地址形式，或不含 ':'、'/'、空格、制表符及控制字符的 1~255 字节名字）；不满足时返回 PARAM\_INVALID。
- 链路存活且 md 的 listen\_info、mem 均未变化、链路建立后本端未注册新内存时，本接口直接返回成功，不重建链路，在途传输不受影响；否则（mem 变化、建链后本端注册了新内存）断链重连（只重建传输通道，已注册内存保留；本端增量已在注册时推送到链路）并重新同步远端内存；链路有未完成的在途异步传输（或处于链路池占用中）时返回 `FAILED`、不重建链路、不中断在途任务，待其到达终态后重新调用。mem 按集合比较，与条目顺序无关。
- 链路已失效时（如对端重启后换了地址），本接口会先清理该失效链路，再按新 md 重建，无需手动 disconnect；正在传输或建链中的链路视为存活。
- 导入的元数据保留至引擎 finalize；对端持续使用新引擎名（如带序号滚动重启）时保留的元数据不断累积，长跑进程需控制引擎生命周期。
- 对端注册或注销内存后，需由对端重新调用 export\_local\_md 并重新分发 md；否则本端无法感知变化，对其新内存的传输在提交时返回 PARAM\_INVALID（memory is not registered）。
- named engine 仅 hixl\_cs 引擎支持。
  <!-- npu="910b" id87 -->
  - Atlas A2系列产品：需通过 EnableUbMem/LocalCommRes(1.3)/protocol_desc/BufferPool=0:0 选中 hixl_cs；若依赖自动生成 endpoint，local\_engine 仍需为 IP（此时请使用 ip:port 格式）。
  <!-- end id87 -->

# Automatic LocalCommRes Generation

Automatic generation runs in **local Initialize**. Selecting an edge and creating the transfer endpoint run in **Connect**.

## Read this first

When the user does not hand-write communication resources, the local side computes a candidate link list (`endpoint_list`) during `Initialize`. At `Connect`, the two sides exchange their lists, pick one or more candidates, and create the endpoint that actually carries data.

This note covers one case: the caller did not provide a complete manual `endpoint_list`, so **HixlEngine (HixlCS)** builds that list from the local chip, topology, and `protocol_desc`, and `EndpointMatcher` then picks edges at `Connect`. The only prerequisite is knowing what `Initialize` and `Connect` do. Protocol bytes, topo, and EIDs are in sections 4.2–4.4 and marked advanced. Read them later.

When `LocalCommRes` is non-empty and its version is not `1.3`, `EngineFactory` forces `CommEngine`. That path does not use the automatic generation in this note. When `LocalCommRes` is not configured at all, `HixlEngine` may still be selected (see the table in section 1), and automatic generation still applies.

This note follows the current implementation. When generation changes, update the code first, then update the matching section in the [maintainer write-back table](#maintainer-write-back-table). Do not update only the result table. The sequence from initialization to endpoint selection is in [Automatic generation and endpoint selection](#automatic-generation-and-endpoint-selection).

### How to read this note

| Reader | Path |
| --- | --- |
| You want to know which edges appear and how the link is created | Glossary → [section 1](#1-from-initialization-to-link-setup) → [sequence diagram](#automatic-generation-and-endpoint-selection) → [section 4.1](#41-final-edges-for-common-protocol_desc-values) → [section 5](#5-from-endpoint-creation-to-the-link) |
| You are changing the generator and need the source map | Read the path above, then sections 4.2–4.4, and use the [maintainer write-back table](#maintainer-write-back-table) |

### Glossary

Read later terms against this table. The body does not define them again at first use.

| Term | Meaning |
| --- | --- |
| `LocalCommRes` | The local communication resource. It may be JSON written by the user, or it may be filled by the automatic generation in this note. A manual resource skips automatic generation only when it has a string `net_instance_id` and a non-empty `endpoint_list`. |
| endpoint / edge | One candidate link in `endpoint_list`, of type `EndpointConfig`. It names the protocol, the local address, and the remote address. `Initialize` creates one listen endpoint for every edge. After `Connect` selects edges, it creates a separate transfer endpoint for each selected edge. |
| `protocol` | The communication protocol of the edge, for example `ub_ctp`, `uboe`, `ub_rtp`, `roce`, `hccs`, or `ubmem`. |
| `placement` | Whether the NIC is on the host or the device. It is not the memory type of the user buffer. Together with the protocol it is written as `protocol:placement`, for example `ub_ctp:device`. |
| `comm_id` / `dst_eid` | `comm_id` is this edge's local address: an IP, an EID, or a device id. `dst_eid` is the remote address. Empty means the remote side is not known at generation time and is paired when the link is created. |
| `plane` | The name of a UB switch plane, for example `plane_pg_0`. It distinguishes which switch plane the edge uses. |
| `net_instance_id` | The network instance this edge belongs to. Automatically generated ScaleOut and UB CTP edges use `superpod_<id>`. `Connect` compares only the first entry of each list, and that comparison chooses same-instance or cross-instance rules. |
| rootinfo | The local UB address table built from the driver topo and device information. Only UB CTP generation reads it. |
| ScaleOut | A device-side edge chosen from the interconnect type. The protocol is `uboe:device` or `ub_rtp:device`. This path does not read a topo file. |
| UB CTP | A topo-based UB edge. `placement` may be device or host. Generation reads the topo, the NPUs, and rootinfo. |
| PG EID | The endpoint identifier (EID) of one port group. The `comm_id` of a UB edge is often a PG EID. |
| mesh / CLOS | Two connection shapes in the topo. Mesh (`PEER2PEER`) is a direct device link and the edge carries `dst_eid`. CLOS (`PEER2NET`) goes through a switch plane and the edge carries `plane`. |

---

## 1. From Initialization to Link Setup

```text
Hixl::Initialize / AdxlEngine::Initialize / HixlTransferEngine::Initialize
  -> EngineFactory::CreateEngine
       HixlOptions::Parse
         Parse GlobalResourceConfig, protocol_desc, and topo_file_path
         OPTION_LOCAL_COMM_RES wins; otherwise read the local_comm_res_path file
       Choose HixlEngine or CommEngine from version, protocol_desc, BufferPool, and SoC
  -> HixlEngine::Initialize          Only a selected HixlEngine reaches this step
       EndpointGenerator::BuildEndpointList
         A valid manual endpoint_list is parsed and filtered by protocol_desc. No AutoGen
         Otherwise AutoGen runs only when this host can see an NPU, then PopulateLocalDeviceInfo
       Pass endpoint_list_ to HixlServer and listen
  -> Connect(remote)
       HixlClient fetches the peer endpoint_list on the control plane
       EndpointMatcher::MatchEndpoints selects one or more pairs
       ClientHandlerFactory converts EndpointConfig to EndpointDesc
       HixlCSClientCreate creates the real transfer endpoint
```

Each side generates its own list during Initialize. At Connect, the control plane exchanges the `EndpointConfig` values that the two engines have already produced.

Option parsing and engine selection happen in `EngineFactory::CreateEngine`. All three initialization entries call it first:

| Entry | Caller |
| --- | --- |
| `Hixl::Initialize` | `HixlImpl::Initialize` |
| `AdxlEngine::Initialize` | `AdxlEngineImpl::Initialize` |
| Hixl backend of LLM-DataDist | `HixlTransferEngine::Initialize` |

`CreateEngine` runs `HixlOptions::Parse` first. That step parses `GlobalResourceConfig`, `protocol_desc`, and `topo_file_path`. When the option has no `LocalCommRes`, it reads the file at `local_comm_res_path` into `LocalCommRes`. A parse failure makes `CreateEngine` return a null pointer, and initialization fails. After a successful parse, the next table selects `HixlEngine` or `CommEngine`. It only constructs the object. It does not generate `endpoint_list`. The entry then calls `engine->Initialize(parsed_options)`.

`EngineFactory` selects HixlEngine in this order:

| Condition | Result |
| --- | --- |
| Option key `EnableUseFabricMem` is `1` (`EnableUbMem()` is true after parsing) | HixlEngine |
| `version == "1.3"` in the LocalCommRes JSON | HixlEngine |
| LocalCommRes is non-empty and the version is not 1.3 | CommEngine |
| `protocol_desc` is configured and non-empty | HixlEngine |
| `BufferPool` is `0:0` and hcomm >= 9.1.0 | HixlEngine |
| SoC is `kDefault` | HixlEngine |
| Anything else | CommEngine |

An empty `protocol_desc` does not by itself force HixlEngine. With an empty description, BufferPool, SoC, or the option key `EnableUseFabricMem=1` (`EnableUbMem()` after parsing) can still select HixlEngine.

HixlEngine calls `EndpointGenerator::BuildEndpointList` during initialization to obtain the communication resources required to create endpoints.

If the created engine is CommEngine, `CommEngine::Initialize` passes the parsed options to the internal ADXL engine. It does not call `BuildEndpointList`.

The only production caller of `EndpointGenerator::BuildEndpointList` is `HixlEngine::Initialize`, before TLS initialization and before `HixlServer` listens. `BuildEndpointList` works as follows.

`BuildEndpointList` checks the manual list first. Only when that list is absent does it query local NPUs and decide whether to AutoGen. Both success paths then fill local information on device edges.

```mermaid
sequenceDiagram
    participant Eng as HixlEngine
    participant Gen as EndpointGenerator
    participant ACL as ACL Runtime

    Eng->>Gen: BuildEndpointList
    Gen->>Gen: Read the LocalCommRes JSON
    alt The JSON has a string net_instance_id and a non-empty endpoint_list
        Gen->>Gen: Parse the manual list and filter it by protocol_desc
        opt HCCL_INTRA_ROCE_ENABLE=1
            Gen->>Gen: Keep only protocol=roce
        end
        Gen->>ACL: Fill phy_device_id and other local fields on device edges
        Gen-->>Eng: Return. Do not AutoGen
    else No usable endpoint_list
        Gen->>ACL: aclrtGetDeviceCount
        alt Device count is 0
            Gen-->>Eng: PARAM_INVALID. The user must provide LocalCommRes with endpoint_list
        else An NPU is visible
            Gen->>Gen: AutoGenEndpointList
            Note over Gen: kGen1 or kGen2 uses EndpointGeneratorV1<br/>Every other type, including kDefault and A5, uses EndpointGeneratorV2
            alt The generated result is empty
                Gen-->>Eng: PARAM_INVALID
            else The generated result is non-empty
                Gen->>ACL: Fill phy_device_id and other local fields on device edges
                Gen-->>Eng: Return endpoint_list
            end
        end
    end
```

When `protocol_desc` filters out the whole manual list, the filter returns `PARAM_INVALID`. It does not switch to AutoGen. If `HCCL_INTRA_ROCE_ENABLE=1` deletes the remaining edges, the manual path still returns. It does not AutoGen. Filling local information handles only `placement=device` edges. It always writes `phy_device_id`. It queries `super_device_id`, `super_pod_id`, and a valid super-pod `server_id` only on `kGen2`. When the list has no device edge, this step succeeds and does not query the device.

---

## 2. Parameters Used by Automatic LocalCommRes Generation

Parameters used by automatic LocalCommRes generation all come from the `Initialize` options. They are listed below.

### protocol_desc

Set it with the `GlobalResourceConfig.comm_resource_config.protocol_desc` parameter. The type is a string or an array of strings. One string is treated as an array of one element. Parsing is in `HixlOptions::ParseGlobalResourceConfig` (`hixl_options.cc`).

This field declares which communication protocols this initialization may use, and whether the NIC is on the host or the device. It does not describe the memory type of the user buffer. Omitting it, or setting an empty array, means unspecified. The generator uses its own default set and does not delete edges by this field.

After it is set, two things happen. During generation, these values decide whether to produce a class of edges. After the list exists, whether it came from a manual `endpoint_list` or from automatic generation, only edges named by the values remain. If none remain, the result is `PARAM_INVALID`.

Legal values do not have a separate enumeration table. Protocol names and placement constants are in `hixl_inner_types.h`. `EndpointGeneratorBase::IsSupportedProtocolDesc` and `ParseProtocolDesc` (`endpoint_generator_base.cc`) decide which combinations are allowed. The values that pass are below.

| Value | Meaning |
| --- | --- |
| `roce:device` | Device-side RoCE |
| `roce:host` | Host-side RoCE |
| `hccs:device` | Device-side HCCS |
| `ub_ctp:device` | Device-side UB CTP |
| `ub_ctp:host` | Host-side UB CTP |
| `ub_ctp` | Both UB CTP rows above. Do not write a placement again |
| `uboe:device` | Device-side UBoE |
| `ub_rtp:device` | Device-side UB_RTP |
| `ubmem` | Fabric Memory. Write only the protocol name, with no placement |

`ubmem:device`, `ubmem:host`, `uboe:host`, and `ub_rtp:host` are illegal. A missing colon, an empty side of the colon, or a second colon also returns `PARAM_INVALID`.

Effect on V2 automatic generation after configuration:

| Value | Effect |
| --- | --- |
| Unspecified | ScaleOut follows the DSMI InterconType. Then generate device UB CTP. Do not generate Host RoCE or ubmem. Do not filter the result |
| `uboe:device` or `ub_rtp:device` | Generate the matching ScaleOut edge. Do not use InterconType to choose the protocol. Both values together return `PARAM_INVALID`. A mismatch with the local InterconType fails |
| Specified, but none of `ub_ctp`, `ub_ctp:device`, or `ub_ctp:host` | Do not generate UB CTP |
| `ub_ctp:device` | Generate UB CTP in device mode only. After filtering, keep only device edges |
| `ub_ctp:host` | Generation still uses device plus host. After filtering, keep only host edges |
| `ub_ctp` | Same as writing both `ub_ctp:device` and `ub_ctp:host`. After filtering, both sides must remain, or the result is `PARAM_INVALID` |
| `roce:host` | After ScaleOut and UB CTP, also generate Host RoCE |
| `ubmem` | Append one device ubmem edge |
| `roce:device`, `hccs:device` | V2 does not generate edges for them. They only take part in the final filter, to keep matching edges that a manual list already has |

When the option key `EnableUseFabricMem` is `1` and `ubmem` was absent, the whole `protocol_desc` becomes only `ubmem`. To keep other protocols, write `ubmem` together with those values. When `HCCL_INTRA_ROCE_ENABLE=1`, V2 automatic generation ignores these values and emits only Host RoCE.

### topo_file_path

Set it with the `GlobalResourceConfig.topo_file_path` parameter. It lets the user choose the topo used by automatic generation. It serves only UB CTP automatic generation inside V2 AutoGen.

- Non-empty: use this JSON as the hardware topo. The automatic-generation path checks that it is a regular file no larger than 1 MiB. A manual `endpoint_list` skips the check, because that path does not read the topo.
- Empty or omitted: `GenerateLocalCommRes` uses the physical device mainboard id and looks for the default topo under `/usr/local/Ascend/driver/topo/950/`. If it is not found, UB generation fails.

`link_type` (`PEER2PEER` / `PEER2NET`) and `topo_type` (`1DMESH` / `CLOS`) in the topo decide which UB edges are generated. They are not the same field as `link_priority` below.

### Other Fields That Change Generation or Selection

| Parameter | Where | Effect |
| --- | --- | --- |
| `LocalCommRes` | option | A complete JSON (`net_instance_id` plus a non-empty `endpoint_list`) skips automatic generation. Without `endpoint_list`, V2 still generates automatically, but it reads the top-level `server_id` |
| `local_comm_res_path` | GlobalResourceConfig | File contents fill `LocalCommRes`. The path is ignored when the option already has `LocalCommRes`. The file limit is 1 MiB |
| `comm_resource_config.nic_topo_path` | GlobalResourceConfig | NIC topo for Host RoCE. When set, select the NIC from the topo. When omitted, use the DCMI affinity NIC. The same 1 MiB limit applies. A manual `endpoint_list` skips the check |
| `comm_resource_config.link_priority` | GlobalResourceConfig | **Not used during generation.** Used only when a same-instance UB D2D edge is selected. Only one value is accepted: `PEER2NET` or `PEER2PEER`. The default is `PEER2NET` |
| `HCCL_INTRA_ROCE_ENABLE=1` | environment variable | V2 automatic generation emits only Host RoCE. ScaleOut, UB, and ubmem do not run. A manual list is filtered down to `protocol=roce` |
| `EnableUseFabricMem` | option key of `Initialize` | The constant is `OPTION_ENABLE_USE_FABRIC_MEM`. `ParseUbMemOptions` writes `enable_ubmem_`, and `EnableUbMem()` reads it. The value `1` selects HixlEngine. If `protocol_desc` has no `ubmem`, `protocol_desc` becomes only `ubmem` |

`placement` means the NIC is on the host or the device. It is not the memory type of the user buffer.

---

## 3. Select the Generation Logic by Chip Type

`BuildEndpointList` calls `EndpointGenerator::AutoGenEndpointList` only when there is no usable manual `endpoint_list` and `aclrtGetDeviceCount` is greater than 0. A manual list is filtered by `protocol_desc`. When `ubmem` is requested, one ubmem edge is appended, and the function returns. That is not automatic generation.

A2, A3, and A5 use different LocalCommRes generation logic. This note calls the A2 and A3 logic V1, and the A5 logic V2.

Creating `HixlEngine` does not choose V1 or V2. The SoC check in `EngineFactory` only chooses `HixlEngine` or `CommEngine`. A2 and A3 can still enter `HixlEngine` because of `protocol_desc`, LocalCommRes 1.3, `BufferPool=0:0` with hcomm >= 9.1.0, or the option key `EnableUseFabricMem=1`. Automatic generation on those chips still uses V1. `CommEngine` does not call `AutoGenEndpointList`. `hixl_tool` does not go through `HixlEngine::Initialize`, but it calls the same `AutoGenEndpointList`. The selection rule is the same.

`AutoGenEndpointList` does not write `EndpointGeneratorV1::AutoGen` or `EndpointGeneratorV2::AutoGen` directly. It reads the SoC, then makes a virtual call through a base-class pointer:

```text
AutoGenEndpointList
  SocTypeUtil::GetSocType          aclrtGetSocName, mapped by prefix
  EndpointGeneratorBase::Create    construct V1 or V2 from SocType
  generator->AutoGen               virtual call into the matching subclass
```

The prefix table of `GetSocType` is in `soc_type.cc`. When `aclrtGetSocName` returns a null pointer or an empty string, this step fails and does not select a generator. A non-empty name that matches no prefix falls through to `kDefault`. `Create` (`endpoint_generator_base.cc`) looks only at this enumeration:

| `aclrtGetSocName` prefix | `SocType` | Object returned by `Create` | `generator->AutoGen` enters |
| --- | --- | --- | --- |
| `Ascend910B` | `kGen1` | `EndpointGeneratorV1` | `EndpointGeneratorV1::AutoGen` |
| `Ascend910_93` | `kGen2` | `EndpointGeneratorV1` | `EndpointGeneratorV1::AutoGen` |
| Any other name, including A5 | `kDefault` | `EndpointGeneratorV2` | `EndpointGeneratorV2::AutoGen`, section 4 |

The V2 generation order and the source of each edge field start in section 4. This note does not expand the V1 generation steps.

---

## 4. How Automatic Generation Chooses Edges

Section 3 enters here when `SocType` is `kDefault`. The entry is `EndpointGeneratorV2::AutoGen`, the LocalCommRes automatic-generation entry for the A5 case.

To follow only the overall flow, read 4.1 and the example in it. Sections 4.2, 4.3, and 4.4 are advanced. They explain where each edge field comes from. Skip them and continue at section 5.

```text
HCCL_INTRA_ROCE_ENABLE=1 ?
  yes -> generate only Host RoCE, then return
  no  -> ScaleOut
      -> AppendUbCtpEndpoints
      -> if roce:host is present, generate Host RoCE
      -> if ubmem is present, append ubmem
      -> filter by protocol_desc
```

### 4.1 Final Edges for Common protocol_desc Values

The rows below assume `HCCL_INTRA_ROCE_ENABLE` is off, and that no earlier step failed.

| Configuration | Generation | Approximate result after filtering |
| --- | --- | --- |
| Omitted or empty | ScaleOut from InterconType (fallback allowed) plus device UB | ScaleOut edge, if any, plus `ub_ctp:device` |
| `ub_ctp` | No ScaleOut. UB is device plus host | `ub_ctp:device` and `ub_ctp:host`. Missing either one fails |
| `ub_ctp:device` | Device UB only | Only device UB remains |
| `ub_ctp:host` | Still generated as device plus host, then device edges are dropped | Only host UB remains. Device edges are not required to remain |
| `uboe:device` | Generate UBoE after the InterconType check. Do not generate UB | One `uboe:device` |
| `ub_rtp:device` | Same path, generating UB_RTP | One `ub_rtp:device` |
| `uboe:device` plus `ub_ctp` | After ScaleOut succeeds, continue with device plus host UB | UBoE plus UB on both sides. If ScaleOut fails, UB does not run |
| `roce:host` | Do not generate ScaleOut or UB. Generate only Host RoCE | `roce:host` |
| `roce:device` | V2 has no generator for it | Empty after filtering. Initialization fails |
| `hccs:device` | V2 does not generate HCCS | Empty after filtering. Initialization fails |
| `ubmem` | Do not generate ScaleOut or UB. Append only ubmem | One `ubmem` |
| `ubmem` plus `ub_ctp:device` | Device UB, then append ubmem | Both remain |
| `uboe:device` plus `ub_rtp:device` | Conflict at parse time | Fails. Nothing is generated |
| Option key `EnableUseFabricMem=1` and ubmem was not written | The description is rewritten to only `ubmem` | Same as the `ubmem` row |

#### One walk-through

The machine is A5. `protocol_desc` is omitted, `HCCL_INTRA_ROCE_ENABLE` is unset, and there is no manual `endpoint_list`.

1. **Initialize and choose the engine.** The SoC is `kDefault`. With no `LocalCommRes` configured, the section 1 table selects `HixlEngine`.
2. **Generate.** This host can see an NPU, so section 3 enters V2 `AutoGen`. An empty description is the first row above: try one ScaleOut edge from InterconType (`uboe:device` or `ub_rtp:device`; the edge may be absent when the interconnect type does not fit), then generate `ub_ctp:device`. Host RoCE is not generated. Filtering keeps these edges.
3. **Listen.** After `BuildEndpointList` returns, section 5 runs `EndpointCreate` once for every edge in the list, and the local side starts listening. This step does not connect to the peer.
4. **Connect.** The control plane exchanges both `EndpointConfig` lists. Automatically generated ScaleOut and UB CTP edges are written as `superpod_<id>`. When the first entry of each list is the same, the same-instance rules apply. Section 5.1 usually selects one device `ub_ctp` pair before ScaleOut. The selected pair then goes through `HixlCSClientCreate` and `HixlCSClientConnect`.

The advanced detail starts here. After the `HCCL_INTRA_ROCE_ENABLE` check, `AutoGen` has three generation entries, plus one ubmem append and one filter:

1. `GenAutoScaleOutEndpoints`: ScaleOut. It does not read the topo.
2. `AppendUbCtpEndpoints` to `GenerateLocalCommRes`: UB CTP. It reads the topo, builds rootinfo, then emits edges.
3. `HostRoceEndpointGenerator::GenerateHostRoceEndpoints`: Host RoCE. It reads `nic_topo_path` or the DCMI NIC affinity.

The rest of this section states where the fields of these three steps come from. UB CTP is the only entry that uses topo, NPU, and rootinfo.

### 4.2 ScaleOut (advanced): `GenAutoScaleOutEndpoints`

The input `device_id` is the user device id from `aclrtGetDevice`. The function then calls `aclrtGetLogicDevIdByUserDevId` to get the logic id. This path does not open a topo file.

ScaleOut recognizes only two values: `uboe:device` and `ub_rtp:device`. An empty `protocol_desc` and a description that already names other values do not enter the same function.

| `protocol_desc` | Call | What ScaleOut does |
| --- | --- | --- |
| Empty | `GenerateScaleOutEndpointByInterconType` | Query the local InterconType and append at most one edge |
| Both `uboe:device` and `ub_rtp:device` | `GenScaleOutByProtocolDesc` | Return `PARAM_INVALID` immediately. UB CTP does not run |
| Exactly one of them | `GenScaleOutByProtocolDesc` | Generate one edge for that value and check it against InterconType |
| Non-empty, and neither value is present | `GenScaleOutByProtocolDesc` | Return success. Do not query InterconType and do not emit an edge |

The last row does not block the later UB CTP. `AutoGen` stops only when this function returns a failure.

#### Empty `protocol_desc`

Read this step by whether a ScaleOut edge exists and whether UB CTP still runs. When the query fails, or when a ScaleOut edge does not fit, the usual result is success: the list has no ScaleOut edge, and UB CTP still runs.

| Situation | ScaleOut edge | Later UB CTP |
| --- | --- | --- |
| DSMI does not support querying InterconType yet | None. A warning is logged | Continues |
| Type 4 (UB_RTP over NPU), and both the EID and SuperPoD are obtained | One `ub_rtp:device` | Continues |
| Type 0 or 2 (UBoE), and both the IP and SuperPoD are obtained | One `uboe:device` | Continues |
| Type 4, 0, or 2, but the EID, IP, or SuperPoD is missing | None. An EVENT is logged. This is not a failure | Continues |
| Type 1 or 3 (RoCE) | None. An EVENT is logged | Continues |
| `GetInterconType` fails | None | Does not run. `AutoGen` fails |
| Type is not 0, 1, 2, 3, or 4 | None | Does not run. Returns `FAILED` |

Type 4 uses `GenDefaultUbgEndpointConfig`. Type 0 or 2 uses `GenDefaultUboeEndpointConfig`. With an empty `protocol_desc`, a failure in either function only skips ScaleOut. It does not fail initialization. An explicit value has no such fallback. See the next subsection.

Fields of `GenDefaultUbgEndpointConfig`:

- `protocol=ub_rtp`, `placement=device`.
- `comm_id`: `GetUbgEidFromDcmi`. For each URMA device of the logic id, call `GetEidList`, skip an all-zero EID, and take the first EID whose `raw[7] & 0xC0 == 0x80`. Format it as a continuous hexadecimal string. If none exists, this function fails.
- `net_instance_id`: `GetScaleOutNetInstanceId`. Read `super_pod_id` from DCMI `SPOD_INFO` and form `superpod_<id>`.
- `plane`, `dst_eid`, and `server_id` stay empty.

Fields of `GenDefaultUboeEndpointConfig`:

- `protocol=uboe`, `placement=device`.
- `comm_id`: `GetUboeIp`. Call `DsmiProxy::GetDevSlotId` first. On failure, use the logic id as the slot, then `GetBondIpAddress`. If the IP cannot be obtained, this function fails.
- `net_instance_id` matches UBG. It comes from the local SuperPoD.
- `plane`, `dst_eid`, and `server_id` stay empty.

#### `uboe:device` or `ub_rtp:device` is set explicitly

This path is `GenScaleOutByProtocolDesc`. There is no "skip on generation failure" fallback.

1. When DSMI supports InterconType, the type must be read and must match the value. `ub_rtp:device` matches type 4. `uboe:device` matches type 0 or 2. A mismatch returns `FAILED`, and UB CTP does not run.
2. When DSMI does not support the query yet, skip that check and still call the matching `GenDefault*` for the written value.
3. If the EID, the IP, or `net_instance_id` fails, the whole ScaleOut step fails and UB CTP does not run.
4. On success, append this one edge to `endpoint_list`. The fields match the two `GenDefault*` functions above.

### 4.3 UB CTP (advanced): `AppendUbCtpEndpoints` to `GenerateLocalCommRes`

`ResolveUbCtpNeedAndMode` decides whether to enter this path, and whether host edges are required:

| protocol_desc | Enter | `LocalCommResGenerateMode` |
| --- | --- | --- |
| Empty | Yes | `kDeviceOnly` |
| Contains bare `ub_ctp` | Yes | `kDeviceAndHost` |
| Contains `ub_ctp:host` | Yes | `kDeviceAndHost`. Generation still includes device edges. After filtering, only host edges remain |
| Only `ub_ctp:device` | Yes | `kDeviceOnly` |
| Non-empty, and none of `ub_ctp`, `ub_ctp:device`, or `ub_ctp:host` | No | — |

This column is the generation mode of `GenerateLocalCommRes`, not the final `endpoint_list`. When only `ub_ctp:host` is written, `ResolveUbCtpNeedAndMode` sees the host value and sets `kDeviceAndHost`. `CollectForwardEdges` still emits device edges such as D2D and D2U first, then route, H2U, H2D, and D2H. `AppendUbCtpEndpoints` merges all of those edges into the list. `FilterEndpointsByProtocolDescList` then keeps only `ub_ctp:host`, and the device edges are dropped. Only bare `ub_ctp` checks, after filtering, that both device and host remain. `ub_ctp:host` does not do that check. If device-edge generation fails, the filter has not run yet and initialization has already failed.

`AppendUbCtpEndpoints` passes the physical id from `aclrtGetPhyDevIdByLogicDevId`, `topo_file_path` (an empty string when omitted), and the original user `LocalCommRes` text. When `topo_file_path` is empty, `ResolveDefaultLocalCommResPaths` uses the physical id to read the mainboard id, then selects a file by product form under `/usr/local/Ascend/driver/topo/950/`:

| mainboard id | Default file |
| --- | --- |
| `0x3` / `0x5` / `0x7` | `atlas_950_1.json` |
| `0x2D` / `0x2F` | `atlas_950_2.json` |
| `0x44` | `atlas_850_3.json` |
| `0x46` | `atlas_550EL_100.json` |
| `0x48` | `atlas_550EL_200.json` |
| Server ids (odd values in `0x21`–`0x2B`, or even values in `0x40`–`0x42`) | `atlas_850_1.json` |
| Other | Not found. UB generation fails |

The following differences from hcomm master `TopoGetFilePath` are unchanged and still open for discussion:

- Server detection still includes `0x21`, `0x40`, and `0x42`. hcomm does not treat these ids as Server.
- `0x05` still maps to `atlas_950_1.json`. hcomm has no such id.
- `0x68`, `0x6A`, `0x6C` (`atlas_350_1.json`, `atlas_350_2.json`, `atlas_350_3.json`) and `0x33` (`atlas_650E.json`) are not mapped.

An explicit path is free of the product-form mapping, but it must still be a regular file no larger than 1 MiB. The mainboard id also sets `is_server`. That flag is later used only for the remote-EID search of H2D and D2H.

The overall order is `GenerateLocalCommRes`, then `BuildLocalCommResResult`:

```text
ParseTopoFile
CollectRelatedNpuIds
BuildNpuRootinfos
CollectClosPgEids
CollectForwardEdges          D2D and D2U
Continue only for kDeviceAndHost:
  GenerateRouteDataViaDsmi   parse the same topo again
  CollectRouteDependentEdges H2U, H2D, and D2H
FillLocalCommResOutput       version=1.3, CLOS net_instance_id
ResolveLocalCommResServerId
```

Under `kDeviceAndHost`, a route failure fails `GenerateLocalCommRes`. D2D and D2U edges already computed are not appended to the `AutoGen` list. Zero edges return `PARAM_INVALID`. On success, `AppendUbCtpEndpoints` writes `server_id` onto every UB edge and merges them into `endpoint_list`. The internal `version` exists only in the `LocalCommRes` structure. It is not written back to the user's `LocalCommRes` option.

#### What the topo supplies

`ParseTopoFile` reads only the JSON `edge_list`. Each edge becomes a `TopoLink`:

| Field | Default | Who uses it |
| --- | --- | --- |
| `net_layer` | 0 | Used only on CLOS, to take that NPU's minimum layer |
| `link_type` | empty | D2D requires `PEER2PEER` |
| `topo_type` | empty | `1DMESH` or `CLOS` |
| `local_a`, `local_b` | 0 | Physical NPU ids of the two ends. D2D uses both |
| `remote_a`, `remote_b` | -1 | The current generation logic does not read them after parsing |
| `local_a_ports`, `local_b_ports` | empty when the field is absent | Port strings of the form `die/port`. The die can only be 0 or 1 |

`die/port` must be decimal throughout, for example `1/7`. A port that fails to parse is skipped, with an EVENT, when the die is resolved or CLOS keys are collected. It does not fail initialization by itself. A CLOS edge has no `local_b` by convention. The die and ports come only from `local_a_ports`, and only edges with `local_a == npu_id` are kept.

#### How NPUs are selected

`CollectRelatedNpuIds` does not search neighbors on the topo. It does this:

1. `aclrtGetDeviceCount` produces user ids `0 .. count-1`.
2. Each user id is converted to a physical id by `AclrtProxy::GetPhyDevIdByUserDevId`. One failed conversion skips only that id.
3. The resulting set is the NPUs visible to this process. If the current `phy_dev_id` is not in the set, the step fails.

Later uses differ:

- **CLOS rootinfo, D2U, and H2U** use only the current physical id.
- **Mesh rootinfo** uses `CollectFullMeshNpuIds`. Scan edges whose `topo_type` is `1DMESH` and whose one end is the current physical id. Put the current id and the peer id into a set, then intersect that set with the visible NPUs. This step does not look at `link_type`. When no such edge exists, mesh rootinfo is skipped and D2D has nothing to emit.
- **Route (`kDeviceAndHost` only)** builds one route for every physical id in the visible set. H2D turns all of those entries into edges. D2H then keeps only the current physical id.

#### How rootinfo is generated

`BuildNpuRootinfos` does CLOS for the current NPU first, then mesh. URMA devices come from DCMI. Convert the physical id to a logic id, then call `GetUrmaDeviceCnt` and `GetEidList`. All-zero EIDs are dropped. Byte 6 of the EID (the two characters at index 10 of the hexadecimal string) classifies it. A high nibble of `0x3` or `0x7` means a PG EID. If bit `0x4` of the high nibble is set, the die is 1; otherwise the die is 0. The low nibble is the port. Mesh and CLOS physical ports accept only `0..8`.

**CLOS, current physical id only. A query failure is a hard error:**

1. `ResolveClosDieIdFromTopo`: on the CLOS edges at that NPU's minimum `net_layer`, count parseable ports on die 0 and die 1, and take the die with more ports. When there is no CLOS edge or no parseable port, the die stays -1 and the function still succeeds. This die is only logged today. It does not take part in the grouping below.
2. `CollectClosPortKeys`: collect `local_a_ports` of that same CLOS set into a `die/port` set.
3. `LoadNpuUrmaDevices`: the current NPU must have at least one URMA device that has an EID.
4. `FillNpuClosRootInfo`: a URMA device counts as a CLOS group only when it has both a PG EID and physical ports, and every physical port falls in the CLOS key set. Sort groups by CLOS-port count, most first, in a stable order. The PG EID of the first group is `plane_pg_0`. The second group is `plane_pg_1`. If no group qualifies, `clos_pg_eids` is empty. D2U and H2U are skipped later. This is not a failure.

**Mesh, visible fullmesh endpoints. A peer query failure is a skip:**

1. `ResolveMeshDieIdFromTopo`: find the first `1DMESH` edge that yields a `die/port`, and use the die of that edge's first port. When there is no mesh edge, or no port parses, the die is -1 and the function still succeeds.
2. The current physical id reuses the URMA list already loaded for CLOS. Peers use `TryLoadNpuUrmaDevices`. A device-count query failure logs an EVENT and skips that NPU.
3. `FillNpuMeshRootInfo`: drop PG EIDs. Keep EIDs whose die equals the mesh die and whose port is in `0..8`. The key is `die/port`. When the die is -1, or no port matches, the map is empty and that NPU is not written into rootinfo.

Root information is therefore two tables, both hanging on `NpuRootInfo`:

- `port_to_eid`: mesh port to EID, used by D2D. It may contain the current id and peer ids.
- `clos_pg_eids`: at most two PG EIDs, attached only to the current id. `CollectClosPgEids` takes `[0]` and `[1]` unchanged as the two planes.

#### How edges are generated

Every edge has `protocol` `ub_ctp`. `net_instance_id` is written at the end as `superpod_<super_pod_id>`. It comes from DCMI `SPOD_INFO`, queried after the physical id is converted to a logic id.

**D2D, `GenerateD2DEdges`, does not depend on route.** If the current id has no rootinfo, or `port_to_eid` is empty, the function returns success with no D2D. Otherwise it scans the topo:

1. Drop edges whose `link_type` is not `PEER2PEER` or whose `topo_type` is not `1DMESH`.
2. The current physical id must be `local_a` or `local_b`. The other end is the peer. Both port lists must be non-empty and of equal length. Otherwise the step fails.
3. If the peer is not in rootinfo, log the skip. A peer outside the visible set, and a peer whose URMA query was skipped, both take this path.
4. Pair ports by index. If the local port is missing from its own `port_to_eid`, or the peer port is missing from the peer map, the step fails.
5. On a hit, append one edge: `placement=device`, `comm_id` is the local port EID, `dst_eid` is the peer port EID, and `plane` is empty. During selection, a non-empty `dst_eid` means PEER2PEER.

**D2U, `GenerateD2UEdges`, does not depend on route.** If `plane_pg_0` is non-empty, emit one edge. If `plane_pg_1` is non-empty, emit another. `placement=device`. `comm_id` is the matching PG EID. `plane` is the literal `plane_pg_0` or `plane_pg_1`. `dst_eid` is empty. During selection, this edge means PEER2NET.

**Route runs only for `kDeviceAndHost`.** `GenerateRouteDataViaDsmi` parses the same topo path again, then collects the visible NPUs again. Then:

1. Run `urma_admin show`. Group the output by UDMA device name. For a group that has a PG EID, record "device name to PG EID". If no group has one, the step fails.
2. For a group whose EID count is at least 8, extract `cXdY` from the device name. Record "CPU die to that group's PG EID" as the host 8-port PG. If the name cannot be extracted, skip that group. The step fails only when no group provides a host 8-port PG.
3. The current physical id gets its UB device name from DSMI `GetUbDevName`. Use the `cXdY` of that name to take `host_pg_eid`. If this step fails, route fails.
4. For each visible NPU, the mesh die must be parsed from the topo file. Otherwise the step fails. DSMI reads that NPU's UB device name, and step 1 supplies `local_eid`. Then use the DCMI URMA list to find `remote_eid`. Search on the **non-mesh die** (`1 - mesh_die`):
   - Server: a device with exactly 1 EID, and that EID is not a PG EID.
   - Non-server: exactly 3 EIDs (2 physical ports and 1 PG). The PG falls on the non-mesh die, and `remote_eid` is that PG.
5. One `RouteEntry` is `{device_id, local_eid, remote_eid}`. `local_eid` is the host-side PG. `remote_eid` is the device-side EID.

**H2U, `GenerateH2UEdges`.** If both plane PGs are empty, skip. Otherwise `host_pg_eid` must be non-empty. Emit one edge for each plane that exists: `placement=host`, `comm_id=host_pg_eid`, `plane` is `plane_pg_0` or `plane_pg_1`, and `dst_eid` is empty.

**H2D, `GenerateH2DEdges`.** Emit one edge for each route entry, including other visible NPUs. `placement=host`, `comm_id=local_eid`, `dst_eid=remote_eid`, and `plane` is empty.

**D2H, `GenerateD2HEdges`.** Keep only entries whose `device_id` equals the current physical id. `placement=device`, `comm_id=remote_eid`, and `dst_eid=local_eid`. Relative to H2D, `comm_id` and `dst_eid` are swapped.

`kDeviceOnly` stops after D2D and D2U. It does not call route, so there is no H2U, H2D, or D2H. `server_id` also stays empty, unless the user `LocalCommRes` JSON already has a top-level `server_id`. For `kDeviceAndHost`, `server_id` uses this priority. First, use the string in the user JSON. Next, use ACL `ACL_DEV_ATTR_SUPER_POD_SERVER_ID` when the value is not `65535`. Last, join the two host 8-port PG EIDs with `_`. The last form requires exactly two EIDs in the map.

### 4.4 Host RoCE and ubmem (advanced)

The Host RoCE entry is `GenerateHostRoceEndpoints`. When `HCCL_INTRA_ROCE_ENABLE=1`, it is the only generation step of `AutoGen`. Otherwise it runs only when `protocol_desc` contains `roce:host`. V2 has no generator for `roce:device`.

Steps:

1. `aclrtGetDevice` reads the user id, then converts it to a logic id. Either failure returns `PARAM_INVALID`.
2. Select the NIC name.
   - When `nic_topo_path` is set, the file must be a non-empty JSON object no larger than 1 MiB. The key is `npu:<user_id>`. The value is a two-part array `[preferred, avail]`. `preferred` has exactly one NIC name, of length 1 to 63. `avail` must be an empty array. Take that one name for the current user id. If that name later has no IPv4, the step fails. It does not try the next NIC.
   - When the path is omitted, DCMI topo query by NIC name must be available. `IbverbsProxy::ListNicNames` lists NICs, then sorts them by name. `GetTopoInfoByNicName` returning `-8255` fails immediately. A return of 0 with topo type UB (8) keeps the name. Other results are skipped. Names with no IPv4 are then dropped. Keep one name with `logic_id % remaining NIC count`. When fewer NICs are usable than there are NPUs, different logic ids land on the same NIC.
3. `net_instance_id` is still the DCMI SuperPoD `superpod_<id>`. If that query fails, Host RoCE fails.
4. For each kept NIC, query IPv4 again by NIC name and append one edge: `protocol=roce`, `placement=host`, and `comm_id` is that IPv4. If none is appended, the step fails.

ubmem is not generated from the topo. `AppendRequestedUbMemEndpoint` appends one edge only when `protocol_desc` contains the literal `ubmem`:

- `protocol=ubmem`, `placement=device`, and `comm_id` is the decimal string of the physical device id.
- `net_instance_id` calls `GetScaleOutNetInstanceId` again. It does not reuse a value from an existing edge.
- When `endpoint_list` is non-empty, `server_id` is copied from the first entry. ScaleOut runs before UB, so the first entry is usually a ScaleOut edge. When ScaleOut produced nothing, the first entry is a UB edge.

Filtering runs after all three entries finish. An empty `protocol_desc` keeps the full ScaleOut and UB result. A non-empty description keeps only the `protocol:placement` values that were written. `ubmem` is kept by protocol name. An empty filter result fails. Bare `ub_ctp` also requires both device and host `ub_ctp` in the result. `ub_ctp:host` generates both sides first, then drops device edges, and does not check that both sides remain.

---

## 5. From Endpoint Creation to the Link

`EndpointCreate` happens twice. After `BuildEndpointList`, local `HixlEngine::Initialize` creates an endpoint for every entry in the local `endpoint_list`, and only then listens. The peer process does the same during its own initialization. The two sides do not wait for each other, and neither side reads the other side's list. The function name in the log is `Endpoint::Initialize`:

```text
[endpoint.cc:78] Initialize:EndpointCreate start, protocol=ub_ctp, addr=EID[...], devPhyId=0
```

This log appears before `Connect`. One endpoint is created here for each edge in the list, including ScaleOut edges that are not selected later.

```text
HixlEngine::Initialize
  BuildEndpointList
  HixlServer::Initialize
    HixlCSServerCreate
      HixlCSServer::Initialize
        CreateEndpoint for every EndpointConfig
          Endpoint::Initialize -> EndpointCreate
        Register kMatchEndpointReq, kCreateChannelReq, and related messages
    When port > 0, HixlServer::RegisterProcessors
      Register kGetEndpointInfoReq
      HixlCSServerListen
```

`HixlCSServer::Initialize` does not register `kGetEndpointInfoReq`. After `HixlCSServerCreate` returns, only `port > 0` enters `HixlServer::RegisterProcessors`, and listen follows.

The list exchange, edge selection, a second client endpoint for the selected edge, and the link itself start only after the user calls `Connect`:

```text
HixlClient::Initialize
  TCP connect to the peer
  Send kGetEndpointInfoReq
  The peer serializes data_endpoint_config_list_ as JSON and sends it back
  EndpointMatcher::MatchEndpoints
  ClientHandlerFactory::Create
    Run EndpointCreate once more, only for the selected edges
HixlClient::Connect
  HixlCSClientConnect
```

What TCP carries is not a handle returned by `EndpointCreate`. It is the `EndpointConfig` list from generation. Selection runs only on the side that calls `Connect`. `net_instance_id` is not compared entry by entry. Only the first entry on each side is compared, and that comparison chooses the same-instance rules or the cross-instance rules. Only the same instance tries `ub_ctp`. A cross-instance link skips `ub_ctp`, HCCS, and ubmem, and chooses among `uboe:device`, `ub_rtp:device`, and RoCE.

Auto-generated ScaleOut and UB CTP both use `superpod_<super_pod_id>` from DCMI `SPOD_INFO`. Which of those edges is first does not change the same-instance or cross-instance branch. The branch changes only when the first entry of a manual list has a different `net_instance_id` from the peer's first entry.

### 5.1 Same Instance, and Every ub_ctp Edge on Both Sides Is device

A dedicated rule runs first. If it succeeds, the later table is not used. It requires exactly one pair, both sides `ub_ctp`, and the type D2D. The handler is DIRECT, and the link type is `UB_D2D`. The default V2 result of an empty `protocol_desc` usually takes this path, so device UB is tried before ScaleOut UBoE or UB_RTP. If this pair cannot be formed, continue at 5.2.

How D2D keeps one pair out of many `ub_ctp` edges is in 5.3. `link_priority` matters only here. The default is `PEER2NET`. It does not change the protocol order in 5.2.

### 5.2 Try One Priority Rule at a Time

Each row of the table is one candidate rule, tried from top to bottom. When that row finds a matching edge on both sides, it stops. Later rows are not examined. If no row matches, `Connect` fails.

The selected link is the `CommType` passed to the handler after the search stops. It is not a function return code, and the row does not create every edge in the list. DIRECT uses only the first edge found on each side. The UB row can keep at most 4 pairs, one for each direction.

Same instance:

| Order | Required on both sides | handler | Selected link |
| --- | --- | --- | --- |
| 1 | `ubmem` and `placement=device` | DIRECT | One `UBMEM` |
| 2 | A matching `ub_ctp` | UB | At most 4 pairs: D2D, H2D, D2H, and H2H |
| 3 | `hccs:device` | DIRECT | One `HCCS` |
| 4 | `uboe:device` | DIRECT | One `UBOE` |
| 5 | `ub_rtp:device` | DIRECT | One `UBG` |
| 6 | `roce:device` | DIRECT | One `ROCE` |
| 7 | `roce:host` | DIRECT | One `ROCE` |

A cross-instance link has no first three rows. From high to low it is `uboe:device`, `ub_rtp:device`, `roce:device`, and `roce:host`. Every handler is DIRECT. Across SuperPoDs, ScaleOut comes before RoCE. In the same instance, device UB comes before ScaleOut.

When `num_workers > 1`, both DIRECT and UB switch to the matching multi-channel handler. ubmem still uses the single-channel Direct handler even when the worker count is greater than 1.

### 5.3 How a UB Group Is Paired

UB accepts only `protocol == ub_ctp`. The remote index is `(dst_eid, plane, placement)`. `MatchKey` allows empty fields to match each other.

1. **D2D**: compare device with device only. Sort candidates by `link_priority`, then take the first pair that matches.
   - A non-empty `dst_eid` is PEER2PEER (mesh direct).
   - Otherwise a non-empty `plane` is PEER2NET (CLOS D2U).
   - If both are empty, the type is OTHER. When the priority is `PEER2NET`, OTHER ranks after PEER2PEER.
   - Within the same link type, sort `plane` strings in ascending order.
2. After the D2D attempt, the other directions are not reselected by priority. Local edges are sorted with a non-empty `dst_eid` first, then by `plane`.
3. **H2H**: both sides are host, the `plane` is the same, and `server_id` is the same and non-empty. The local `comm_id` is changed to the peer `comm_id`, which means loopback.
4. **H2D / D2H**: use the local `comm_id + plane` to find the other placement in the peer map. `ParseCommType` decides the type from the two placements.
5. Each of the four types keeps at most one pair. The total is at most 4. Zero pairs fail this group rule, and the next row of 5.2 is tried.

### 5.4 Create the Client Endpoint After Selection

The selected `EndpointConfig` becomes an `EndpointDesc` inside the handler:

| Field | Conversion |
| --- | --- |
| `placement=device/host` | `ENDPOINT_LOC_TYPE_DEVICE` / `HOST`. A device edge also fills the device location |
| `roce` / `ub_ctp` / `uboe` / `ub_rtp` / `hccs` / `ubmem` | `COMM_PROTOCOL_ROCE` / `UBC_CTP` / `UBOE` / `UBG` / `HCCS` / `UB_MEM` |
| `roce` and `uboe` | `comm_id` is parsed as an IP address |
| `hccs`, and numeric `ubmem` | `comm_id` is parsed as a device id |
| `ub_ctp` and `ub_rtp` | `comm_id` is parsed as an EID |

A single-channel `DirectClientHandler` calls `HixlCSClientCreate` once for this pair. When `num_workers` is greater than 1 and the type is not `ubmem`, `DirectMultiChannelHandler` creates one client for each `num_workers`. A UB handler creates once for each `CommType`. `HixlCSClient::InitBaseClient` runs `Endpoint::Initialize` again on the selected local edge. The log is again `EndpointCreate start`. This is the client endpoint used for the link. It is not the same object as the endpoints created for listening during initialization.

After `HixlClient::Initialize` returns, `HixlClient::Connect` calls `HixlCSClientConnect` to finish the link. UB lazy mode does not connect at this step. It defers `HixlCSClientConnect` until transfer.

---

## Maintainer write-back table

When generation or edge selection changes, update the code first, then update the section in this table. Do not update only the result table in section 4.1.

| Change site | Section to update | Source file |
| --- | --- | --- |
| Engine selection | Section 1 | `engine_factory.cc` |
| Whether automatic generation runs, and whether it uses V1 or V2 | Section 3 | `AutoGenEndpointList` in `endpoint_generator.cc`, `Create` in `endpoint_generator_base.cc`, and `soc_type.cc` |
| Parsing of `protocol_desc`, topo, and NIC topo | Section 2 | `hixl_options.cc` and `endpoint_generator_base.cc` |
| Final edges for a common `protocol_desc` | Section 4.1 | Update the result table together with the behavior in sections 4.2–4.4 |
| ScaleOut edges | Section 4.2 | `GenAutoScaleOutEndpoints` and `GenDefaultUbg/UboeEndpointConfig` in `endpoint_generator_v2.cc` |
| UB CTP topo, NPUs, rootinfo, and edges | Section 4.3 | `local_comm_res_generator_v1.cc` and `rootinfo_builder_generator_v1.cc` |
| Host RoCE, ubmem, and filtering | Section 4.4 | `host_roce_endpoint_generator.cc`, `AppendRequestedUbMemEndpoint`, and `FilterEndpointsByProtocolDescList` |
| Edge selection and endpoint creation | Section 5 | `endpoint_matcher.cc`, `hixl_client.cc`, and `client_handler_factory.cc` |

---

## Automatic generation and endpoint selection

The scope is HixlEngine. Initialization produces `endpoint_list`. Before `Connect`, `EndpointMatcher` selects edges and creates the client endpoint. This section does not expand V1 generation.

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
    Note over Factory: Parse GlobalResourceConfig, protocol_desc, and topo_file_path<br/>Read local_comm_res_path when LocalCommRes is absent

    alt EnableUseFabricMem=1
        Factory-->>Eng: Construct HixlEngine. Edges are not generated yet
    else LocalCommRes is non-empty
        alt version is 1.3
            Factory-->>Eng: Construct HixlEngine. Edges are not generated yet
        else version is not 1.3
            Factory-->>App: CommEngine. protocol_desc, BufferPool, and SoC are not checked
        end
    else protocol_desc is non-empty
        Factory-->>Eng: Construct HixlEngine. Edges are not generated yet
    else BufferPool=0:0 and hcomm >= 9.1.0
        Factory-->>Eng: Construct HixlEngine. Edges are not generated yet
    else SoC=kDefault
        Factory-->>Eng: Construct HixlEngine. Edges are not generated yet
    else any other case
        Factory-->>App: CommEngine. BuildEndpointList is not called
    end
    Note over Eng,Gen: The steps below continue only when HixlEngine is selected

    Eng->>Gen: BuildEndpointList
    alt JSON has a string net_instance_id and a non-empty endpoint_list
        Gen->>Gen: Parse the manual list and filter it by protocol_desc
        opt HCCL_INTRA_ROCE_ENABLE=1
            Gen->>Gen: Keep only protocol=roce
        end
        Note over Gen: An empty result returns PARAM_INVALID and does not switch to AutoGen
    else No usable endpoint_list
        Gen->>Gen: aclrtGetDeviceCount
        alt Device count is 0
            Gen-->>Eng: PARAM_INVALID. The user must provide endpoint_list
        else An NPU is visible
            Gen->>Gen: AutoGenEndpointList
            Gen->>Gen: GetSocType, then EndpointGeneratorBase::Create
            alt Ascend910B or Ascend910_93
                Note over Gen: EndpointGeneratorV1. This note does not expand it
            else Any other model, including A5
                V2->>V2: EndpointGeneratorV2::AutoGen
                alt HCCL_INTRA_ROCE_ENABLE=1
                    V2->>V2: Generate only roce:host. ScaleOut, UB, and ubmem do not run
                else Intra RoCE is not enabled
                    V2->>V2: GenAutoScaleOutEndpoints
                    alt protocol_desc is empty
                        V2->>V2: Emit at most one uboe or ub_rtp edge from InterconType
                        Note over V2: Skip the edge when the query fails or no edge fits. UB continues<br/>AutoGen fails when GetInterconType fails or the type is invalid
                    else Both uboe:device and ub_rtp:device are set
                        V2-->>Eng: PARAM_INVALID. UB does not run
                    else Only one of them is set
                        V2->>V2: Generate that value and check it against InterconType
                        Note over V2: UB does not run when they differ, or when EID, IP, or net_instance_id fails
                    else Non-empty, and neither value is present
                        V2->>V2: Emit no ScaleOut edge. UB continues
                    end
                    Note over V2: The steps below continue only after ScaleOut returns success. On a conflict or a failed check, UB, Host RoCE, and ubmem do not run
                    V2->>V2: AppendUbCtpEndpoints
                    alt Non-empty, and none of ub_ctp, ub_ctp:device, or ub_ctp:host is present
                        Note over V2: Do not enter UB
                    else Enter UB
                        alt topo_file_path is empty
                            V2->>V2: Select the default file under driver/topo/950 by mainboard id
                        else The user set a topo file
                            V2->>V2: Use that JSON. It must be a regular file no larger than 1 MiB
                        end
                        V2->>V2: GenerateLocalCommRes
                        Note over V2: Empty, or only ub_ctp:device, emits device edges<br/>ub_ctp or ub_ctp:host emits device plus host<br/>A missing CLOS is not a failure by itself
                    end
                    opt protocol_desc contains roce:host
                        V2->>V2: Generate roce:host from nic_topo_path or DCMI
                    end
                    opt protocol_desc contains ubmem, or EnableUseFabricMem rewrites the list to only ubmem
                        V2->>V2: Append one device ubmem edge. comm_id is the physical device id
                    end
                    V2->>V2: Filter by protocol_desc
                    Note over V2: An empty description keeps ScaleOut and UB<br/>A non-empty description keeps only the listed values. An empty result fails<br/>Bare ub_ctp also requires both device and host
                end
            end
            alt The generated result is empty
                Gen-->>Eng: PARAM_INVALID
            else The generated result is non-empty
                Gen->>Gen: Fill local information on placement=device edges
            end
        end
    end

    Eng->>Srv: HixlServer::Initialize(endpoint_list)
    Srv->>Srv: HixlCSServerCreate, then HixlCSServer::Initialize
    loop Each local EndpointConfig
        Srv->>Srv: Endpoint::Initialize. Log EndpointCreate start
    end
    Note over Srv: HixlCSServer registers kMatchEndpointReq, kCreateChannelReq, and related messages
    opt port is greater than 0
        Srv->>Srv: RegisterProcessors registers kGetEndpointInfoReq
        Srv->>Srv: HixlCSServerListen
    end
    Note over Eng,Srv: Each peer process finishes the initialization above on its own. The two sides do not wait for each other

    App->>Cli: Connect(remote)
    Cli->>Srv: TCP, kGetEndpointInfoReq
    Srv-->>Cli: The serialized EndpointConfig list, not a created handle
    Cli->>Match: MatchEndpoints(local list, peer list)
    Match->>Match: Compare only the first net_instance_id on each side

    alt The first entries match. Same instance
        opt Every ub_ctp edge on both sides is device, and one D2D pair matches
            Match->>Match: Select UB_D2D and do not consult the priority table
            Note over Match: link_priority decides only this D2D edge<br/>The default is PEER2NET. A non-empty dst_eid means mesh
        end
        opt The rule above does not match
            Match->>Match: ubmem, then the ub_ctp group, then hccs:device
            Match->>Match: uboe:device, ub_rtp:device, roce:device, roce:host
            Note over Match: Stop when one row is present on both sides<br/>A UB group keeps at most four pairs: D2D, H2D, D2H, and H2H
        end
    else The first entries differ. Cross instance
        Match->>Match: Skip ub_ctp, HCCS, and ubmem
        Match->>Match: uboe:device, ub_rtp:device, roce:device, roce:host
    end

    alt No rule matches
        Match-->>App: Connect fails
    else One or more pairs are selected
        Cli->>Cli: EndpointCreate again, only for the selected local edges
        Cli->>Cli: HixlCSClientConnect establishes the link
        Note over Cli: UB lazy mode defers this step until transfer
    end
```

/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <shared_mutex>
#include <string>
#include <unordered_set>
#include <vector>

#include "hixl_engine.h"
#include "hixl_options.h"
#include "common/hixl_utils.h"
#include "engine/engine_md.h"
#include "engine/endpoint_generator/endpoint_generator.h"
#include "common/hixl_checker.h"
#include "common/hixl_log.h"
#include "common/llm_utils.h"
#include "common/scope_guard.h"
#include "common/tls/tls_manager.h"
#include "profiling/prof_reporter.h"
#include "acl/acl.h"
#include "cs/ubmem/ubmem_allocator.h"

namespace hixl {
namespace {
constexpr const char BUFFER_POOL_DISABLED[] = "0:0";

// 是否真的加过计数由 ClientManager 按 max_channel 决定。未配置时 transfer_use 保持 false。
struct TransferUseGuard {
  bool *owned = nullptr;
  ClientPtr *client = nullptr;

  ~TransferUseGuard() {
    if ((owned != nullptr) && *owned && (client != nullptr) && (*client != nullptr)) {
      (*client)->ReleaseUse();
    }
  }
};

}  // namespace

bool HixlEngine::IsInitialized() const {
  return is_initialized_.load(std::memory_order::memory_order_relaxed);
}

Status HixlEngine::InitServer() {
  std::string ip;
  int32_t port = 0;
  if (EngineMd::ParseEngineAddress(local_engine_, ip, port)) {
    HIXL_CHK_BOOL_RET_STATUS(!global_config_.listen_info.has_value(), PARAM_INVALID,
                             "[HixlEngine] listen_info option is only valid for named engine, local_engine:%s.",
                             local_engine_.c_str());
    listen_enabled_ = (port > 0);
  } else {
    listen_enabled_ = true;
    if (global_config_.listen_info.has_value()) {
      HIXL_CHK_STATUS_RET(EngineMd::ParseListenInfoRequirePort(global_config_.listen_info.value(), ip, port),
                          "[HixlEngine] Failed to parse listen_info option:%s.",
                          global_config_.listen_info.value().c_str());
    } else {
      HIXL_CHK_STATUS_RET(EngineMd::GetLocalHostIp(ip),
                          "[HixlEngine] No available non-loopback IPv4/IPv6 interface for named engine:%s.",
                          local_engine_.c_str());
    }
  }
  listen_ip_ = ip;
  actual_port_ = port;
  HIXL_CHK_STATUS_RET(server_.Initialize(ip, port, endpoint_list_, global_config_, listen_enabled_),
                      "[HixlEngine] Failed to initialize HixlEngine, local_engine:%s", local_engine_.c_str());
  if (listen_enabled_ && port == 0) {
    uint32_t listened_port = 0U;
    HIXL_CHK_STATUS_RET(server_.GetListenPort(listened_port),
                        "[HixlEngine] Failed to read back listening port, local_engine:%s.", local_engine_.c_str());
    HIXL_CHK_BOOL_RET_STATUS(listened_port > 0U, FAILED, "[HixlEngine] Listening port readback got 0, local_engine:%s.",
                             local_engine_.c_str());
    actual_port_ = static_cast<int32_t>(listened_port);
  }
  return SUCCESS;
}

Status HixlEngine::ExportLocalMD(std::string &md) {
  HIXL_CHK_STATUS_RET(CheckInitialized(), "[HixlEngine] Failed to export local md, engine is not initialized");
  HIXL_CHK_BOOL_RET_STATUS(listen_enabled_, UNSUPPORTED,
                           "[HixlEngine] ExportLocalMD requires a listening engine, local_engine:%s.",
                           local_engine_.c_str());
  const bool is_ipv6 = listen_ip_.find(':') != std::string::npos;
  const std::string listen_info = (is_ipv6 ? "[" + listen_ip_ + "]" : listen_ip_) + ":" + std::to_string(actual_port_);
  EngineMd engine_md{kEngineMdVersion, local_engine_, listen_info, {}};
  {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    engine_md.mem.reserve(mem_map_.size());
    for (const auto &entry : mem_map_) {
      engine_md.mem.push_back(EngineMdMem{entry.second.mem.addr, entry.second.mem.len});
    }
  }
  HIXL_CHK_BOOL_RET_STATUS(engine_md.mem.size() <= kMaxEngineMdMemCount, PARAM_INVALID,
                           "[HixlEngine] Failed to export local md, registered memory count:%zu exceeds the "
                           "import limit:%zu, local_engine:%s.",
                           engine_md.mem.size(), kMaxEngineMdMemCount, local_engine_.c_str());
  HIXL_CHK_STATUS_RET(engine_md.Serialize(md), "[HixlEngine] Failed to serialize engine md.");
  HIXL_EVENT("[HixlEngine] export local md success, local_engine:%s, listen_info:%s, mem_count:%zu",
             local_engine_.c_str(), listen_info.c_str(), engine_md.mem.size());
  return SUCCESS;
}

Status HixlEngine::ImportRemoteMD(const std::string &md, std::string &remote_engine) {
  HIXL_CHK_STATUS_RET(CheckInitialized(), "[HixlEngine] Failed to import remote md, engine is not initialized");
  EngineMd parsed;
  HIXL_CHK_STATUS_RET(EngineMd::Deserialize(md, parsed), "[HixlEngine] Failed to deserialize remote md.");
  HIXL_CHK_BOOL_RET_STATUS(parsed.engine_name != local_engine_, PARAM_INVALID,
                           "[HixlEngine] Do not support importing self md, engine:%s.", local_engine_.c_str());
  remote_engine = parsed.engine_name;
  auto with_context = aclrt_context_.GetContextGuard();
  ClientConfig config{};
  BuildClientConfig(AscendString(parsed.engine_name.c_str()), config, GetConnectTimeoutMs(), false);
  config.server_addr = parsed.listen_info;
  std::vector<MemHandleInfo> mem_info_list;
  {
    // 锁内完成导入：与 RegisterMem/DeregisterMem 互斥，保证增量推送不漏正在建链的链路。
    std::shared_lock<std::shared_mutex> lock(mutex_);
    CopyMemInfoListLocked(mem_info_list);
    HIXL_CHK_STATUS_RET(client_manager_.ImportRemoteMD(config, parsed, mem_info_list),
                        "[HixlEngine] Failed to import remote engine:%s, dial_addr:%s", parsed.engine_name.c_str(),
                        parsed.listen_info.c_str());
  }
  {
    // 导入成功才登记：失败/地址冲突不留地址，重新导入即可。
    std::unique_lock<std::shared_mutex> lock(mutex_);
    remote_listen_addrs_[parsed.engine_name] = parsed.listen_info;
  }
  HIXL_EVENT("[HixlEngine] import remote md success, local_engine:%s, remote_engine:%s, listen_info:%s",
             local_engine_.c_str(), parsed.engine_name.c_str(), parsed.listen_info.c_str());
  return SUCCESS;
}

Status HixlEngine::Initialize(const HixlOptions &options) {
  HIXL_EVENT("[HixlEngine] initialize start, local_engine:%s", local_engine_.c_str());
  std::lock_guard<std::shared_mutex> lock(mutex_);
  HIXL_CHK_STATUS_RET(options.CheckSupportedOptions(GetSupportedOptionKeys()), "[HixlEngine] Unsupported option");
  enable_ubmem_ = options.EnableUbMem().value_or(false);
  const auto &raw = options.RawOptions();
  const auto &hixl_bp_it = raw.find(hixl::OPTION_BUFFER_POOL);
  const auto &adxl_bp_it = raw.find(adxl::OPTION_BUFFER_POOL);
  auto bp_it = (hixl_bp_it != raw.cend()) ? hixl_bp_it : adxl_bp_it;
  if (bp_it != raw.cend()) {
    HIXL_CHK_BOOL_RET_STATUS(std::string(bp_it->second.GetString()) == BUFFER_POOL_DISABLED, PARAM_INVALID,
                             "Invalid option fields, OPTION_BUFFER_POOL for hixl engine only supports %s",
                             BUFFER_POOL_DISABLED);
  }
  HIXL_CHK_BOOL_RET_STATUS(!IsInitialized(), FAILED, "[HixlEngine] Engine is already initialized");
  global_config_ = options.GlobalResourceCfgRef().value_or(GlobalResourceConfig{});
  HIXL_MAKE_GUARD(wipe_tls_key, ([this]() { global_config_.tls_config.WipeKey(); }));
  HIXL_CHK_STATUS_RET(EngineMd::CheckEngineName(local_engine_), "[HixlEngine] Invalid local_engine:%s.",
                      local_engine_.c_str());
  std::string local_comm_res;
  HIXL_CHK_STATUS_RET(EndpointGenerator::BuildEndpointList(options, local_engine_, local_comm_res, endpoint_list_),
                      "[HixlEngine] Failed to build endpoint list from options");
  HIXL_CHK_STATUS_RET(TlsManager::GetInstance().Initialize(global_config_.tls_config),
                      "[HixlEngine] Failed to initialize TLS");
  HIXL_DISMISSABLE_GUARD(tls_guard, ([]() { TlsManager::GetInstance().Finalize(); }));
  HIXL_CHK_STATUS_RET(aclrt_context_.CreateContext(), "[HixlEngine] Failed to create optional aclrt context");
  auto with_context = aclrt_context_.GetContextGuard();
  HIXL_DISMISSABLE_GUARD(ctx_fail_guard, ([this]() {
                           (void)server_.Finalize();
                           (void)client_manager_.Finalize();
                         }));
  HIXL_CHK_STATUS_RET(InitServer(), "[HixlEngine] Failed to initialize server, local_engine:%s, local_comm_res:%s",
                      local_engine_.c_str(), local_comm_res.c_str());
  rdma_traffic_class_ = options.RdmaTrafficClass();
  rdma_service_level_ = options.RdmaServiceLevel();
  auto_connect_ = options.AutoConnect().value_or(false);
  HIXL_CHK_STATUS_RET(client_manager_.Initialize(auto_connect_, global_config_.channel_pool.max_channel),
                      "[HixlEngine] Failed to initialize client manager");
  HIXL_DISMISS_GUARD(ctx_fail_guard);
  HIXL_DISMISS_GUARD(tls_guard);
  is_initialized_ = true;
  HIXL_EVENT("[HixlEngine] initialize success, local_engine:%s, endpoint_count:%zu, auto_connect:%d",
             local_engine_.c_str(), endpoint_list_.size(), static_cast<int32_t>(auto_connect_.load()));
  return SUCCESS;
}

Status HixlEngine::RegisterMem(const MemDesc &mem, MemType type, MemHandle &mem_handle) {
  HIXL_CHK_STATUS_RET(CheckInitialized(), "[HixlEngine] Failed to register mem, engine is not initialized");
  // MallocMem memory is DEVICE VMM memory; treat it as DEVICE so the RoCE host-register path is
  // not entered for addresses it allocated.
  if (type == MemType::MEM_HOST && UbMemAllocator::IsAllocatedByMallocMem(mem.addr)) {
    type = MemType::MEM_DEVICE;
    HIXL_LOGI("[HixlEngine] RegisterMem treats adxl::MallocMem address as DEVICE, addr:0x%lx", mem.addr);
  }
  HIXL_EVENT("[HixlEngine] register mem start, local_engine:%s, type:%s, addr:0x%lx, len:%zu", local_engine_.c_str(),
             MemTypeToString(type).c_str(), mem.addr, mem.len);
  auto with_context = aclrt_context_.GetContextGuard();
  std::lock_guard<std::shared_mutex> lock(mutex_);
  HIXL_CHK_STATUS_RET(server_.RegisterMem(mem, type, mem_handle),
                      "[HixlEngine] Failed to register mem, type:%s, addr:0x%lx, size:%zu bytes",
                      MemTypeToString(type).c_str(), mem.addr, mem.len);
  if (mem_map_.find(mem_handle) == mem_map_.end()) {
    const MemHandleInfo mem_info{mem_handle, mem, type};
    const Status push_ret = client_manager_.RegisterMem(mem_info);
    if (push_ret != SUCCESS) {
      // manager 已回退链路侧登记；引擎侧不提交登记簿、撤销 endpoint，注册可整体重试。
      (void)server_.DeregisterMem(mem_handle);
      HIXL_LOGE(push_ret,
                "[HixlEngine] Failed to push registered memory to clients, rolled back, mem_handle:%p, type:%s, "
                "addr:0x%lx",
                mem_handle, MemTypeToString(type).c_str(), mem.addr);
      mem_handle = nullptr;
      return push_ret;
    }
    mem_map_.emplace(mem_handle, mem_info);
  }
  HIXL_EVENT("[HixlEngine] register mem success, local_engine:%s, type:%s, addr:0x%lx, len:%zu, handle:%p",
             local_engine_.c_str(), MemTypeToString(type).c_str(), mem.addr, mem.len, mem_handle);
  return SUCCESS;
}

Status HixlEngine::DeregisterMem(MemHandle mem_handle) {
  auto with_context = aclrt_context_.GetContextGuard();
  std::lock_guard<std::shared_mutex> lock(mutex_);
  const auto &it = mem_map_.find(mem_handle);
  if (it == mem_map_.end()) {
    HIXL_LOGW("[HixlEngine] handle:%p is not registered", mem_handle);
    return SUCCESS;
  }
  const MemHandleInfo mem_info = it->second;
  HIXL_EVENT("[HixlEngine] deregister mem start, local_engine:%s, type:%s, addr:0x%lx, len:%zu, handle:%p",
             local_engine_.c_str(), MemTypeToString(mem_info.type).c_str(), mem_info.mem.addr, mem_info.mem.len,
             mem_handle);
  HIXL_CHK_STATUS_RET(client_manager_.DeregisterMem(mem_handle),
                      "[HixlEngine] Failed to deregister local memory for all clients, mem_handle:%p, type:%s, "
                      "addr:0x%lx, len:%zu, local_engine:%s",
                      mem_handle, MemTypeToString(mem_info.type).c_str(), mem_info.mem.addr, mem_info.mem.len,
                      local_engine_.c_str());
  HIXL_CHK_STATUS_RET(server_.DeregisterMem(mem_handle),
                      "[HixlEngine] Failed to deregister server mem, mem_handle:%p, type:%s, addr:0x%lx, len:%zu, "
                      "local_engine:%s",
                      mem_handle, MemTypeToString(mem_info.type).c_str(), mem_info.mem.addr, mem_info.mem.len,
                      local_engine_.c_str());
  mem_map_.erase(it);
  HIXL_EVENT("[HixlEngine] deregister mem success, local_engine:%s, type:%s, addr:0x%lx, len:%zu, handle:%p",
             local_engine_.c_str(), MemTypeToString(mem_info.type).c_str(), mem_info.mem.addr, mem_info.mem.len,
             mem_handle);
  return SUCCESS;
}

Status HixlEngine::Connect(const AscendString &remote_engine, int32_t timeout_in_millis) {
  HIXL_CHK_STATUS_RET(CheckInitialized(), "[HixlEngine] Failed to connect, engine is not initialized");
  HIXL_CHK_BOOL_RET_SPECIAL_STATUS(!enable_ubmem_ && (strcmp(local_engine_.c_str(), remote_engine.GetString()) == 0),
                                   PARAM_INVALID,
                                   "[HixlEngine] Do not support connection with self, please check remote engine. "
                                   "local_engine:%s, remote_engine:%s",
                                   local_engine_.c_str(), remote_engine.GetString());
  HIXL_EVENT("[HixlEngine] connect start, local_engine:%s, remote_engine:%s, timeout_ms:%d", local_engine_.c_str(),
             remote_engine.GetString(), timeout_in_millis);
  auto with_context = aclrt_context_.GetContextGuard();
  ClientConfig config{};
  BuildClientConfig(remote_engine, config, timeout_in_millis, false);
  std::vector<MemHandleInfo> mem_info_list;
  ClientPtr client_ptr = nullptr;
  Status ret;
  {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    CopyMemInfoListLocked(mem_info_list);
    ret = client_manager_.GetOrCreateClient(config, mem_info_list, timeout_in_millis, client_ptr);
  }
  HIXL_CHK_BOOL_RET_SPECIAL_STATUS(ret == ALREADY_CONNECTED, ALREADY_CONNECTED,
                                   "[HixlEngine] remote_engine:%s is already connected to local_engine:%s",
                                   remote_engine.GetString(), local_engine_.c_str());
  HIXL_CHK_STATUS_RET(ret, "[HixlEngine] Failed to connect client, local_engine:%s, remote_engine:%s, timeout:%d ms",
                      local_engine_.c_str(), remote_engine.GetString(), timeout_in_millis);
  HIXL_EVENT("[HixlEngine] connect success, local_engine:%s, remote_engine:%s, timeout_ms:%d", local_engine_.c_str(),
             remote_engine.GetString(), timeout_in_millis);
  return SUCCESS;
}

Status HixlEngine::Disconnect(const AscendString &remote_engine, int32_t timeout_in_millis) {
  HIXL_EVENT("[HixlEngine] disconnect start, local_engine:%s, remote_engine:%s, timeout_ms:%d", local_engine_.c_str(),
             remote_engine.GetString(), timeout_in_millis);
  auto with_context = aclrt_context_.GetContextGuard();
  HIXL_CHK_STATUS_RET(client_manager_.DestroyClient(remote_engine.GetString()),
                      "[HixlEngine] Failed to disconnect, local_engine:%s, remote_engine:%s, timeout:%d ms",
                      local_engine_.c_str(), remote_engine.GetString(), timeout_in_millis);
  HIXL_EVENT("[HixlEngine] disconnect success, local_engine:%s, remote_engine:%s, timeout_ms:%d", local_engine_.c_str(),
             remote_engine.GetString(), timeout_in_millis);
  return SUCCESS;
}

void HixlEngine::Disconnect() {
  HIXL_EVENT("[HixlEngine] disconnect all start, local_engine:%s", local_engine_.c_str());
  auto with_context = aclrt_context_.GetContextGuard();
  Status ret = client_manager_.Finalize();
  if (ret != SUCCESS) {
    HIXL_LOGE(FAILED, "[HixlEngine] Failed to disconnect with all clients, local_engine:%s", local_engine_.c_str());
  } else {
    HIXL_EVENT("[HixlEngine] disconnect all success, local_engine:%s", local_engine_.c_str());
  }
}

Status HixlEngine::TransferSync(const AscendString &remote_engine, TransferOp operation,
                                const std::vector<TransferOpDesc> &op_descs, int32_t timeout_in_millis) {
  HIXL_LOGI("[HixlEngine] Synchronous transmission started, local_engine:%s, remote_engine:%s, timeout:%d ms",
            local_engine_.c_str(), remote_engine.GetString(), timeout_in_millis);
  auto with_context = aclrt_context_.GetContextGuard();
  ClientPtr client_ptr;
  bool transfer_use = false;
  const TransferUseGuard release{&transfer_use, &client_ptr};
  // The implicit connect honors connect_config.timeout; without it the call's own timeout applies.
  const int32_t connect_timeout = GetConnectTimeoutMs(timeout_in_millis);
  HIXL_CHK_STATUS_RET(AutoConnect(remote_engine, connect_timeout, client_ptr, transfer_use),
                      "[HixlEngine] Failed to auto connect before TransferSync, local_engine:%s, remote_engine:%s",
                      local_engine_.c_str(), remote_engine.GetString());
  HixlProfType type = (operation == READ ? HixlProfType::HixlOpBatchRead : HixlProfType::HixlOpBatchWrite);
  HIXL_API_PROFILING(type);
  Status ret = client_ptr->TransferSync(op_descs, operation, timeout_in_millis);
  if (ret != SUCCESS) {
    HIXL_LOGE(ret, "[HixlEngine] Failed to TransferSync, local_engine:%s, remote_engine:%s, timeout:%d ms",
              local_engine_.c_str(), remote_engine.GetString(), timeout_in_millis);
    HIXL_CHK_STATUS_RET(AutoDisconnect(remote_engine.GetString(), connect_timeout),
                        "[HixlEngine] Failed to disconnect on error.");
    return ret;
  }
  HIXL_LOGI("[HixlEngine] Synchronous transmission succeeded, local_engine:%s, remote_engine:%s, timeout:%d ms",
            local_engine_.c_str(), remote_engine.GetString(), timeout_in_millis);
  return SUCCESS;
}

Status HixlEngine::TransferAsync(const AscendString &remote_engine, TransferOp operation,
                                 const std::vector<TransferOpDesc> &op_descs, const TransferArgs &optional_args,
                                 TransferReq &req) {
  HIXL_LOGI("[HixlEngine] Asynchronous transmission started, local_engine:%s, remote_engine:%s", local_engine_.c_str(),
            remote_engine.GetString());
  auto with_context = aclrt_context_.GetContextGuard();
  ClientPtr client_ptr;
  bool transfer_use = false;
  const TransferUseGuard release{&transfer_use, &client_ptr};
  HIXL_CHK_STATUS_RET(AutoConnect(remote_engine, GetConnectTimeoutMs(), client_ptr, transfer_use),
                      "[HixlEngine] Failed to auto connect before TransferAsync, local_engine:%s, remote_engine:%s",
                      local_engine_.c_str(), remote_engine.GetString());
  Status trans_status = client_ptr->TransferAsync(op_descs, operation, optional_args, req);
  if (trans_status != SUCCESS) {
    HIXL_LOGE(trans_status, "[HixlEngine] Failed to TransferAsync, local_engine:%s, remote_engine:%s",
              local_engine_.c_str(), remote_engine.GetString());
    HIXL_CHK_STATUS_RET(AutoDisconnect(remote_engine, GetConnectTimeoutMs()),
                        "[HixlEngine] Failed to disconnect on error.");
    return trans_status;
  }
  client_manager_.RegisterTransferReq(req, client_ptr, optional_args.user_data);
  HIXL_LOGI("[HixlEngine] Asynchronous transmission succeeded, local_engine:%s, remote_engine:%s",
            local_engine_.c_str(), remote_engine.GetString());
  return SUCCESS;
}

Status HixlEngine::GetTransferStatus(const TransferReq &req, TransferStatus &status) {
  ClientPtr client = client_manager_.GetClientByReq(req);
  if (client == nullptr) {
    status = TransferStatus::FAILED;
  }
  HIXL_CHK_BOOL_RET_STATUS(client != nullptr, PARAM_INVALID,
                           "[HixlEngine] Request not found, request has been completed or does not exist, req:%p", req);
  Status ret = client->GetTransferStatus(req, status);
  if (ret != SUCCESS) {
    HIXL_LOGE(ret, "[HixlEngine] Failed to get status through client, local_engine:%s, req:%p, status:%d",
              local_engine_.c_str(), req, static_cast<int32_t>(status));
    client_manager_.EraseTransferReq(req);
    HIXL_CHK_STATUS_RET(AutoDisconnect(AscendString(client->GetRemoteEngine().c_str()), GetConnectTimeoutMs()),
                        "[HixlEngine] Failed to disconnect on error.");
    return ret;
  }
  if (status != TransferStatus::WAITING) {
    client_manager_.EraseTransferReq(req);
  }
  return SUCCESS;
}

Status HixlEngine::GetTransferStatus(const GetTransferStatusArgs &args, std::vector<TransferResult> &results) {
  results.clear();
  if (args.max_query_count == 0) {
    return SUCCESS;
  }
  auto reqs = client_manager_.GetOrderedReqs(0);
  results.reserve(reqs.size());
  std::unordered_set<std::string> disconnected_engines;
  for (const auto &it : reqs) {
    TransferReq req = it.req;
    ClientPtr client = it.client;
    if (client == nullptr) {
      client_manager_.EraseTransferReq(req);
      continue;
    }
    const std::string remote_engine = client->GetRemoteEngine();
    if (disconnected_engines.count(remote_engine) != 0U) {
      client_manager_.EraseTransferReq(req);
      results.emplace_back(TransferResult{req, it.user_data, TransferStatus::FAILED});
      if (results.size() >= static_cast<size_t>(args.max_query_count)) {
        break;
      }
      continue;
    }
    TransferStatus status = TransferStatus::FAILED;
    Status ret = client->GetTransferStatus(req, status);
    status = (ret == SUCCESS) ? status : TransferStatus::FAILED;
    if (ret != SUCCESS) {
      HIXL_LOGE(ret, "[HixlEngine] Failed to get status through client, local_engine:%s, req:%p, status:%d",
                local_engine_.c_str(), req, static_cast<int32_t>(status));
      if (disconnected_engines.insert(remote_engine).second) {
        (void)AutoDisconnect(AscendString(remote_engine.c_str()), GetConnectTimeoutMs());
      }
    }
    if (status != TransferStatus::WAITING) {
      client_manager_.EraseTransferReq(req);
    }
    if (args.skip_waiting && status == TransferStatus::WAITING) {
      continue;
    }
    results.emplace_back(TransferResult{req, it.user_data, status});
    if (results.size() >= static_cast<size_t>(args.max_query_count)) {
      break;
    }
  }
  return SUCCESS;
}

void HixlEngine::Finalize() {
  HIXL_EVENT("[HixlEngine] finalize start, local_engine:%s", local_engine_.c_str());
  std::lock_guard<std::shared_mutex> lock(mutex_);
  const bool was_initialized = is_initialized_.exchange(false);
  {
    auto with_context = aclrt_context_.GetContextGuard();
    (void)client_manager_.Finalize();
    server_.Finalize();
    mem_map_.clear();
    remote_listen_addrs_.clear();
  }
  aclrt_context_.DestroyContext();
  if (was_initialized) {
    TlsManager::GetInstance().Finalize();
  }
  HIXL_EVENT("[HixlEngine] finalize success, local_engine:%s", local_engine_.c_str());
}

Status HixlEngine::SendNotify(const AscendString &remote_engine, const NotifyDesc &notify, int32_t timeout_in_millis) {
  HIXL_LOGI("[HixlEngine] SendNotify started, local_engine:%s, remote_engine:%s, timeout:%d ms", local_engine_.c_str(),
            remote_engine.GetString(), timeout_in_millis);
  auto with_context = aclrt_context_.GetContextGuard();
  ClientPtr client_ptr;
  bool transfer_use = false;
  const TransferUseGuard release{&transfer_use, &client_ptr};
  client_ptr = client_manager_.GetClientForUse(remote_engine.GetString(), transfer_use);
  HIXL_CHK_BOOL_RET_STATUS(client_ptr != nullptr, NOT_CONNECTED,
                           "[HixlEngine] Failed to get client, remote_engine:%s is not connected",
                           remote_engine.GetString());
  HIXL_CHK_STATUS_RET(client_ptr->SendNotify(notify, timeout_in_millis),
                      "[HixlEngine] Failed to SendNotify, local_engine:%s, remote_engine:%s", local_engine_.c_str(),
                      remote_engine.GetString());
  HIXL_LOGI("[HixlEngine] SendNotify succeeded, local_engine:%s, remote_engine:%s", local_engine_.c_str(),
            remote_engine.GetString());
  return SUCCESS;
}

Status HixlEngine::GetNotifies(std::vector<NotifyDesc> &notifies) {
  HIXL_LOGI("[HixlEngine] GetNotifies started, local_engine:%s", local_engine_.c_str());
  auto with_context = aclrt_context_.GetContextGuard();
  HIXL_CHK_STATUS_RET(server_.GetNotifies(notifies), "[HixlEngine] Failed to get notifies from server, local_engine:%s",
                      local_engine_.c_str());
  HIXL_LOGI("[HixlEngine] GetNotifies succeeded, local_engine:%s, count:%zu", local_engine_.c_str(), notifies.size());
  return SUCCESS;
}

Status HixlEngine::RegisterCallbackProcessor(int32_t msg_type, CallbackProcessor processor) {
  auto with_context = aclrt_context_.GetContextGuard();
  HIXL_CHK_STATUS_RET(server_.RegisterCallbackProcessor(msg_type, processor),
                      "[HixlEngine] Failed to register msg callback, msg type:%d", msg_type);
  return SUCCESS;
}

Status HixlEngine::CheckInitialized() const {
  HIXL_CHK_BOOL_RET_STATUS(is_initialized_.load(std::memory_order_acquire), FAILED,
                           "[HixlEngine] engine is not initialized, local_engine:%s", local_engine_.c_str());
  return SUCCESS;
}

void HixlEngine::BuildClientConfig(const AscendString &remote_engine, ClientConfig &config, int32_t timeout_in_millis,
                                   bool is_lazy) const {
  config.endpoint_list = endpoint_list_;
  config.local_engine = local_engine_;
  config.remote_engine = remote_engine.GetString();
  config.rdma_tc = rdma_traffic_class_;
  config.rdma_sl = rdma_service_level_;
  config.timeout_ms = static_cast<uint32_t>(timeout_in_millis);
  config.global_config = global_config_;
  config.global_config.tls_config = TlsConfig{};
  config.is_lazy = is_lazy;
  // 拨号地址：named engine 取已登记的 md 侦听地址，未登记或 ip:port 引擎回退引擎名。
  std::optional<std::string> listen_addr;
  {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    const auto it = remote_listen_addrs_.find(remote_engine.GetString());
    if (it != remote_listen_addrs_.cend()) {
      listen_addr = it->second;
    }
  }
  config.server_addr = listen_addr.value_or(remote_engine.GetString());
}

void HixlEngine::CopyMemInfoListLocked(std::vector<MemHandleInfo> &mem_info_list) const {
  for (const auto &pair : mem_map_) {
    mem_info_list.push_back(pair.second);
  }
}

Status HixlEngine::AutoConnect(const AscendString &remote_engine, int32_t timeout_in_millis, ClientPtr &client_ptr,
                               bool &transfer_use) {
  HIXL_CHK_STATUS_RET(CheckInitialized(), "[HixlEngine] Failed to auto connect, engine is not initialized");
  if (!auto_connect_) {
    client_ptr = client_manager_.GetClientForUse(remote_engine.GetString(), transfer_use);
    HIXL_CHK_BOOL_RET_STATUS(client_ptr != nullptr, NOT_CONNECTED,
                             "[HixlEngine] Failed to get client through remote engine, please check connection. "
                             "local_engine:%s, remote_engine:%s",
                             local_engine_.c_str(), remote_engine.GetString());
    return SUCCESS;
  }
  HIXL_CHK_BOOL_RET_SPECIAL_STATUS(!enable_ubmem_ && (strcmp(local_engine_.c_str(), remote_engine.GetString()) == 0),
                                   PARAM_INVALID,
                                   "[HixlEngine] Do not support connection with self, please check remote engine. "
                                   "local_engine:%s, remote_engine:%s",
                                   local_engine_.c_str(), remote_engine.GetString());
  client_ptr = client_manager_.GetClientForUse(remote_engine.GetString(), transfer_use);
  if (client_ptr != nullptr) {
    return SUCCESS;
  }
  HIXL_LOGI("[HixlEngine] Auto connect started, local_engine:%s, remote_engine:%s, timeout:%d ms.",
            local_engine_.c_str(), remote_engine.GetString(), timeout_in_millis);
  ClientConfig config{};
  BuildClientConfig(remote_engine, config, timeout_in_millis, true);
  std::vector<MemHandleInfo> mem_info_list;
  Status ret;
  {
    std::shared_lock<std::shared_mutex> lock(mutex_);
    CopyMemInfoListLocked(mem_info_list);
    ret = client_manager_.GetOrCreateClient(config, mem_info_list, timeout_in_millis, client_ptr, &transfer_use);
  }
  if (ret == ALREADY_CONNECTED) {
    return SUCCESS;
  }
  HIXL_CHK_STATUS_RET(ret, "[HixlEngine] Failed to auto connect, local_engine:%s, remote_engine:%s, timeout:%d ms",
                      local_engine_.c_str(), remote_engine.GetString(), timeout_in_millis);
  return SUCCESS;
}

Status HixlEngine::AutoDisconnect(const AscendString &remote_engine, int32_t timeout_in_millis) {
  if (auto_connect_) {
    if (client_manager_.GetClient(remote_engine.GetString()) == nullptr) {
      return SUCCESS;
    }
    HIXL_CHK_STATUS_RET(Disconnect(remote_engine, timeout_in_millis),
                        "[HixlEngine] Failed to disconnect on error, remote_engine:%s, timeout:%d ms",
                        remote_engine.GetString(), timeout_in_millis);
  }
  return SUCCESS;
}
}  // namespace hixl

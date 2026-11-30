/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "engine/direct_client_handler.h"
#include <algorithm>
#include "common/hixl_checker.h"
#include "common/hixl_log.h"
#include "common/transfer_config.h"
#include "common/hixl_utils.h"
#include "cs/hixl_cs_client.h"
#include "engine/client_handler_config_helper.h"
#include "engine/endpoint_generator/endpoint_generator.h"

namespace hixl {
DirectClientHandler::DirectClientHandler(HixlClientHandle handle, const std::string &local_engine,
                                         const std::string &remote_engine, const HandlerCreateArgs::EndpointPair &pair)
    : handle_(handle), local_engine_(local_engine), remote_engine_(remote_engine), pair_(pair) {}

Status DirectClientHandler::Create(const HandlerCreateArgs &args, std::unique_ptr<DirectClientHandler> &out) {
  const auto &pair = args.matched_pairs[0];
  // HCCS and fabric mem both drive a fixed-size queue whose depth is bounded by
  // kMaxFixedQueueTransferCountPerBatch, so the per-batch descriptor count must stay inside that budget.
  if (pair.local.protocol == kProtocolHccs || pair.type == CommType::COMM_TYPE_UBMEM) {
    HIXL_CHK_BOOL_RET_STATUS(args.MaxTransferCountPerBatch() <= kMaxFixedQueueTransferCountPerBatch, PARAM_INVALID,
                             "max_transfer_count_per_batch=%u exceeds %s range [1, %u]",
                             args.MaxTransferCountPerBatch(), CommTypeToString(pair.type),
                             kMaxFixedQueueTransferCountPerBatch);
  }
  EndpointDesc local_endpoint{};
  EndpointDesc remote_endpoint{};
  HIXL_CHK_STATUS_RET(EndpointGenerator::ConvertToEndpointDesc(pair.local, local_endpoint));
  HIXL_CHK_STATUS_RET(EndpointGenerator::ConvertToEndpointDesc(pair.remote, remote_endpoint));
  HixlClientDesc desc{};
  desc.server_ip = args.server_ip.c_str();
  desc.server_port = args.server_port;
  desc.local_endpoint = &local_endpoint;
  desc.remote_endpoint = &remote_endpoint;
  desc.tc = args.rdma_tc.value_or(kRdmaTrafficClass);
  desc.sl = args.rdma_sl.value_or(kRdmaServiceLevel);
  HixlClientHandle handle = nullptr;
  HixlClientConfig config{};
  const std::string global_resource_config = ClientHandlerConfigHelper::BuildGlobalResourceConfig(args);
  if (!global_resource_config.empty()) {
    config.global_resource_config = global_resource_config.c_str();
  }
  HIXL_CHK_STATUS_RET(HixlCSClientCreate(&desc, &config, &handle), "HixlCSClientCreate failed for type %s",
                      CommTypeToString(pair.type));
  out = MakeUnique<DirectClientHandler>(handle, args.local_engine, args.remote_engine, pair);
  HIXL_CHECK_NOTNULL(out, "DirectClientHandler create failed");
  return SUCCESS;
}

Status DirectClientHandler::Connect(uint32_t timeout_ms) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (is_connected_) {
    HIXL_LOGE(ALREADY_CONNECTED, "DirectClientHandler already connected");
    return ALREADY_CONNECTED;
  }
  Status ret = static_cast<Status>(HixlCSClientConnect(handle_, timeout_ms));
  if (ret == SUCCESS) {
    is_connected_ = true;
  } else {
    HIXL_LOGE(ret, "DirectClientHandler connect failed, ret: %d", ret);
  }
  return ret;
}

Status DirectClientHandler::Disconnect() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!is_connected_) {
    return SUCCESS;
  }
  Status ret = static_cast<Status>(static_cast<hixl::HixlCSClient *>(handle_)->Disconnect());
  is_connected_ = false;
  return ret;
}

Status DirectClientHandler::RegisterMem(const MemHandleInfo &mem_info) {
  if (mem_info.mem.local_only && (pair_.type == CommType::COMM_TYPE_HCCS || pair_.type == CommType::COMM_TYPE_UBMEM)) {
    HIXL_LOGI(
        "[DirectClientHandler] Skip client mem registration for hccs/ubmem local_only=true, "
        "mem_handle:%p, addr:0x%lx",
        mem_info.mem_handle, mem_info.mem.addr);
    return SUCCESS;
  }
  CommMem hccl_mem{};
  hccl_mem.type = (mem_info.type == MemType::MEM_DEVICE) ? COMM_MEM_TYPE_DEVICE : COMM_MEM_TYPE_HOST;
  hccl_mem.addr = reinterpret_cast<void *>(mem_info.mem.addr);
  hccl_mem.size = mem_info.mem.len;

  std::lock_guard<std::mutex> lock(mutex_);
  if (handle_to_mem_handle_.find(mem_info.mem_handle) != handle_to_mem_handle_.end()) {
    return SUCCESS;
  }
  MemHandle mem_handle = nullptr;
  HIXL_CHK_STATUS_RET(HixlCSClientRegMem(handle_, nullptr, &hccl_mem, &mem_handle),
                      "DirectClientHandler register memory failed, addr: 0x%lx", mem_info.mem.addr);
  mem_handles_.push_back(mem_handle);
  handle_to_mem_handle_[mem_info.mem_handle] = mem_handle;
  return SUCCESS;
}

Status DirectClientHandler::DeregisterMem(MemHandle mem_handle) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = handle_to_mem_handle_.find(mem_handle);
  if (it == handle_to_mem_handle_.end()) {
    return SUCCESS;
  }
  MemHandle cs_mem_handle = it->second;
  HIXL_CHK_STATUS_RET(HixlCSClientUnregMem(handle_, cs_mem_handle),
                      "Call api:HixlCSClientUnregMem failed, mem_handle:%p, handle:%p", mem_handle, cs_mem_handle);
  handle_to_mem_handle_.erase(it);
  auto mh_it = std::find(mem_handles_.begin(), mem_handles_.end(), cs_mem_handle);
  if (mh_it != mem_handles_.end()) {
    mem_handles_.erase(mh_it);
  }
  return SUCCESS;
}

Status DirectClientHandler::TransferAsync(const std::vector<TransferOpDesc> &op_descs, TransferOp operation,
                                          TransferReq &req) {
  const uint32_t list_num = static_cast<uint32_t>(op_descs.size());
  std::vector<HixlOneSideOpDesc> hixl_descs(list_num);
  for (size_t i = 0; i < list_num; i++) {
    hixl_descs[i].remote_buf = reinterpret_cast<void *>(op_descs[i].remote_addr);
    hixl_descs[i].local_buf = reinterpret_cast<void *>(op_descs[i].local_addr);
    hixl_descs[i].len = op_descs[i].len;
  }
  CompleteHandle complete_handle = nullptr;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (operation == WRITE) {
      HIXL_CHK_STATUS_RET(HixlCSClientBatchPutAsync(handle_, list_num, hixl_descs.data(), &complete_handle));
    } else {
      HIXL_CHK_STATUS_RET(HixlCSClientBatchGetAsync(handle_, list_num, hixl_descs.data(), &complete_handle));
    }
  }
  req = static_cast<TransferReq>(complete_handle);
  std::lock_guard<std::mutex> ch_lock(complete_handles_mutex_);
  complete_handles_[req] = complete_handle;
  return SUCCESS;
}

Status DirectClientHandler::TransferSync(const std::vector<TransferOpDesc> &op_descs, TransferOp operation,
                                         uint32_t timeout_ms) {
  std::lock_guard<std::mutex> lock(mutex_);
  const uint32_t list_num = static_cast<uint32_t>(op_descs.size());
  std::vector<HixlOneSideOpDesc> hixl_descs(list_num);
  for (size_t i = 0; i < list_num; i++) {
    hixl_descs[i].remote_buf = reinterpret_cast<void *>(op_descs[i].remote_addr);
    hixl_descs[i].local_buf = reinterpret_cast<void *>(op_descs[i].local_addr);
    hixl_descs[i].len = op_descs[i].len;
  }
  if (operation == WRITE) {
    return static_cast<Status>(HixlCSClientBatchPutSync(handle_, list_num, hixl_descs.data(), timeout_ms));
  }
  return static_cast<Status>(HixlCSClientBatchGetSync(handle_, list_num, hixl_descs.data(), timeout_ms));
}

Status DirectClientHandler::GetTransferStatus(const TransferReq &req, TransferStatus &status) {
  std::scoped_lock lock(mutex_, complete_handles_mutex_);
  if (complete_handles_.empty()) {
    HIXL_LOGE(FAILED, "DirectClientHandler GetTransferStatus failed, no transfer tasks in progress, req:%p", req);
    status = TransferStatus::FAILED;
    return FAILED;
  }
  auto it = complete_handles_.find(req);
  if (it == complete_handles_.end()) {
    HIXL_LOGE(PARAM_INVALID, "DirectClientHandler GetTransferStatus failed, invalid req:%p", req);
    status = TransferStatus::FAILED;
    return PARAM_INVALID;
  }
  HixlCompleteStatus cs = HIXL_COMPLETE_STATUS_WAITING;
  Status ret = static_cast<Status>(HixlCSClientQueryCompleteStatus(handle_, it->second, &cs));
  if (ret != SUCCESS) {
    status = TransferStatus::FAILED;
    complete_handles_.erase(req);
    return ret;
  }
  status = ToTransferStatus(cs);
  if (status == TransferStatus::WAITING) {
    HIXL_LOGD("DirectClientHandler GetTransferStatus waiting, req:%p", req);
    return SUCCESS;
  }
  if (status == TransferStatus::COMPLETED) {
    HIXL_LOGI("DirectClientHandler GetTransferStatus completed, req:%p", req);
  } else {
    HIXL_LOGE(FAILED, "DirectClientHandler GetTransferStatus failed, cs=%d, req:%p", static_cast<int32_t>(cs), req);
  }
  complete_handles_.erase(req);
  return SUCCESS;
}

Status DirectClientHandler::Finalize() {
  std::scoped_lock lock(mutex_, complete_handles_mutex_);
  complete_handles_.clear();
  for (auto &mh : mem_handles_) {
    if (mh != nullptr) {
      HixlCSClientUnregMem(handle_, mh);
    }
  }
  mem_handles_.clear();
  handle_to_mem_handle_.clear();
  if (handle_ != nullptr) {
    HixlCSClientDestroy(handle_);
    handle_ = nullptr;
  }
  is_connected_ = false;
  return SUCCESS;
}

void DirectClientHandler::Dump(const char *reason, DumpLogLevel level) const {
  std::scoped_lock lock(mutex_, complete_handles_mutex_);
  if (level == DumpLogLevel::ERROR) {
    HIXL_LOGE(FAILED,
              "[DirectClientHandler] dump, reason:%s, local_engine:%s, remote_engine:%s, handle:%p, "
              "is_connected:%d, mem_handle_count:%zu, complete_handle_count:%zu, comm_type:%s, "
              "local_endpoint:{%s}, remote_endpoint:{%s}",
              reason, local_engine_.c_str(), remote_engine_.c_str(), handle_, static_cast<int32_t>(is_connected_),
              mem_handles_.size(), complete_handles_.size(), CommTypeToString(pair_.type),
              pair_.local.ToString().c_str(), pair_.remote.ToString().c_str());
    return;
  }
  HIXL_EVENT(
      "[DirectClientHandler] dump, reason:%s, local_engine:%s, remote_engine:%s, handle:%p, "
      "is_connected:%d, mem_handle_count:%zu, complete_handle_count:%zu, comm_type:%s, "
      "local_endpoint:{%s}, remote_endpoint:{%s}",
      reason, local_engine_.c_str(), remote_engine_.c_str(), handle_, static_cast<int32_t>(is_connected_),
      mem_handles_.size(), complete_handles_.size(), CommTypeToString(pair_.type), pair_.local.ToString().c_str(),
      pair_.remote.ToString().c_str());
}

}  // namespace hixl

/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "comm_engine.h"
#include "cs/ubmem/ubmem_allocator.h"
#include "common/hixl_checker.h"

namespace hixl {
Status CommEngine::Initialize(const HixlOptions &options) {
  HIXL_CHK_STATUS_RET(options.CheckSupportedOptions(GetSupportedOptionKeys()), "[CommEngine] Unsupported option");
  // connect_config.* are HixlEngine-only
  const auto &grc = options.GlobalResourceCfgRef();
  if (grc.has_value()) {
    HIXL_CHK_BOOL_RET_STATUS(!grc->listen_info.has_value(), PARAM_INVALID,
                             "[CommEngine] connect_config.listen_info is only valid for named engine (HixlEngine).");
    HIXL_CHK_BOOL_RET_STATUS(!grc->connect_timeout_ms.has_value(), PARAM_INVALID,
                             "[CommEngine] connect_config.timeout is only valid for HixlEngine.");
  }
  hixl::TlsConfig tls_config = grc.has_value() ? grc->tls_config : hixl::TlsConfig{};
  const Status ret = adxl_inner_engine_.Initialize(options.RawOptions(), tls_config);
  tls_config.WipeKey();
  return ret;
}

void CommEngine::Finalize() {
  adxl_inner_engine_.Finalize();
}

bool CommEngine::IsInitialized() const {
  return adxl_inner_engine_.IsInitialized();
}

Status CommEngine::RegisterMem(const MemDesc &mem, MemType type, MemHandle &mem_handle) {
  if (type == MemType::MEM_HOST && UbMemAllocator::IsAllocatedByMallocMem(mem.addr)) {
    type = MemType::MEM_DEVICE;
    HIXL_LOGI("[CommEngine] RegisterMem treats adxl::MallocMem address as DEVICE, addr:0x%lx", mem.addr);
  }
  adxl::MemDesc adxl_mem{mem.addr, mem.len};
  adxl::MemType adxl_type = static_cast<adxl::MemType>(type);
  return adxl_inner_engine_.RegisterMem(adxl_mem, adxl_type, mem_handle);
}

Status CommEngine::DeregisterMem(MemHandle mem_handle) {
  return adxl_inner_engine_.DeregisterMem(mem_handle);
}

Status CommEngine::Connect(const AscendString &remote_engine, int32_t timeout_in_millis) {
  return adxl_inner_engine_.Connect(remote_engine, timeout_in_millis);
}

Status CommEngine::Disconnect(const AscendString &remote_engine, int32_t timeout_in_millis) {
  return adxl_inner_engine_.Disconnect(remote_engine, timeout_in_millis);
}

void CommEngine::Disconnect() {
  adxl_inner_engine_.Disconnect();
}

Status CommEngine::TransferSync(const AscendString &remote_engine, TransferOp operation,
                                const std::vector<TransferOpDesc> &op_descs, int32_t timeout_in_millis) {
  HIXL_CHK_BOOL_RET_STATUS(!op_descs.empty(), PARAM_INVALID, "[CommEngine] TransferSync failed, op_descs is empty.");
  adxl::TransferOp adxl_operation = static_cast<adxl::TransferOp>(operation);
  std::vector<adxl::TransferOpDesc> adxl_op_descs;
  for (const auto &op_desc : op_descs) {
    adxl_op_descs.emplace_back(adxl::TransferOpDesc{op_desc.local_addr, op_desc.remote_addr, op_desc.len});
  }
  return adxl_inner_engine_.TransferSync(remote_engine, adxl_operation, adxl_op_descs, timeout_in_millis);
}

Status CommEngine::TransferAsync(const AscendString &remote_engine, TransferOp operation,
                                 const std::vector<TransferOpDesc> &op_descs, const TransferArgs &optional_args,
                                 TransferReq &req) {
  HIXL_CHK_BOOL_RET_STATUS(!op_descs.empty(), PARAM_INVALID, "[CommEngine] TransferAsync failed, op_descs is empty.");
  (void)optional_args;
  adxl::TransferOp adxl_operation = static_cast<adxl::TransferOp>(operation);
  std::vector<adxl::TransferOpDesc> adxl_op_descs;
  for (const auto &op_desc : op_descs) {
    adxl_op_descs.emplace_back(adxl::TransferOpDesc{op_desc.local_addr, op_desc.remote_addr, op_desc.len});
  }
  adxl::TransferArgs adxl_optional_args;
  return adxl_inner_engine_.TransferAsync(remote_engine, adxl_operation, adxl_op_descs, adxl_optional_args, req);
}

Status CommEngine::GetTransferStatus(const TransferReq &req, TransferStatus &status) {
  adxl::TransferStatus adxl_status;
  auto ret = adxl_inner_engine_.GetTransferStatus(req, adxl_status);
  status = static_cast<hixl::TransferStatus>(adxl_status);
  return ret;
}

Status CommEngine::GetTransferStatus(const GetTransferStatusArgs &args, std::vector<TransferResult> &results) {
  (void)args;
  (void)results;
  return UNSUPPORTED;
}

Status CommEngine::SendNotify(const AscendString &remote_engine, const NotifyDesc &notify, int32_t timeout_in_millis) {
  adxl::NotifyDesc adxl_notify{notify.name, notify.notify_msg};
  return adxl_inner_engine_.SendNotify(remote_engine, adxl_notify, timeout_in_millis);
}

Status CommEngine::GetNotifies(std::vector<NotifyDesc> &notifies) {
  std::vector<adxl::NotifyDesc> adxl_notifies;
  auto ret = adxl_inner_engine_.GetNotifies(adxl_notifies);
  for (const auto &adxl_notify : adxl_notifies) {
    notifies.emplace_back(NotifyDesc{adxl_notify.name, adxl_notify.notify_msg});
  }
  return ret;
}

Status CommEngine::RegisterCallbackProcessor(int32_t msg_type, CallbackProcessor processor) {
  return adxl_inner_engine_.RegisterCallbackProcessor(msg_type, processor);
}
}  // namespace hixl

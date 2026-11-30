/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <mutex>
#include "hixl/hixl.h"
#include "common/hixl_checker.h"
#include "common/hixl_utils.h"
#include "common/hixl_version.h"
#include "common/scope_guard.h"
#include "comm_engine.h"
#include "base/err_msg.h"
#include "connect_pool_executor.h"
#include "engine.h"
#include "engine_factory.h"
#include "hixl_options.h"

namespace hixl {
namespace {
Status CheckTransferOpDescs(const std::vector<TransferOpDesc> &op_descs) {
  for (const auto &desc : op_descs) {
    auto local_addr = reinterpret_cast<void *>(desc.local_addr);
    auto remote_addr = reinterpret_cast<void *>(desc.remote_addr);
    HIXL_CHK_BOOL_RET_STATUS(local_addr != nullptr, PARAM_INVALID, "local addr of desc can not be null.");
    HIXL_CHK_BOOL_RET_STATUS(remote_addr != nullptr, PARAM_INVALID, "remote addr of desc can not be null.");
  }
  return SUCCESS;
}
}  // namespace

class Hixl::HixlImpl {
 public:
  explicit HixlImpl(const AscendString &local_engine) : local_engine_(local_engine.GetString()) {}
  ~HixlImpl() = default;

  Status Initialize(const std::map<AscendString, AscendString> &options);

  void Finalize();

  Status RegisterMem(const MemDesc &mem, MemType type, MemHandle &mem_handle);

  Status DeregisterMem(MemHandle mem_handle);

  Status Connect(const AscendString &remote_engine, int32_t timeout_in_millis = 1000);

  Status Disconnect(const AscendString &remote_engine, int32_t timeout_in_millis = 1000);

  Status ConnectAsync(const AscendString &remote_engine, int32_t timeout_in_millis = 1000);

  Status DisconnectAsync(const AscendString &remote_engine, int32_t timeout_in_millis = 1000);

  Status GetAsyncConnectStatus(const AscendString &remote_engine, AsyncConnectStatus &status) const;

  Status GetAsyncConnectStatus(std::map<AscendString, AsyncConnectStatus> &statuses) const;

  Status TransferSync(const AscendString &remote_engine, TransferOp operation,
                      const std::vector<TransferOpDesc> &op_descs, int32_t timeout_in_millis = 1000);

  Status TransferAsync(const AscendString &remote_engine, TransferOp operation,
                       const std::vector<TransferOpDesc> &op_descs, const TransferArgs &optional_args,
                       TransferReq &req);

  Status GetTransferStatus(const TransferReq &req, TransferStatus &status);

  Status GetTransferStatus(const GetTransferStatusArgs &args, std::vector<TransferResult> &results);

  Status SendNotify(const AscendString &remote_engine, const NotifyDesc &notify, uint32_t timeout_in_millis);

  Status GetNotifies(std::vector<NotifyDesc> &notifies);

  Status ExportLocalMD(AscendString &md, const ExportArgs &export_args);

  Status ImportRemoteMD(const AscendString &md, AscendString &remote_engine, const ImportArgs &import_args);

 private:
  std::mutex mutex_;
  std::string local_engine_;
  std::unique_ptr<Engine> engine_ = nullptr;
  ConnectPoolExecutor connect_pool_executor_;
};

Status Hixl::HixlImpl::Initialize(const std::map<AscendString, AscendString> &options) {
  std::lock_guard<std::mutex> lk(mutex_);
  if (engine_ != nullptr) {
    HIXL_CHK_BOOL_RET_SPECIAL_STATUS(engine_->IsInitialized(), SUCCESS, "Already initialized");
  }
  HixlOptions parsed_options;
  HIXL_MAKE_GUARD(wipe_tls_key, ([&parsed_options]() { parsed_options.WipeTlsKey(); }));
  engine_ = hixl::EngineFactory::CreateEngine(local_engine_, options, parsed_options);
  HIXL_CHECK_NOTNULL(engine_, "[HixlEngine] Created engine is null, please check your parameters! local_engine:%s",
                     local_engine_.c_str());
  HIXL_CHK_STATUS_RET(engine_->Initialize(parsed_options), "Failed to initialize Hixl.");
  parsed_options.WipeTlsKey();
  Status ret = connect_pool_executor_.Initialize(parsed_options);
  if (ret != SUCCESS) {
    engine_->Finalize();
    engine_.reset();
    HIXL_LOGE(ret, "Failed to initialize ConnectPoolExecutor.");
    return ret;
  }
  return SUCCESS;
}

void Hixl::HixlImpl::Finalize() {
  if (engine_ == nullptr) {
    HIXL_LOGE(FAILED, "engine is nullptr, check engine init");
    return;
  }
  connect_pool_executor_.Shutdown();
  engine_->Finalize();
  engine_.reset();
}

Status Hixl::HixlImpl::RegisterMem(const MemDesc &mem, MemType type, MemHandle &mem_handle) {
  HIXL_CHK_BOOL_RET_STATUS(engine_ != nullptr, FAILED, "engine is nullptr, check engine init");
  HIXL_CHK_BOOL_RET_STATUS(engine_->IsInitialized(), FAILED, "Hixl is not initialized");
  HIXL_CHK_BOOL_RET_STATUS(reinterpret_cast<void *>(mem.addr) != nullptr, PARAM_INVALID, "mem.addr can not be null");
  HIXL_CHK_STATUS_RET(engine_->RegisterMem(mem, type, mem_handle), "Failed to register mem");
  return SUCCESS;
}

Status Hixl::HixlImpl::DeregisterMem(MemHandle mem_handle) {
  HIXL_CHK_BOOL_RET_STATUS(engine_ != nullptr, FAILED, "engine is nullptr, check engine init");
  HIXL_CHK_BOOL_RET_STATUS(engine_->IsInitialized(), FAILED, "Hixl is not initialized");
  HIXL_CHK_BOOL_RET_STATUS(mem_handle != nullptr, PARAM_INVALID, "mem_handle can not be null");
  HIXL_CHK_STATUS_RET(engine_->DeregisterMem(mem_handle), "Failed to deregister mem");
  return SUCCESS;
}

Status Hixl::HixlImpl::Connect(const AscendString &remote_engine, int32_t timeout_in_millis) {
  HIXL_CHK_BOOL_RET_STATUS(engine_ != nullptr, FAILED, "engine is nullptr, check engine init");
  HIXL_CHK_BOOL_RET_STATUS(engine_->IsInitialized(), FAILED, "Hixl is not initialized");
  const Status ret = engine_->Connect(remote_engine, timeout_in_millis);
  if (ret == ALREADY_CONNECTED) {
    HIXL_LOGW("Connection to remote engine:%s is already established.", remote_engine.GetString());
    return ret;
  }
  HIXL_CHK_STATUS_RET(ret, "Failed to connect");
  return SUCCESS;
}

Status Hixl::HixlImpl::Disconnect(const AscendString &remote_engine, int32_t timeout_in_millis) {
  HIXL_CHK_BOOL_RET_STATUS(engine_ != nullptr, FAILED, "engine is nullptr, check engine init");
  HIXL_CHK_BOOL_RET_STATUS(engine_->IsInitialized(), FAILED, "Hixl is not initialized");
  HIXL_CHK_STATUS_RET(engine_->Disconnect(remote_engine, timeout_in_millis), "Failed to disconnect");
  return SUCCESS;
}

Status Hixl::HixlImpl::ConnectAsync(const AscendString &remote_engine, int32_t timeout_in_millis) {
  HIXL_CHK_BOOL_RET_STATUS(engine_ != nullptr, FAILED, "engine is nullptr, check engine init");
  HIXL_CHK_BOOL_RET_STATUS(engine_->IsInitialized(), FAILED, "Hixl is not initialized");
  auto task = [this, remote_engine, timeout_in_millis]() {
    HIXL_LOGI("starting async connect to %s, timeout:%d ms", remote_engine.GetString(), timeout_in_millis);
    Status ret = engine_->Connect(remote_engine, timeout_in_millis);
    const auto status = (ret == SUCCESS || ret == ALREADY_CONNECTED) ? AsyncConnectStatus::CONNECTED
                                                                     : AsyncConnectStatus::CONNECT_FAILED;
    connect_pool_executor_.SetStatus(remote_engine, status);
    HIXL_LOGI("async connect to %s completed, timeout:%d ms, ret:%d, status:%d", remote_engine.GetString(),
              timeout_in_millis, ret, status);
  };
  return connect_pool_executor_.Submit(task, remote_engine, true);
}

Status Hixl::HixlImpl::DisconnectAsync(const AscendString &remote_engine, int32_t timeout_in_millis) {
  HIXL_CHK_BOOL_RET_STATUS(engine_ != nullptr, FAILED, "engine is nullptr, check engine init");
  HIXL_CHK_BOOL_RET_STATUS(engine_->IsInitialized(), FAILED, "Hixl is not initialized");
  auto task = [this, remote_engine, timeout_in_millis]() {
    HIXL_LOGI("starting async disconnect to %s, timeout:%d ms", remote_engine.GetString(), timeout_in_millis);
    Status ret = engine_->Disconnect(remote_engine, timeout_in_millis);
    connect_pool_executor_.SetStatus(remote_engine, AsyncConnectStatus::NOT_CONNECT);
    HIXL_LOGI("async disconnect to %s completed, timeout:%d ms, ret:%d", remote_engine.GetString(), timeout_in_millis,
              ret);
  };
  return connect_pool_executor_.Submit(task, remote_engine, false);
}

Status Hixl::HixlImpl::GetAsyncConnectStatus(const AscendString &remote_engine, AsyncConnectStatus &status) const {
  HIXL_CHK_STATUS_RET(connect_pool_executor_.GetStatus(remote_engine, status),
                      "Failed to get async connect status, remote_engine:%s", remote_engine.GetString());
  return SUCCESS;
}

Status Hixl::HixlImpl::GetAsyncConnectStatus(std::map<AscendString, AsyncConnectStatus> &statuses) const {
  HIXL_CHK_STATUS_RET(connect_pool_executor_.GetStatus(statuses), "Failed to get async connect status");
  return SUCCESS;
}

Status Hixl::HixlImpl::TransferSync(const AscendString &remote_engine, TransferOp operation,
                                    const std::vector<TransferOpDesc> &op_descs, int32_t timeout_in_millis) {
  HIXL_CHK_BOOL_RET_STATUS(engine_ != nullptr, FAILED, "engine is nullptr, check engine init");
  HIXL_CHK_BOOL_RET_STATUS(engine_->IsInitialized(), FAILED, "Hixl is not initialized");
  HIXL_CHK_STATUS_RET(CheckTransferOpDescs(op_descs), "Failed to check transfer op descs");
  HIXL_CHK_STATUS_RET(engine_->TransferSync(remote_engine, operation, op_descs, timeout_in_millis),
                      "Failed to transfer sync.");
  return SUCCESS;
}

Status Hixl::HixlImpl::TransferAsync(const AscendString &remote_engine, TransferOp operation,
                                     const std::vector<TransferOpDesc> &op_descs, const TransferArgs &optional_args,
                                     TransferReq &req) {
  HIXL_CHK_BOOL_RET_STATUS(engine_ != nullptr, FAILED, "engine is nullptr, check engine init");
  HIXL_CHK_BOOL_RET_STATUS(engine_->IsInitialized(), FAILED, "Hixl is not initialized.");
  HIXL_CHK_STATUS_RET(CheckTransferOpDescs(op_descs), "Failed to check transfer op descs.");
  HIXL_CHK_STATUS_RET(engine_->TransferAsync(remote_engine, operation, op_descs, optional_args, req),
                      "Failed to transfer request async.");
  return SUCCESS;
}

Status Hixl::HixlImpl::GetTransferStatus(const TransferReq &req, TransferStatus &status) {
  HIXL_CHK_BOOL_RET_STATUS(engine_ != nullptr, FAILED, "engine is nullptr, check engine init");
  TransferStatus transfer_status = TransferStatus::WAITING;
  auto ret = engine_->GetTransferStatus(req, transfer_status);
  if (ret != SUCCESS) {
    status = TransferStatus::FAILED;
    HIXL_LOGE(ret, "Failed to get transfer status, req:%p", &req);
    return ret;
  }
  status = transfer_status;
  return SUCCESS;
}

Status Hixl::HixlImpl::GetTransferStatus(const GetTransferStatusArgs &args, std::vector<TransferResult> &results) {
  HIXL_CHK_BOOL_RET_STATUS(engine_ != nullptr, FAILED, "engine is nullptr, check engine init");
  HIXL_CHK_STATUS_RET(engine_->GetTransferStatus(args, results), "Failed to get transfer status");
  return SUCCESS;
}

Status Hixl::HixlImpl::SendNotify(const AscendString &remote_engine, const NotifyDesc &notify,
                                  uint32_t timeout_in_millis) {
  HIXL_CHK_BOOL_RET_STATUS(engine_ != nullptr, FAILED, "engine is nullptr, check engine init");
  HIXL_CHK_BOOL_RET_STATUS(engine_->IsInitialized(), FAILED, "Hixl is not initialized");
  HIXL_CHK_STATUS_RET(engine_->SendNotify(remote_engine, notify, timeout_in_millis),
                      "Failed to send notify to remote engine:%s", remote_engine.GetString());
  return SUCCESS;
}

Status Hixl::HixlImpl::GetNotifies(std::vector<NotifyDesc> &notifies) {
  HIXL_CHK_BOOL_RET_STATUS(engine_ != nullptr, FAILED, "engine is nullptr, check engine init");
  HIXL_CHK_BOOL_RET_STATUS(engine_->IsInitialized(), FAILED, "Hixl is not initialized");
  HIXL_CHK_STATUS_RET(engine_->GetNotifies(notifies), "Failed to get notifies");
  return SUCCESS;
}

Status Hixl::HixlImpl::ExportLocalMD(AscendString &md, const ExportArgs &export_args) {
  (void)export_args;
  HIXL_CHK_BOOL_RET_STATUS(engine_ != nullptr, FAILED, "engine is nullptr, check engine init");
  HIXL_CHK_BOOL_RET_STATUS(engine_->IsInitialized(), FAILED, "Hixl is not initialized");
  std::string md_str;
  HIXL_CHK_STATUS_RET(engine_->ExportLocalMD(md_str), "Failed to export local MD");
  md = AscendString(md_str.c_str());
  return SUCCESS;
}

Status Hixl::HixlImpl::ImportRemoteMD(const AscendString &md, AscendString &remote_engine,
                                      const ImportArgs &import_args) {
  (void)import_args;
  HIXL_CHK_BOOL_RET_STATUS(engine_ != nullptr, FAILED, "engine is nullptr, check engine init");
  HIXL_CHK_BOOL_RET_STATUS(engine_->IsInitialized(), FAILED, "Hixl is not initialized");
  HIXL_CHK_BOOL_RET_STATUS(md.GetString() != nullptr, PARAM_INVALID, "md is empty, check input.");
  std::string remote_str;
  HIXL_CHK_STATUS_RET(engine_->ImportRemoteMD(md.GetString(), remote_str), "Failed to import remote MD");
  remote_engine = AscendString(remote_str.c_str());
  return SUCCESS;
}

Hixl::Hixl() {}

Hixl::~Hixl() {
  Finalize();
}

Status Hixl::Initialize(const AscendString &local_engine, const std::map<AscendString, AscendString> &options) {
  HIXL_EVENT("Hixl initialize start, commit_id:%s", HIXL_VER_STRING);
  if (impl_ != nullptr) {
    HIXL_LOGW("Hixl is already initialized, ignore repeated Initialize call, local_engine:%s",
              local_engine.GetString());
    return SUCCESS;
  }
  auto impl = llm::MakeUnique<HixlImpl>(local_engine);
  HIXL_CHK_BOOL_RET_STATUS(impl != nullptr, FAILED, "impl is nullptr, check Hixl construct");
  HIXL_CHK_STATUS_RET(impl->Initialize(options), "Failed to initialize Hixl");
  impl_ = std::move(impl);
  HIXL_LOGI("Hixl initialized successfully");
  return SUCCESS;
}

void Hixl::Finalize() {
  HIXL_LOGI("Hixl finalize start");
  if (impl_ != nullptr) {
    impl_->Finalize();
    impl_.reset();
  }
  HIXL_LOGI("Hixl finalized successfully");
}

Status Hixl::RegisterMem(const MemDesc &mem, MemType type, MemHandle &mem_handle) {
  HIXL_LOGI("RegisterMem start, type:%d, addr:%p, size:%zu bytes", static_cast<int32_t>(type),
            reinterpret_cast<void *>(mem.addr), mem.len);
  HIXL_CHK_BOOL_RET_STATUS(impl_ != nullptr, FAILED, "impl is nullptr, check Hixl init");
  HIXL_CHK_STATUS_RET(impl_->RegisterMem(mem, type, mem_handle),
                      "Failed to register mem, "
                      "type:%d, addr:%p, size:%zu",
                      static_cast<int32_t>(type), reinterpret_cast<void *>(mem.addr), mem.len);
  HIXL_LOGI("RegisterMem success, type:%d, addr:%p, size:%zu bytes, handle:%p", static_cast<int32_t>(type),
            reinterpret_cast<void *>(mem.addr), mem.len, mem_handle);
  return SUCCESS;
}

Status Hixl::DeregisterMem(MemHandle mem_handle) {
  HIXL_LOGI("DeregisterMem start, mem_handle:%p", mem_handle);
  HIXL_CHK_BOOL_RET_STATUS(impl_ != nullptr, FAILED, "impl is nullptr, check Hixl init");
  HIXL_CHK_STATUS_RET(impl_->DeregisterMem(mem_handle), "Failed to deregister mem, mem_handle:%p", mem_handle);
  HIXL_LOGI("DeregisterMem success, mem_handle:%p", mem_handle);
  return SUCCESS;
}

Status Hixl::Connect(const AscendString &remote_engine, int32_t timeout_in_millis) {
  HIXL_LOGI("Connect start, remote engine:%s, timeout:%d ms", remote_engine.GetString(), timeout_in_millis);
  HIXL_CHK_BOOL_RET_STATUS(impl_ != nullptr, FAILED, "impl is nullptr, check Hixl init");
  HIXL_CHK_BOOL_RET_STATUS(timeout_in_millis > 0, PARAM_INVALID, "timeout_in_millis:%d must > 0", timeout_in_millis);
  const Status ret = impl_->Connect(remote_engine, timeout_in_millis);
  if (ret == ALREADY_CONNECTED) {
    return ret;
  }
  HIXL_CHK_STATUS_RET(ret, "Failed to connect, remote engine:%s, timeout:%d ms", remote_engine.GetString(),
                      timeout_in_millis);
  HIXL_LOGI("Connect success, remote engine:%s, timeout:%d ms", remote_engine.GetString(), timeout_in_millis);
  return SUCCESS;
}

Status Hixl::Disconnect(const AscendString &remote_engine, int32_t timeout_in_millis) {
  HIXL_LOGI("Disconnect start, remote engine:%s, timeout:%d ms", remote_engine.GetString(), timeout_in_millis);
  HIXL_CHK_BOOL_RET_STATUS(impl_ != nullptr, FAILED, "impl is nullptr, check Hixl init");
  HIXL_CHK_BOOL_RET_STATUS(timeout_in_millis > 0, PARAM_INVALID, "timeout_in_millis:%d must > 0", timeout_in_millis);
  HIXL_CHK_STATUS_RET(impl_->Disconnect(remote_engine, timeout_in_millis),
                      "Failed to disconnect, remote engine:%s, timeout:%d ms", remote_engine.GetString(),
                      timeout_in_millis);
  HIXL_LOGI("Disconnect success, remote engine:%s, timeout:%d ms", remote_engine.GetString(), timeout_in_millis);
  return SUCCESS;
}

Status Hixl::ConnectAsync(const AscendString &remote_engine, int32_t timeout_in_millis) {
  HIXL_LOGI("ConnectAsync start, remote engine:%s, timeout:%d ms", remote_engine.GetString(), timeout_in_millis);
  HIXL_CHK_BOOL_RET_STATUS(impl_ != nullptr, FAILED, "impl is nullptr, check Hixl init");
  HIXL_CHK_BOOL_RET_STATUS(timeout_in_millis > 0, PARAM_INVALID, "timeout_in_millis:%d must > 0", timeout_in_millis);
  const auto ret = impl_->ConnectAsync(remote_engine, timeout_in_millis);
  if (ret == RESOURCE_EXHAUSTED) {
    HIXL_LOGW("Failed to connect async, remote engine:%s, timeout:%d ms", remote_engine.GetString(), timeout_in_millis);
    return RESOURCE_EXHAUSTED;
  }
  HIXL_CHK_STATUS_RET(ret, "ConnectAsync failed, remote engine:%s, timeout:%d ms", remote_engine.GetString(),
                      timeout_in_millis);
  HIXL_LOGI("ConnectAsync success, remote engine:%s, timeout:%d ms", remote_engine.GetString(), timeout_in_millis);
  return SUCCESS;
}

Status Hixl::DisconnectAsync(const AscendString &remote_engine, int32_t timeout_in_millis) {
  HIXL_LOGI("DisconnectAsync start, remote engine:%s, timeout:%d ms", remote_engine.GetString(), timeout_in_millis);
  HIXL_CHK_BOOL_RET_STATUS(impl_ != nullptr, FAILED, "impl is nullptr, check Hixl init");
  HIXL_CHK_BOOL_RET_STATUS(timeout_in_millis > 0, PARAM_INVALID, "timeout_in_millis:%d must > 0", timeout_in_millis);
  const auto ret = impl_->DisconnectAsync(remote_engine, timeout_in_millis);
  if (ret == RESOURCE_EXHAUSTED) {
    HIXL_LOGW("Failed to disconnect async, remote engine:%s, timeout:%d ms", remote_engine.GetString(),
              timeout_in_millis);
    return RESOURCE_EXHAUSTED;
  }
  HIXL_CHK_STATUS_RET(ret, "DisconnectAsync failed, remote engine:%s, timeout:%d ms", remote_engine.GetString(),
                      timeout_in_millis);
  HIXL_LOGI("DisconnectAsync success, remote engine:%s, timeout:%d ms", remote_engine.GetString(), timeout_in_millis);
  return SUCCESS;
}

Status Hixl::GetAsyncConnectStatus(const AscendString &remote_engine, AsyncConnectStatus &status) {
  HIXL_LOGI("GetConnectAsyncStatus start, remote engine:%s", remote_engine.GetString());
  HIXL_CHK_BOOL_RET_STATUS(impl_ != nullptr, FAILED, "impl is nullptr, check Hixl init");
  HIXL_CHK_STATUS_RET(impl_->GetAsyncConnectStatus(remote_engine, status),
                      "Failed to get async connect status, remote engine:%s", remote_engine.GetString());
  HIXL_LOGI("GetConnectAsyncStatus success, remote engine:%s status:%d", remote_engine.GetString(), status);
  return SUCCESS;
}

Status Hixl::GetAsyncConnectStatus(std::map<AscendString, AsyncConnectStatus> &statuses) {
  HIXL_LOGI("GetConnectAsyncStatus start");
  HIXL_CHK_BOOL_RET_STATUS(impl_ != nullptr, FAILED, "impl is nullptr, check Hixl init");
  HIXL_CHK_STATUS_RET(impl_->GetAsyncConnectStatus(statuses), "Failed to get async connect status");
  HIXL_LOGI("GetConnectAsyncStatus success, statuses.size:%zu", statuses.size());
  return SUCCESS;
}

Status Hixl::TransferSync(const AscendString &remote_engine, TransferOp operation,
                          const std::vector<TransferOpDesc> &op_descs, int32_t timeout_in_millis) {
  HIXL_LOGI("TransferSync start, remote_engine:%s, operation:%s, op_descs size:%zu, timeout:%d ms",
            remote_engine.GetString(), TransferOpToString(operation).c_str(), op_descs.size(), timeout_in_millis);
  HIXL_CHK_BOOL_RET_STATUS(impl_ != nullptr, FAILED, "impl is nullptr, check Hixl init");
  HIXL_CHK_BOOL_RET_STATUS(timeout_in_millis > 0, PARAM_INVALID, "timeout_in_millis:%d must > 0", timeout_in_millis);
  HIXL_CHK_STATUS_RET(impl_->TransferSync(remote_engine, operation, op_descs, timeout_in_millis),
                      "Failed to TransferSync, remote_engine:%s, operation:%s, op_descs size:%zu, timeout:%d ms",
                      remote_engine.GetString(), TransferOpToString(operation).c_str(), op_descs.size(),
                      timeout_in_millis);
  HIXL_LOGI("TransferSync success, remote_engine:%s, operation:%s, op_descs size:%zu, timeout:%d ms",
            remote_engine.GetString(), TransferOpToString(operation).c_str(), op_descs.size(), timeout_in_millis);
  return SUCCESS;
}

Status Hixl::TransferAsync(const AscendString &remote_engine, TransferOp operation,
                           const std::vector<TransferOpDesc> &op_descs, const TransferArgs &optional_args,
                           TransferReq &req) {
  HIXL_CHK_BOOL_RET_STATUS(impl_ != nullptr, FAILED, "HixlImpl is nullptr, check Hixl init.");
  HIXL_CHK_STATUS_RET(impl_->TransferAsync(remote_engine, operation, op_descs, optional_args, req),
                      "Failed to transfer async, remote_engine:%s, operation:%s, op_descs size:%zu.",
                      remote_engine.GetString(), TransferOpToString(operation).c_str(), op_descs.size());
  HIXL_LOGI("Transfer async success, remote_engine:%s, operation:%s, op_descs size:%zu.", remote_engine.GetString(),
            TransferOpToString(operation).c_str(), op_descs.size());
  return SUCCESS;
}

Status Hixl::GetTransferStatus(const TransferReq &req, TransferStatus &status) {
  HIXL_CHK_BOOL_RET_STATUS(impl_ != nullptr, FAILED, "Impl is nullptr, check Hixl init.");
  HIXL_CHK_BOOL_RET_STATUS(req != nullptr, FAILED, "Req is nullptr, check req.");
  HIXL_CHK_STATUS_RET(impl_->GetTransferStatus(req, status), "Failed to get transfer status, req:%p.", req);
  return SUCCESS;
}

Status Hixl::GetTransferStatus(const GetTransferStatusArgs &args, std::vector<TransferResult> &results) {
  HIXL_CHK_BOOL_RET_STATUS(impl_ != nullptr, FAILED, "Impl is nullptr, check Hixl init.");
  HIXL_CHK_STATUS_RET(impl_->GetTransferStatus(args, results), "Failed to get transfer status");
  return SUCCESS;
}

Status Hixl::SendNotify(const AscendString &remote_engine, const NotifyDesc &notify, int32_t timeout_in_millis) {
  HIXL_LOGI("SendNotify start, remote engine:%s, notify name:%s", remote_engine.GetString(), notify.name.GetString());
  HIXL_CHK_BOOL_RET_STATUS(impl_ != nullptr, FAILED, "impl is nullptr, check Hixl init");
  constexpr uint32_t kMaxNotifyLength = 1024U;
  HIXL_CHK_BOOL_RET_STATUS(notify.name.GetLength() <= kMaxNotifyLength, PARAM_INVALID,
                           "notify.name length exceeds max limit: %u, current: %zu", kMaxNotifyLength,
                           notify.name.GetLength());
  HIXL_CHK_BOOL_RET_STATUS(timeout_in_millis > 0, PARAM_INVALID, "timeout_in_millis:%d must > 0", timeout_in_millis);
  HIXL_CHK_BOOL_RET_STATUS(notify.notify_msg.GetLength() <= kMaxNotifyLength, PARAM_INVALID,
                           "notify.notify_msg length exceeds max limit: %u, current: %zu", kMaxNotifyLength,
                           notify.notify_msg.GetLength());
  HIXL_CHK_STATUS_RET(impl_->SendNotify(remote_engine, notify, timeout_in_millis),
                      "Failed to send notify, remote engine:%s, notify name:%s", remote_engine.GetString(),
                      notify.name.GetString());
  HIXL_LOGI("SendNotify success, remote engine:%s, notify name:%s", remote_engine.GetString(), notify.name.GetString());
  return SUCCESS;
}

Status Hixl::GetNotifies(std::vector<NotifyDesc> &notifies) {
  HIXL_LOGI("GetNotifies start");
  HIXL_CHK_BOOL_RET_STATUS(impl_ != nullptr, FAILED, "impl is nullptr, check Hixl init");
  HIXL_CHK_STATUS_RET(impl_->GetNotifies(notifies), "Failed to get notifies");
  HIXL_LOGI("GetNotifies success, got %zu notifies", notifies.size());
  return SUCCESS;
}

Status Hixl::GetCapability(FeatureType feature_type, int32_t &value) {
  if (static_cast<int32_t>(feature_type) < 0) {
    return PARAM_INVALID;
  }
  switch (feature_type) {
    case AUTO_CONNECT:
    case CLIENT_SERVER_COMM:
      value = FEATURE_SUPPORTED;
      return SUCCESS;
    default:
      value = FEATURE_NOT_SUPPORTED;
      return SUCCESS;
  }
}

Status Hixl::ExportLocalMD(AscendString &md, const ExportArgs &export_args) {
  HIXL_LOGI("ExportLocalMD start");
  HIXL_CHK_BOOL_RET_STATUS(impl_ != nullptr, FAILED, "impl is nullptr, check Hixl init");
  HIXL_CHK_STATUS_RET(impl_->ExportLocalMD(md, export_args), "Failed to export local MD");
  HIXL_LOGI("ExportLocalMD success");
  return SUCCESS;
}

Status Hixl::ImportRemoteMD(const AscendString &md, AscendString &remote_engine, const ImportArgs &import_args) {
  HIXL_LOGI("ImportRemoteMD start");
  HIXL_CHK_BOOL_RET_STATUS(impl_ != nullptr, FAILED, "impl is nullptr, check Hixl init");
  HIXL_CHK_STATUS_RET(impl_->ImportRemoteMD(md, remote_engine, import_args), "Failed to import remote MD");
  HIXL_LOGI("ImportRemoteMD success, remote engine:%s", remote_engine.GetString());
  return SUCCESS;
}
}  // namespace hixl

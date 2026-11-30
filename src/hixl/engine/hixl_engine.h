/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef HIXL_SRC_HIXL_ENGINE_HIXL_ENGINE_H_
#define HIXL_SRC_HIXL_ENGINE_HIXL_ENGINE_H_

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <vector>
#include "acl/acl.h"
#include "engine.h"
#include "hixl_options.h"
#include "client_manager.h"
#include "hixl_server.h"
#include "hixl/hixl_types.h"
#include "engine/engine_md.h"
#include "common/hixl_inner_types.h"
#include "common/optional_aclrt_context.h"

namespace hixl {
class HixlEngine : public hixl::Engine {
 public:
  /**
   * @brief HixlEngine 构造函数
   * @param [in] local_engine HixlEngine的唯一标识，如果是ipv4格式为host_ip:host_port或host_ip,
   * 如果是ipv6格式为[host_ip]:host_port或[host_ip],
   * 当设置host_port且host_port > 0时代表当前HixlEngine作为server端，需要对配置端口进行监听
   */
  explicit HixlEngine(const AscendString &local_engine) : Engine(local_engine), is_initialized_(false) {}

  /**
   * @brief 判断HixlEngine是否初始化
   * @return 已初始化返回true，未初始化返回false
   */
  bool IsInitialized() const override;

  /**
   * @brief 析构函数
   */
  ~HixlEngine() override = default;

  /**
   * @brief 初始化HixlEngine, 在调用其他接口前需要先调用该接口
   * @param [in] options 初始化所需的选项
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status Initialize(const HixlOptions &options) override;

  /**
   * @brief 注册内存
   * @param [in] mem 需要注册的内存的描述信息
   * @param [in] type 需要注册的内存的类型
   * @param [out] mem_handle 注册成功返回的内存handle, 可用于内存解注册
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status RegisterMem(const MemDesc &mem, MemType type, MemHandle &mem_handle) override;

  /**
   * @brief 解注册内存
   * @param [in] mem_handle 注册内存返回的内存handle
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status DeregisterMem(MemHandle mem_handle) override;

  /**
   * @brief 与远端HixlEngine进行建链
   * @param [in] remote_engine 远端HixlEngine的唯一标识，
   * 格式需与远端HixlEngine初始化时设置的local_engine一致，
   * ipv4格式为host_ip:host_port或host_ip，ipv6格式为[host_ip]:host_port或[host_ip]
   * @param [in] timeout_in_millis 建链的超时时间，单位ms
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status Connect(const AscendString &remote_engine, int32_t timeout_in_millis) override;

  /**
   * @brief 与远端HixlEngine进行断链
   * @param [in] remote_engine 远端HixlEngine的唯一标识，
   * 格式需与远端HixlEngine初始化时设置的local_engine一致，
   * ipv4格式为host_ip:host_port或host_ip，ipv6格式为[host_ip]:host_port或[host_ip]
   * @param [in] timeout_in_millis 断链的超时时间，单位ms
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status Disconnect(const AscendString &remote_engine, int32_t timeout_in_millis) override;

  /**
   * @brief 与所有连接的client进行断链
   */
  void Disconnect() override;

  /**
   * @brief 与远端Hixl进行内存传输
   * @param [in] remote_engine 远端HixlEngine的唯一标识，
   * 格式需与远端HixlEngine初始化时设置的local_engine一致，
   * ipv4格式为host_ip:host_port或host_ip，ipv6格式为[host_ip]:host_port或[host_ip]
   * @param [in] operation 将远端内存读到本地或者将本地内存写到远端
   * @param [in] op_descs 批量操作的本地以及远端地址
   * @param [in] timeout_in_millis 传输的超时时间，单位ms
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status TransferSync(const AscendString &remote_engine, TransferOp operation,
                      const std::vector<TransferOpDesc> &op_descs, int32_t timeout_in_millis) override;

  /**
   * @brief 批量异步传输，下发传输请求
   * @param [in] remote_engine 远端HixlEngine的唯一标识，
   * 格式需与远端HixlEngine初始化时设置的local_engine一致，
   * ipv4格式为host_ip:host_port或host_ip，ipv6格式为[host_ip]:host_port或[host_ip]
   * @param [in] operation 将远端内存读到本地或者将本地内存写到远端
   * @param [in] op_descs 批量操作的本地以及远端地址
   * @param [in] optional_args 可选参数。user_data 会随请求登记并在批量 GetTransferStatus 的
   * TransferResult.user_data 中原样返回。
   * @param [out] req 请求的handle，用于查询请求状态
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status TransferAsync(const AscendString &remote_engine, TransferOp operation,
                       const std::vector<TransferOpDesc> &op_descs, const TransferArgs &optional_args,
                       TransferReq &req) override;

  /**
   * @brief 获取请求状态
   * @param [in] req 请求handle，由TransferAsync API调用产生
   * @param [out] status 传输状态
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status GetTransferStatus(const TransferReq &req, TransferStatus &status) override;

  /**
   * @brief 获取全部请求状态
   * @param [out] statuses 传输状态
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status GetTransferStatus(const GetTransferStatusArgs &args, std::vector<TransferResult> &results) override;

  /**
   * @brief Client向Server发送Notify信息
   * @param [in] remote_engine 远端HixlEngine的唯一标识，
   * 格式需与远端HixlEngine初始化时设置的local_engine一致，
   * ipv4格式为host_ip:host_port或host_ip，ipv6格式为[host_ip]:host_port或[host_ip]
   * @param [in] notify 要发送的Notify内容
   * @param [in] timeout_in_millis 发送超时时间，单位ms
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status SendNotify(const AscendString &remote_engine, const NotifyDesc &notify,
                    int32_t timeout_in_millis = 1000) override;

  /**
   * @brief 获取当前HixlEngine内所有HixlServer收到的Notify信息，并清空已收到信息
   * @param [in] notifies 存放notify信息的vector
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status GetNotifies(std::vector<NotifyDesc> &notifies) override;

  Status RegisterCallbackProcessor(int32_t msg_type, CallbackProcessor processor) override;

  /**
   * @brief Hixl资源清理函数
   */
  void Finalize() override;

  Status ExportLocalMD(std::string &md) override;

  Status ImportRemoteMD(const std::string &md, std::string &remote_engine) override;

 private:
  static constexpr int32_t kDefaultConnectTimeoutMs = 3000;

  int32_t GetConnectTimeoutMs(int32_t default_ms = kDefaultConnectTimeoutMs) const {
    return global_config_.connect_timeout_ms.value_or(default_ms);
  }
  Status InitServer();
  Status CheckInitialized() const;
  Status AutoDisconnect(const AscendString &remote_engine, int32_t timeout_in_millis);
  void BuildClientConfig(const AscendString &remote_engine, ClientConfig &config, int32_t timeout_in_millis,
                         bool is_lazy) const;
  void CopyMemInfoListLocked(std::vector<MemHandleInfo> &mem_info_list) const;
  // 已有链路是否占用由 ClientManager 按 max_channel 决定。
  Status AutoConnect(const AscendString &remote_engine, int32_t timeout_in_millis, ClientPtr &client_ptr,
                     bool &transfer_use);
  mutable std::shared_mutex mutex_;

  std::atomic<bool> is_initialized_;
  ClientManager client_manager_;
  HixlServer server_;
  bool listen_enabled_ = false;  // named engine, or ip:port engine with port > 0
  std::string listen_ip_;
  int32_t actual_port_ = -1;  // -1 before Initialize, 0 when the engine does not listen
  std::map<void *, MemHandleInfo> mem_map_;
  // 远端引擎名 → 已成功导入的侦听地址；按名建链时解析拨号地址，Finalize 清空。
  std::map<std::string, std::string> remote_listen_addrs_;
  std::vector<EndpointConfig> endpoint_list_;

  std::optional<uint8_t> rdma_traffic_class_;
  std::optional<uint8_t> rdma_service_level_;
  std::atomic<bool> auto_connect_{false};
  GlobalResourceConfig global_config_;
  OptionalAclrtContext aclrt_context_;
  bool enable_ubmem_{false};
};
}  // namespace hixl

#endif  // HIXL_SRC_HIXL_ENGINE_HIXL_ENGINE_H_

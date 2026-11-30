/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CANN_HIXL_SRC_HIXL_ENGINE_HIXL_SERVER_H
#define CANN_HIXL_SRC_HIXL_ENGINE_HIXL_SERVER_H

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>
#include "hixl/hixl_types.h"
#include "common/hixl_inner_types.h"
#include "engine.h"
#include "hixl_options.h"

namespace hixl {

class HixlServer {
 public:
  HixlServer() = default;
  ~HixlServer() = default;
  /**
   * @brief 初始化HixlServer
   * @param [in] ip 服务端ip
   * @param [in] port 服务端监听的端口，0表示自动分配（需 listen=true）
   * @param [in] data_endpoint_config_list 服务端支持的传输协议
   * @param [in] global_config 服务端 global_resource_config
   * @param [in] listen 是否监听；named engine 传 true，ip:port 引擎传 port>0 时同样监听
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status Initialize(const std::string &ip, int32_t port, const std::vector<EndpointConfig> &data_endpoint_config_list,
                    const GlobalResourceConfig &global_config = {}, bool listen = false);

  /**
   * @brief 回读实际监听端口：Listen 前返回 0；端口自动分配时返回内核分配值
   * @param [out] port 实际监听端口
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status GetListenPort(uint32_t &port) const;

  /**
   * @brief 注册内存
   * @param [in] mem 需要注册的内存的描述信息
   * @param [in] type 需要注册的内存的类型
   * @param [out] mem_handle 注册成功返回的内存handle, 可用于内存解注册
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status RegisterMem(const MemDesc &mem, MemType type, MemHandle &mem_handle);

  /**
   * @brief 解注册内存
   * @param [in] mem_handle 注册内存返回的内存handle
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status DeregisterMem(MemHandle mem_handle);

  /**
   * @brief 销毁server
   */
  Status Finalize();

  /**
   * @brief 获取接收到的通知消息列表
   * @param [out] notifies 接收到的通知消息列表
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status GetNotifies(std::vector<NotifyDesc> &notifies);

  /**
   * @brief 注册回调处理函数
   * @param [in] msg_type 消息类型
   * @param [in] processor 回调处理函数
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status RegisterCallbackProcessor(int32_t msg_type, CallbackProcessor processor) const;

  /**
   * @brief 获取已注册内存信息列表，用于通过控制面Socket交换给对端
   * @return 已注册内存信息列表
   */
  std::vector<MemInfo> GetRegisteredMemInfo() const;

 private:
  Status RegisterNotifyHandlers();
  Status ProcessNotifyMsg(const CtrlMsgPluginPtr &connection, const char *msg, uint64_t msg_len);
  Status RegisterProcessors();

  void *server_handle_ = nullptr;
  std::vector<EndpointConfig> data_endpoint_config_list_;
  mutable std::mutex mtx_;
  std::map<MemHandle, AddrInfo> handle_to_addr_;
  std::vector<NotifyDesc> notify_messages_;
  std::mutex notify_mutex_;
  uint64_t notify_enqueue_seq_{0U};
};
}  // namespace hixl
#endif  // #ifndef CANN_HIXL_SRC_HIXL_ENGINE_HIXL_SERVER_H

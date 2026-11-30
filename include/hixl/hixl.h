/**
 * Copyright (c) 2025 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CANN_HIXL_INCLUDE_HIXL_HIXL_H_
#define CANN_HIXL_INCLUDE_HIXL_HIXL_H_

#include <memory>
#include <map>
#include <vector>
#include "hixl_types.h"

#ifdef FUNC_VISIBILITY
#define ASCEND_FUNC_VISIBILITY __attribute__((visibility("default")))
#else
#define ASCEND_FUNC_VISIBILITY
#endif

namespace hixl {
class ASCEND_FUNC_VISIBILITY Hixl {
 public:
  /**
   * @brief 构造函数
   */
  Hixl();

  /**
   * @brief 析构函数
   */
  ~Hixl();

  /**
   * @brief 初始化Hixl, 在调用其他接口前需要先调用该接口
   * @param [in] local_engine Hixl的唯一标识，如果是ipv4格式为host_ip:host_port或host_ip,
   * 如果是ipv6格式为[host_ip]:host_port或[host_ip],
   * 当设置host_port且host_port > 0时代表当前Hixl作为server端，需要对配置端口进行监听
   * @param [in] options 初始化所需的选项
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status Initialize(const AscendString &local_engine, const std::map<AscendString, AscendString> &options);

  /**
   * @brief Hixl资源清理函数
   */
  void Finalize();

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
   * @brief 与远端Hixl进行建链
   * @param [in] remote_engine 远端Hixl的唯一标识，格式需与远端Hixl初始化时设置的local_engine一致，
   * ipv4格式为host_ip:host_port或host_ip，ipv6格式为[host_ip]:host_port或[host_ip]
   * @param [in] timeout_in_millis 建链的超时时间，单位ms
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status Connect(const AscendString &remote_engine, int32_t timeout_in_millis = 1000);

  /**
   * @brief 与远端Hixl进行断链
   * @param [in] remote_engine 远端Hixl的唯一标识，格式需与远端Hixl初始化时设置的local_engine一致，
   * ipv4格式为host_ip:host_port或host_ip，ipv6格式为[host_ip]:host_port或[host_ip]
   * @param [in] timeout_in_millis 断链的超时时间，单位ms
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status Disconnect(const AscendString &remote_engine, int32_t timeout_in_millis = 1000);

  /**
   * @brief 与远端Hixl进行异步建链
   * @param [in] remote_engine 远端Hixl的唯一标识，格式需与远端Hixl初始化时设置的local_engine一致，
   * ipv4格式为host_ip:host_port或host_ip，ipv6格式为[host_ip]:host_port或[host_ip]
   * @param [in] timeout_in_millis 建链的超时时间，单位ms
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status ConnectAsync(const AscendString &remote_engine, int32_t timeout_in_millis = 1000);

  /**
   * @brief 与远端Hixl进行异步断链
   * @param [in] remote_engine 远端Hixl的唯一标识，格式需与远端Hixl初始化时设置的local_engine一致，
   * ipv4格式为host_ip:host_port或host_ip，ipv6格式为[host_ip]:host_port或[host_ip]
   * @param [in] timeout_in_millis 断链的超时时间，单位ms
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status DisconnectAsync(const AscendString &remote_engine, int32_t timeout_in_millis = 1000);

  /**
   * @brief 获取与远端Hixl进行异步建链/断链的状态
   * @param [in] remote_engine 远端Hixl的唯一标识，格式需与远端Hixl初始化时设置的local_engine一致，
   * ipv4格式为host_ip:host_port或host_ip，ipv6格式为[host_ip]:host_port或[host_ip]
   * @param [out] status 建链状态
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status GetAsyncConnectStatus(const AscendString &remote_engine, AsyncConnectStatus &status);

  /**
   * @brief 获取与远端Hixl进行异步建链/断链的全部状态
   * @param [out] statuses 建链状态表
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status GetAsyncConnectStatus(std::map<AscendString, AsyncConnectStatus> &statuses);

  /**
   * @brief 与远端Hixl进行内存传输
   * @param [in] remote_engine 远端Hixl的唯一标识，格式需与远端Hixl初始化时设置的local_engine一致，
   * ipv4格式为host_ip:host_port或host_ip，ipv6格式为[host_ip]:host_port或[host_ip]
   * @param [in] operation 将远端内存读到本地或者将本地内存写到远端
   * @param [in] op_descs 批量操作的本地以及远端地址
   * @param [in] timeout_in_millis 传输的超时时间，单位ms
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status TransferSync(const AscendString &remote_engine, TransferOp operation,
                      const std::vector<TransferOpDesc> &op_descs, int32_t timeout_in_millis = 1000);

  /**
   * @brief 批量异步传输，下发传输请求
   * @param [in] remote_engine 远端Hixl的唯一标识，格式需与远端Hixl初始化时设置的local_engine一致，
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
                       TransferReq &req);

  /**
   * @brief 获取请求状态
   * @param [in] req 请求handle，由TransferAsync API调用产生
   * @param [out] status 传输状态
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status GetTransferStatus(const TransferReq &req, TransferStatus &status);

  /**
   * @brief 获取全部请求状态
   * @param [in] args 查询参数
   * @param [out] results 查询结果
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status GetTransferStatus(const GetTransferStatusArgs &args, std::vector<TransferResult> &results);

  /**
   * @brief Client向Server发送Notify信息
   * @param [in] remote_engine 远端Hixl的唯一标识，格式需与远端Hixl初始化时设置的local_engine一致，
   * ipv4格式为host_ip:host_port或host_ip，ipv6格式为[host_ip]:host_port或[host_ip]
   * @param [in] notify 要发送的Notify内容
   * @param [in] timeout_in_millis 发送超时时间，单位ms
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status SendNotify(const AscendString &remote_engine, const NotifyDesc &notify, int32_t timeout_in_millis = 1000);

  /**
   * @brief 获取当前Hixl内所有Server收到的Notify信息，并清空已收到信息
   * @param [out] notifies 存放notify信息的vector
   * @return 成功:SUCCESS, 失败:其它.
   */
  Status GetNotifies(std::vector<NotifyDesc> &notifies);

  /**
   * @brief 导出本端引擎元数据，JSON格式：{version, engine_name, listen_info, mem}；
   *        mem 为当前全部已注册内存的 {addr, size} 列表
   * @param [out] md 导出的元数据字符串
   * @param [in] export_args 预留扩展参数，当前不做校验
   * @return 成功:SUCCESS；引擎未监听:UNSUPPORTED；已注册内存超过上限:PARAM_INVALID；其它:错误码.
   * @note 注册或注销内存后需重新调用本接口并重新分发 md，对端才能感知内存变化。
   */
  Status ExportLocalMD(AscendString &md, const ExportArgs &export_args = {});

  /**
   * @brief 导入远端引擎元数据：无链路时建链并全量同步；md 与链路一致时复用，
   *        否则重建链路（只更换传输通道，已注册内存保留，不中断在途任务）。
   * @param [in] md 远端通过ExportLocalMD导出的元数据
   * @param [out] remote_engine 解析出的远端引擎名
   * @param [in] import_args 预留扩展参数，当前不做校验
   * @return 成功:SUCCESS；md 非法/自导入/超限/地址不一致:PARAM_INVALID；引擎不支持:UNSUPPORTED；
   *         链路有在途传输占用:FAILED（稍后重试）；建链或重建失败:其它错误码.
   * @note 内部建链超时由 connect_config.timeout 配置（默认 3000 ms）；调用方需保证本接口与
   *       Connect/Disconnect 不在同一引擎上并发调用，不建议与 Finalize 并发；
   *       md 长度不超过 1 MB、mem 条目数不超过 4096、engine_name 须为 ip:port 地址形式或不含 ':'、'/'、
   *       空格、制表符及控制字符的 1~255 字节名字；不满足或 md 地址与链路拨号地址不一致时返回 PARAM_INVALID；
   *       对端注册/注销内存后需重新导出并分发 md，否则对其新内存的传输返回 PARAM_INVALID。
   */
  Status ImportRemoteMD(const AscendString &md, AscendString &remote_engine, const ImportArgs &import_args = {});

  /**
   * @brief 查询库能力特性
   * @param [in] feature_type 特性类型
   * @param [out] value 1=支持，0=不支持（含未知特性）
   * @return 成功:SUCCESS；参数非法:PARAM_INVALID
   */
  static Status GetCapability(FeatureType feature_type, int32_t &value);

 private:
  class HixlImpl;
  std::unique_ptr<HixlImpl> impl_;
};
}  // namespace hixl

#endif  // CANN_HIXL_INCLUDE_HIXL_HIXL_H_

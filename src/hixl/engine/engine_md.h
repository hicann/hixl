/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CANN_HIXL_SRC_HIXL_ENGINE_ENGINE_MD_H_
#define CANN_HIXL_SRC_HIXL_ENGINE_ENGINE_MD_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "hixl/hixl_types.h"

namespace hixl {

inline constexpr const char *kEngineMdVersion = "1.0";

// md 输入上限，超出返回 PARAM_INVALID
constexpr size_t kMaxEngineMdSize = 1024U * 1024U;
constexpr size_t kMaxEngineMdMemCount = 4096U;

struct EngineMdMem {
  uint64_t addr = 0;
  uint64_t size = 0;

  bool operator==(const EngineMdMem &other) const {
    return addr == other.addr && size == other.size;
  }
};

// 线格式：{"version":"1.0","engine_name":"node-0","listen_info":"10.0.0.12:38521",
// "mem":[{"addr":"0x7f0000001000","size":1048576}]}；mem 排序去重，集合相等即 md 相等。
class EngineMd {
 public:
  std::string version;
  std::string engine_name;
  std::string listen_info;
  std::vector<EngineMdMem> mem;

  // 成对实现，禁止手写 JSON 拼接；校验失败返回 PARAM_INVALID，未知字段忽略（前向兼容）。
  Status Serialize(std::string &out) const;
  static Status Deserialize(const std::string &in, EngineMd &md);

  // 与 ParseListenInfo 的区别：端口必须存在且在 [1,65535]（0 仅供内部自动分配）。
  static Status ParseListenInfoRequirePort(const std::string &listen_info, std::string &listen_ip,
                                           int32_t &listen_port);

  // ip:port 形式返回 true 并输出 ip/port；端口缺省时 port 不变；名字返回 false 且不打日志。
  static bool ParseEngineAddress(const std::string &engine, std::string &ip, int32_t &port);

  // 1~255 字节，不含 ':'、'/'、空格、tab、控制字符；地址形式直接通过。
  static Status CheckEngineName(const std::string &engine);

  // 回环、链路本地、未指定地址及非 IP 文本返回 false（按数值判定）。
  static bool IsUsableListenIp(const std::string &ip);

  // 物理网卡优先（IPv4→IPv6），其次虚拟网卡；都无返回 FAILED。
  static Status GetLocalHostIp(std::string &ip);
};

}  // namespace hixl

#endif  // CANN_HIXL_SRC_HIXL_ENGINE_ENGINE_MD_H_

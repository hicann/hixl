/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <arpa/inet.h>

#include <string>

#include <gtest/gtest.h>

#include "engine/engine_md.h"

namespace hixl {

// GetLocalHostIp returns a valid, dialable address (IPv4 preferred); loopback, link-local,
// unspecified and IPv4-mapped variants of them are never accepted as a listen address in any
// textual form, while ordinary unicast addresses are.
TEST(HixlNamedEngineTest, ListenIpSelection) {
  std::string ip;
  ASSERT_EQ(EngineMd::GetLocalHostIp(ip), SUCCESS);
  ASSERT_FALSE(ip.empty());
  struct in_addr v4;
  struct in6_addr v6;
  bool is_v4 = inet_pton(AF_INET, ip.c_str(), &v4) == 1;
  bool is_v6 = inet_pton(AF_INET6, ip.c_str(), &v6) == 1;
  EXPECT_TRUE(is_v4 || is_v6);
  EXPECT_TRUE(EngineMd::IsUsableListenIp(ip)) << ip;

  for (const char *ip : {"127.0.0.1", "169.254.1.1", "0.0.0.0", "::1", "fe80::1", "::", "0:0:0:0:0:0:0:1",
                         "0:0:0:0:0:0:0:0", "fe90::1", "::ffff:127.0.0.1", "::ffff:0.0.0.0", "::ffff:169.254.1.1"}) {
    EXPECT_FALSE(EngineMd::IsUsableListenIp(ip)) << ip;
  }
  for (const char *ip : {"10.0.0.5", "192.168.1.1", "fd00::1", "2001:db8::1", "::ffff:10.0.0.5"}) {
    EXPECT_TRUE(EngineMd::IsUsableListenIp(ip)) << ip;
  }
}
}  // namespace hixl

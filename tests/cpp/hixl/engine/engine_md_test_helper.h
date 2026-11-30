/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef HIXL_TESTS_CPP_HIXL_ENGINE_ENGINE_MD_TEST_HELPER_H
#define HIXL_TESTS_CPP_HIXL_ENGINE_ENGINE_MD_TEST_HELPER_H

#include <string>

#include "engine/engine_md.h"

namespace hixl {
namespace test_helpers {
// Build an md; `tail` carries mem or other trailing fields.
inline std::string BuildMd(const std::string &version, const std::string &name, const std::string &listen_info,
                           const std::string &tail) {
  return std::string(R"({"version":")") + version + R"(","engine_name":")" + name + R"(","listen_info":")" +
         listen_info + R"(")" + tail;
}

// md tail carrying a mem array; `entries` is the array body ("" for no memory). Valid mds are always
// built through it so their closing delimiters cannot be mistyped.
inline std::string MemTail(const std::string &entries) {
  return R"(,"mem":[)" + entries + "]}";
}

// A valid md of the current version; `mem_entries` is the body of the mem array ("" for no memory).
inline std::string MakeMd(const std::string &name, const std::string &listen_info,
                          const std::string &mem_entries = "") {
  return BuildMd(kEngineMdVersion, name, listen_info, MemTail(mem_entries));
}
}  // namespace test_helpers
}  // namespace hixl

#endif  // HIXL_TESTS_CPP_HIXL_ENGINE_ENGINE_MD_TEST_HELPER_H

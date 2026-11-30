/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <cstdlib>
#include <memory>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>
#include <gtest/gtest.h>
#include "engine/hixl_options.h"
#include "cs/global_config.h"
#include "hixl/hixl_types.h"
#include "adxl/adxl_types.h"
#include "common/transfer_config.h"
#include "slog_stub.h"
#include "nlohmann/json.hpp"
#include "test_mmpa_utils.h"

namespace hixl {

class HixlOptionsUTest : public ::testing::Test {
 protected:
  void SetUp() override {
    unsetenv("HCCL_RDMA_TC");
    unsetenv("HCCL_RDMA_SL");
  }

  void TearDown() override {
    unsetenv("HCCL_RDMA_TC");
    unsetenv("HCCL_RDMA_SL");
  }
};

TEST_F(HixlOptionsUTest, ParseEmptyOptions) {
  std::map<AscendString, AscendString> options;
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  EXPECT_FALSE(result.RdmaTrafficClass().has_value());
  EXPECT_FALSE(result.RdmaServiceLevel().has_value());
  EXPECT_FALSE(result.LocalCommRes().has_value());
  EXPECT_FALSE(result.EnableUbMem().has_value());
  EXPECT_FALSE(result.AutoConnect().has_value());
  EXPECT_FALSE(result.GlobalResourceCfg().has_value());
}

TEST_F(HixlOptionsUTest, RoceHixlBackendDefaultsOffAndRoundTripsToClientAndServer) {
  EXPECT_FALSE(GlobalConfig{}.RoceHixlBackend());
  EXPECT_FALSE(GlobalResourceConfig{}.comm_resource_config.roce_hixl_backend);
  for (bool enabled : {false, true}) {
    const std::string json = std::string(R"({"roce_config.hixl_backend":)") + (enabled ? "true}" : "false}");
    std::map<AscendString, AscendString> options;
    options[OPTION_GLOBAL_RESOURCE_CONFIG] = json.c_str();
    HixlOptions result;
    ASSERT_EQ(HixlOptions::Parse(options, result), SUCCESS);
    ASSERT_TRUE(result.GlobalResourceCfg().has_value());
    const auto config = *result.GlobalResourceCfg();
    EXPECT_EQ(config.comm_resource_config.roce_hixl_backend, enabled);
    GlobalConfig server, client;
    ASSERT_EQ(GlobalConfig::Parse(SerializeGlobalResourceConfigForServer(config).c_str(), server,
                                  GlobalConfig::ParseTarget::kServer),
              SUCCESS);
    ASSERT_EQ(GlobalConfig::Parse(SerializeGlobalResourceConfigForClient(config, {}, {}).c_str(), client,
                                  GlobalConfig::ParseTarget::kClient),
              SUCCESS);
    EXPECT_EQ(server.RoceHixlBackend(), enabled);
    EXPECT_EQ(client.RoceHixlBackend(), enabled);
  }
}

TEST_F(HixlOptionsUTest, RoceHixlBackendRejectsNonBooleanValues) {
  for (const char *value : {R"("true")", "1", "null"}) {
    const std::string json = std::string(R"({"roce_config.hixl_backend":)") + value + "}";
    std::map<AscendString, AscendString> options;
    options[OPTION_GLOBAL_RESOURCE_CONFIG] = json.c_str();
    HixlOptions result;
    EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
    GlobalConfig config;
    EXPECT_EQ(GlobalConfig::Parse(json.c_str(), config), PARAM_INVALID);
  }
}

TEST_F(HixlOptionsUTest, ParseRdmaTrafficClassHixlPrefix) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_RDMA_TRAFFIC_CLASS] = "132";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.RdmaTrafficClass().has_value());
  EXPECT_EQ(*result.RdmaTrafficClass(), 132);
}

TEST_F(HixlOptionsUTest, ParseRdmaTrafficClassAdxlPrefix) {
  std::map<AscendString, AscendString> options;
  options[adxl::OPTION_RDMA_TRAFFIC_CLASS] = "128";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.RdmaTrafficClass().has_value());
  EXPECT_EQ(*result.RdmaTrafficClass(), 128);
}

TEST_F(HixlOptionsUTest, ParseRdmaTrafficClassHixlPrefixTakesPrecedence) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_RDMA_TRAFFIC_CLASS] = "132";
  options[adxl::OPTION_RDMA_TRAFFIC_CLASS] = "128";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.RdmaTrafficClass().has_value());
  EXPECT_EQ(*result.RdmaTrafficClass(), 132);
}

TEST_F(HixlOptionsUTest, ParseRdmaTrafficClassFromEnv) {
  setenv("HCCL_RDMA_TC", "136", 1);
  std::map<AscendString, AscendString> options;
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.RdmaTrafficClass().has_value());
  EXPECT_EQ(*result.RdmaTrafficClass(), 136);
}

TEST_F(HixlOptionsUTest, ParseRdmaTrafficClassOptionOverridesEnv) {
  setenv("HCCL_RDMA_TC", "136", 1);
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_RDMA_TRAFFIC_CLASS] = "132";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.RdmaTrafficClass().has_value());
  EXPECT_EQ(*result.RdmaTrafficClass(), 132);
}

TEST_F(HixlOptionsUTest, ParseRdmaTrafficClassInvalidValue) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_RDMA_TRAFFIC_CLASS] = "256";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseRdmaTrafficClassNotMultipleOf4) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_RDMA_TRAFFIC_CLASS] = "130";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseRdmaServiceLevelHixlPrefix) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_RDMA_SERVICE_LEVEL] = "4";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.RdmaServiceLevel().has_value());
  EXPECT_EQ(*result.RdmaServiceLevel(), 4);
}

TEST_F(HixlOptionsUTest, ParseRdmaServiceLevelFromEnv) {
  setenv("HCCL_RDMA_SL", "7", 1);
  std::map<AscendString, AscendString> options;
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.RdmaServiceLevel().has_value());
  EXPECT_EQ(*result.RdmaServiceLevel(), 7);
}

TEST_F(HixlOptionsUTest, ParseRdmaServiceLevelInvalidValue) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_RDMA_SERVICE_LEVEL] = "8";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseLocalCommResHixlPrefix) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_LOCAL_COMM_RES] = R"({"version":"1.3"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.LocalCommRes().has_value());
  EXPECT_EQ(*result.LocalCommRes(), R"({"version":"1.3"})");
}

TEST_F(HixlOptionsUTest, ParseLocalCommResAdxlPrefix) {
  std::map<AscendString, AscendString> options;
  options[adxl::OPTION_LOCAL_COMM_RES] = R"({"version":"1.2"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.LocalCommRes().has_value());
  EXPECT_EQ(*result.LocalCommRes(), R"({"version":"1.2"})");
}

TEST_F(HixlOptionsUTest, ParseBufferPool) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_BUFFER_POOL] = "0:0";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
}

TEST_F(HixlOptionsUTest, ParseBufferPoolNonZero) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_BUFFER_POOL] = "4:8";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
}

TEST_F(HixlOptionsUTest, ParseEnableUbMemTrue) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_ENABLE_USE_FABRIC_MEM] = "1";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.EnableUbMem().has_value());
  EXPECT_TRUE(*result.EnableUbMem());
  EXPECT_TRUE(result.HasProtocolDesc("ubmem"));
}

TEST_F(HixlOptionsUTest, ParseEnableUbMemFalse) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_ENABLE_USE_FABRIC_MEM] = "0";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.EnableUbMem().has_value());
  EXPECT_FALSE(*result.EnableUbMem());
}

TEST_F(HixlOptionsUTest, ParseEnableUbMemInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_ENABLE_USE_FABRIC_MEM] = "2";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseAutoConnectTrue) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_AUTO_CONNECT] = "1";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.AutoConnect().has_value());
  EXPECT_TRUE(*result.AutoConnect());
}

TEST_F(HixlOptionsUTest, ParseAutoConnectFalse) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_AUTO_CONNECT] = "0";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.AutoConnect().has_value());
  EXPECT_FALSE(*result.AutoConnect());
}

TEST_F(HixlOptionsUTest, ParseAutoConnectEmpty) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_AUTO_CONNECT] = "";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigUbMemory) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] =
      R"({"fabric_memory":{"max_capacity":"10","start_address":"50","task_stream_num":"4","enable_aicpu_unfold":false}})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  auto grc = *result.GlobalResourceCfg();
  ASSERT_TRUE(grc.fabric_memory.max_capacity.has_value());
  EXPECT_EQ(*grc.fabric_memory.max_capacity, 10U);
  ASSERT_TRUE(grc.fabric_memory.start_address.has_value());
  EXPECT_EQ(*grc.fabric_memory.start_address, 50U);
  ASSERT_TRUE(grc.fabric_memory.task_stream_num.has_value());
  EXPECT_EQ(*grc.fabric_memory.task_stream_num, 4U);
  ASSERT_TRUE(grc.fabric_memory.enable_aicpu_unfold.has_value());
  EXPECT_FALSE(*grc.fabric_memory.enable_aicpu_unfold);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigTransferCountDefault) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({})";
  HixlOptions result;
  ASSERT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  EXPECT_EQ(result.GlobalResourceCfg()->transfer_config.max_transfer_count_per_batch, kDefaultMaxTransferCountPerBatch);
  EXPECT_FALSE(result.GlobalResourceCfg()->transfer_config.max_transfer_count_per_batch_configured);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigTransferCountBoundaries) {
  for (const char *value : {"1", "\"1024\"", "32766"}) {
    std::map<AscendString, AscendString> options;
    const std::string config = std::string(R"({"transfer_config.max_transfer_count_per_batch":)") + value + "}";
    options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = config.c_str();
    HixlOptions result;
    EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS) << value;
    EXPECT_TRUE(result.GlobalResourceCfg()->transfer_config.max_transfer_count_per_batch_configured) << value;
  }
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigTransferCountRejectsInvalidValues) {
  for (const char *value : {"0", "-1", "32767", "1.5", "true", "null", "[]", "{}", "\"invalid\""}) {
    std::map<AscendString, AscendString> options;
    const std::string config = std::string(R"({"transfer_config.max_transfer_count_per_batch":)") + value + "}";
    options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = config.c_str();
    HixlOptions result;
    EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID) << value;
  }
}

TEST_F(HixlOptionsUTest, CalculateTransportQueueDepthHandlesBoundaries) {
  EXPECT_EQ(CalculateTransportQueueDepth(1U), 64U);
  EXPECT_EQ(CalculateTransportQueueDepth(62U), 64U);
  EXPECT_EQ(CalculateTransportQueueDepth(63U), 128U);
  EXPECT_EQ(CalculateTransportQueueDepth(1022U), 1024U);
  EXPECT_EQ(CalculateTransportQueueDepth(1920U), 2048U);
  EXPECT_EQ(CalculateTransportQueueDepth(32766U), 32768U);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigDefaultAicpuUnfoldRejectsNonOneTaskStreamNum) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"fabric_memory":{"task_stream_num":"4"}})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigUbMemoryAicpuUnfold) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"fabric_memory":{"enable_aicpu_unfold":true}})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  ASSERT_TRUE(result.GlobalResourceCfg()->fabric_memory.enable_aicpu_unfold.has_value());
  EXPECT_TRUE(*result.GlobalResourceCfg()->fabric_memory.enable_aicpu_unfold);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigUbMemoryAicpuUnfoldRejectsNonBoolean) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"fabric_memory.enable_aicpu_unfold":"true"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseProtocolDescUbmemEnablesUbMem) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.protocol_desc":["ubmem"]})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.EnableUbMem().has_value());
  EXPECT_TRUE(*result.EnableUbMem());
  EXPECT_TRUE(result.HasProtocolDesc("ubmem"));
  EXPECT_FALSE(result.HasProtocolDesc("roce:device"));
}

TEST_F(HixlOptionsUTest, ParseProtocolDescUbmemAndRoceDevice) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.protocol_desc":["ubmem","roce:device"]})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.EnableUbMem().has_value());
  EXPECT_TRUE(*result.EnableUbMem());
  EXPECT_TRUE(result.HasProtocolDesc("ubmem"));
  EXPECT_TRUE(result.HasProtocolDesc("roce:device"));
}

TEST_F(HixlOptionsUTest, ParseEnableUbMemWithOtherProtocolDescKeepsOnlyUbMem) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_ENABLE_USE_FABRIC_MEM] = "1";
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] =
      R"({"comm_resource_config.protocol_desc":["roce:device","hccs:device"]})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.EnableUbMem().has_value());
  EXPECT_TRUE(*result.EnableUbMem());
  EXPECT_TRUE(result.HasProtocolDesc("ubmem"));
  EXPECT_FALSE(result.HasProtocolDesc("roce:device"));
  EXPECT_FALSE(result.HasProtocolDesc("hccs:device"));
}

TEST_F(HixlOptionsUTest, ParseEnableUbMemKeepsExplicitUbmemAndRoceDevice) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_ENABLE_USE_FABRIC_MEM] = "1";
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.protocol_desc":["ubmem","roce:device"]})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  EXPECT_TRUE(result.HasProtocolDesc("ubmem"));
  EXPECT_TRUE(result.HasProtocolDesc("roce:device"));
}

TEST_F(HixlOptionsUTest, ParseEnableUbMemMapsTaskStreamNumToNumWorkers) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_ENABLE_USE_FABRIC_MEM] = "1";
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] =
      R"({"fabric_memory":{"enable_aicpu_unfold":false,"task_stream_num":"4"}})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  EXPECT_EQ(*result.GlobalResourceCfg()->fabric_memory.task_stream_num, 4U);
  EXPECT_EQ(*result.GlobalResourceCfg()->comm_resource_config.multi_worker_num, 4U);
}

TEST_F(HixlOptionsUTest, ParseEnableUbMemMapsNumWorkersToTaskStreamNum) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_ENABLE_USE_FABRIC_MEM] = "1";
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] =
      R"({"fabric_memory":{"enable_aicpu_unfold":false},"comm_resource_config.multi_channel.num_workers":"2"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  EXPECT_EQ(*result.GlobalResourceCfg()->comm_resource_config.multi_worker_num, 2U);
  EXPECT_EQ(*result.GlobalResourceCfg()->fabric_memory.task_stream_num, 2U);
}

TEST_F(HixlOptionsUTest, ParseEnableUbMemRejectsMismatchedStreamAndWorkerNum) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_ENABLE_USE_FABRIC_MEM] = "1";
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] =
      R"({"fabric_memory":{"enable_aicpu_unfold":false,"task_stream_num":"4"},)"
      R"("comm_resource_config.multi_channel.num_workers":"2"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseEnableUbMemAicpuRejectsNumWorkersGreaterThanOne) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_ENABLE_USE_FABRIC_MEM] = "1";
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.multi_channel.num_workers":"2"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigAicpuUnfoldRejectsNonOneTaskStreamNum) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] =
      R"({"fabric_memory":{"enable_aicpu_unfold":true,"task_stream_num":"4"}})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigAicpuUnfoldAcceptsTaskStreamNumOne) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] =
      R"({"fabric_memory":{"enable_aicpu_unfold":true,"task_stream_num":"1"}})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  EXPECT_TRUE(*result.GlobalResourceCfg()->fabric_memory.enable_aicpu_unfold);
  EXPECT_EQ(*result.GlobalResourceCfg()->fabric_memory.task_stream_num, 1U);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigConnectPool) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] =
      R"({"connect_pool.thread_num":"4","connect_pool.task_queue_capacity":"256"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  auto grc = *result.GlobalResourceCfg();
  ASSERT_TRUE(grc.connect_pool.thread_num.has_value());
  EXPECT_EQ(*grc.connect_pool.thread_num, 4);
  ASSERT_TRUE(grc.connect_pool.task_queue_capacity.has_value());
  EXPECT_EQ(*grc.connect_pool.task_queue_capacity, 256);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigConnectPoolThreadNumMinBoundary) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"connect_pool.thread_num":"1"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  EXPECT_EQ(*result.GlobalResourceCfg()->connect_pool.thread_num, 1);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigConnectPoolThreadNumMaxBoundary) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"connect_pool.thread_num":"64"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  EXPECT_EQ(*result.GlobalResourceCfg()->connect_pool.thread_num, 64);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigConnectPoolThreadNumZeroInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"connect_pool.thread_num":"0"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigConnectPoolThreadNumAboveMaxInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"connect_pool.thread_num":"65"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigConnectPoolThreadNumNegativeInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"connect_pool.thread_num":"-1"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigConnectPoolTaskQueueCapacityMinBoundary) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"connect_pool.task_queue_capacity":"1"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  EXPECT_EQ(*result.GlobalResourceCfg()->connect_pool.task_queue_capacity, 1);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigConnectPoolTaskQueueCapacityMaxBoundary) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"connect_pool.task_queue_capacity":"65535"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  EXPECT_EQ(*result.GlobalResourceCfg()->connect_pool.task_queue_capacity, 65535);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigConnectPoolTaskQueueCapacityZeroInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"connect_pool.task_queue_capacity":"0"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigConnectPoolTaskQueueCapacityAboveMaxInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"connect_pool.task_queue_capacity":"65536"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigConnectPoolTaskQueueCapacityNegativeInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"connect_pool.task_queue_capacity":"-1"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigConnectPoolThreadNumNumericType) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"connect_pool.thread_num":4})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  EXPECT_EQ(*result.GlobalResourceCfg()->connect_pool.thread_num, 4);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigConnectPoolThreadNumTypeInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"connect_pool.thread_num":"invalid"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigConnectPoolTaskQueueCapacityNumericType) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"connect_pool.task_queue_capacity":256})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  EXPECT_EQ(*result.GlobalResourceCfg()->connect_pool.task_queue_capacity, 256);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigConnectPoolTaskQueueCapacityTypeInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"connect_pool.task_queue_capacity":"invalid"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseLinkPriorityDefault) {
  HixlOptions result;
  std::map<AscendString, AscendString> options{{OPTION_GLOBAL_RESOURCE_CONFIG, "{}"}};
  ASSERT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  EXPECT_FALSE(result.GlobalResourceCfg()->comm_resource_config.link_priority.has_value());
}

TEST_F(HixlOptionsUTest, ParseLinkPriorityAcceptsUppercaseStringAndSingleElementArray) {
  for (const auto *value : {R"("PEER2NET")", R"("PEER2PEER")", R"(["PEER2NET"])", R"(["PEER2PEER"])"}) {
    SCOPED_TRACE(value);
    const std::string json = std::string(R"({"comm_resource_config.link_priority":)") + value + "}";
    std::map<AscendString, AscendString> options{{OPTION_GLOBAL_RESOURCE_CONFIG, json.c_str()}};
    HixlOptions result;
    ASSERT_EQ(HixlOptions::Parse(options, result), SUCCESS);
    const auto config = result.GlobalResourceCfg().value();
    ASSERT_TRUE(config.comm_resource_config.link_priority.has_value());
    ASSERT_EQ(config.comm_resource_config.link_priority->size(), 1U);
    const auto expected =
        std::string(value).find("PEER2NET") != std::string::npos ? LinkType::PEER2NET : LinkType::PEER2PEER;
    EXPECT_EQ(config.comm_resource_config.link_priority->front(), expected);
    EXPECT_EQ(SerializeGlobalResourceConfigForServer(config), SerializeGlobalResourceConfigForServer({}));
    EXPECT_EQ(SerializeGlobalResourceConfigForClient(config, {}, {}),
              SerializeGlobalResourceConfigForClient({}, {}, {}));
  }
}

TEST_F(HixlOptionsUTest, ParseLinkPriorityLogsRawFieldAndParsedValue) {
  for (const auto *raw : {R"("PEER2PEER")", R"(["PEER2NET"])", R"("peer2net")"}) {
    auto capture = std::make_shared<llm::LogCaptureStub>();
    const std::string pattern = std::string("Parse comm_resource_config.link_priority, raw:") + raw;
    capture->AddCapturePattern(pattern);
    capture->AddCapturePattern("Parsed comm_resource_config.link_priority:");
    capture->SetLevelInfo();
    const std::string json = std::string(R"({"comm_resource_config.link_priority":)") + raw + "}";
    HixlOptions parsed;
    llm::SlogStub::SetInstance(capture);
    const Status ret = HixlOptions::Parse({{OPTION_GLOBAL_RESOURCE_CONFIG, json.c_str()}}, parsed);
    llm::SlogStub::SetInstance(nullptr);
    EXPECT_EQ(ret, std::string(raw).find("peer2net") != std::string::npos ? PARAM_INVALID : SUCCESS);
    EXPECT_TRUE(capture->IsPatternCaptured(pattern));
    if (ret == SUCCESS) {
      const std::string value =
          parsed.GlobalResourceCfg()->comm_resource_config.link_priority->front() == LinkType::PEER2NET ? "PEER2NET"
                                                                                                        : "PEER2PEER";
      bool found = false;
      for (const auto &log : capture->GetCapturedLogs()) {
        found = found || log.find("Parsed comm_resource_config.link_priority:" + value) != std::string::npos;
      }
      EXPECT_TRUE(found);
    }
  }
}

TEST_F(HixlOptionsUTest, ParseLinkPriorityRejectsInvalidValues) {
  for (const auto *value : {R"("clos")",  // codespell:ignore clos
                            R"("CLOS")",
                            R"("peer2net")",
                            R"("peer2peer")",
                            R"("Peer2Net")",
                            R"("Peer2Peer")",
                            R"("p2p")",
                            R"("")",
                            R"(" PEER2NET")",
                            R"("PEER2PEER ")",
                            "null",
                            "true",
                            "42",
                            "{}",
                            "[]",
                            "[null]",
                            "[42]",
                            "[[]]",
                            R"(["peer2net"])",
                            R"(["PEER2NET","PEER2PEER"])",
                            R"(["PEER2NET","PEER2NET"])"}) {
    SCOPED_TRACE(value);
    const std::string json = std::string(R"({"comm_resource_config.link_priority":)") + value + "}";
    std::map<AscendString, AscendString> options{{OPTION_GLOBAL_RESOURCE_CONFIG, json.c_str()}};
    HixlOptions result;
    EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
  }
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigChannelPoolMaxChannel) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"channel_pool.max_channel":"100"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  ASSERT_TRUE(result.GlobalResourceCfg()->channel_pool.max_channel.has_value());
  EXPECT_EQ(*result.GlobalResourceCfg()->channel_pool.max_channel, 100U);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigChannelPoolMaxChannelNumericType) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"channel_pool.max_channel":100})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  EXPECT_EQ(*result.GlobalResourceCfg()->channel_pool.max_channel, 100U);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigChannelPoolMaxChannelBoundaries) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"channel_pool.max_channel":1})";
  HixlOptions min_result;
  EXPECT_EQ(HixlOptions::Parse(options, min_result), SUCCESS);
  EXPECT_EQ(*min_result.GlobalResourceCfg()->channel_pool.max_channel, 1U);

  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"channel_pool.max_channel":512})";
  HixlOptions max_result;
  EXPECT_EQ(HixlOptions::Parse(options, max_result), SUCCESS);
  EXPECT_EQ(*max_result.GlobalResourceCfg()->channel_pool.max_channel, 512U);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigChannelPoolMaxChannelRejectsInvalidValues) {
  const std::vector<std::string> invalid_configs = {
      R"({"channel_pool.max_channel":0})", R"({"channel_pool.max_channel":513})",
      R"({"channel_pool.max_channel":"-1"})", R"({"channel_pool.max_channel":"invalid"})"};
  for (const auto &config : invalid_configs) {
    std::map<AscendString, AscendString> options;
    options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(config.c_str());
    HixlOptions result;
    EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID) << "config: " << config;
  }
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigWithoutChannelPoolKeepsMaxChannelUnset) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"connect_pool.thread_num":4})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  EXPECT_FALSE(result.GlobalResourceCfg()->channel_pool.max_channel.has_value());
}

TEST_F(HixlOptionsUTest, ParseLinkPriorityWithChannelPoolMaxChannel) {
  std::map<AscendString, AscendString> options;
  options[OPTION_GLOBAL_RESOURCE_CONFIG] =
      R"({"channel_pool.max_channel":100,"comm_resource_config.link_priority":"PEER2PEER"})";
  HixlOptions result;
  ASSERT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  const auto config = result.GlobalResourceCfg().value();
  ASSERT_TRUE(config.channel_pool.max_channel.has_value());
  EXPECT_EQ(*config.channel_pool.max_channel, 100U);
  ASSERT_TRUE(config.comm_resource_config.link_priority.has_value());
  ASSERT_EQ(config.comm_resource_config.link_priority->size(), 1U);
  EXPECT_EQ(config.comm_resource_config.link_priority->front(), LinkType::PEER2PEER);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigProtocolDesc) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.protocol_desc":["uboe:device"]})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  auto grc = *result.GlobalResourceCfg();
  ASSERT_TRUE(grc.comm_resource_config.protocol_desc.has_value());
  EXPECT_EQ(grc.comm_resource_config.protocol_desc->size(), 1U);
  EXPECT_EQ((*grc.comm_resource_config.protocol_desc)[0], "uboe:device");
  ASSERT_EQ(result.GetProtocolDesc().size(), 1U);
  EXPECT_EQ(result.GetProtocolDesc()[0], "uboe:device");
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigProtocolDescString) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.protocol_desc":"roce:device"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  auto grc = *result.GlobalResourceCfg();
  ASSERT_TRUE(grc.comm_resource_config.protocol_desc.has_value());
  ASSERT_EQ(grc.comm_resource_config.protocol_desc->size(), 1U);
  EXPECT_EQ((*grc.comm_resource_config.protocol_desc)[0], "roce:device");
  ASSERT_EQ(result.GetProtocolDesc().size(), 1U);
  EXPECT_EQ(result.GetProtocolDesc()[0], "roce:device");
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigListenPort) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.listen_port":26300})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  auto grc = *result.GlobalResourceCfg();
  ASSERT_TRUE(grc.comm_resource_config.listen_port.has_value());
  EXPECT_EQ(*grc.comm_resource_config.listen_port, 26300U);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigListenPortString) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.listen_port":"26300"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  auto grc = *result.GlobalResourceCfg();
  ASSERT_TRUE(grc.comm_resource_config.listen_port.has_value());
  EXPECT_EQ(*grc.comm_resource_config.listen_port, 26300U);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigMaxActiveChannels) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.max_active_channels":8192})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  auto grc = *result.GlobalResourceCfg();
  ASSERT_TRUE(grc.comm_resource_config.max_active_channels.has_value());
  EXPECT_EQ(*grc.comm_resource_config.max_active_channels, 8192U);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigMaxActiveChannelsString) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.max_active_channels":"8192"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  auto grc = *result.GlobalResourceCfg();
  ASSERT_TRUE(grc.comm_resource_config.max_active_channels.has_value());
  EXPECT_EQ(*grc.comm_resource_config.max_active_channels, 8192U);
}

TEST_F(HixlOptionsUTest, GetProtocolDescReturnsEmptyWhenNotConfigured) {
  std::map<AscendString, AscendString> options;
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  EXPECT_TRUE(result.GetProtocolDesc().empty());
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigProtocolDescInvalidType) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.protocol_desc":123})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigListenPortZeroInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.listen_port":0})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigListenPortOutOfRangeInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.listen_port":65536})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigListenPortNegativeInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.listen_port":-1})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigListenPortNegativeStringInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.listen_port":"-1"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigListenPortTypeInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.listen_port":"invalid"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigMaxActiveChannelsZeroInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.max_active_channels":0})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigMaxActiveChannelsNegativeInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.max_active_channels":-1})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigMaxActiveChannelsOverMaxInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.max_active_channels":8193})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigMaxActiveChannelsOutOfUint32RangeInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.max_active_channels":4294967296})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigMaxActiveChannelsTypeInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.max_active_channels":"invalid"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigInvalidJson) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = "not json";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigNotObject) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = "[]";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseUbMemCapacityOutOfRange) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"fabric_memory":{"max_capacity":"2048"}})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseUbMemStartAddressOutOfRange) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"fabric_memory":{"start_address":"1025"}})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseUbMemTaskStreamNumOutOfRange) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"fabric_memory":{"task_stream_num":"16"}})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, CheckSupportedOptionsAllSupported) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_RDMA_TRAFFIC_CLASS] = "132";
  options[hixl::OPTION_LOCAL_COMM_RES] = "{}";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  std::unordered_set<std::string> whitelist = {hixl::OPTION_RDMA_TRAFFIC_CLASS, hixl::OPTION_LOCAL_COMM_RES};
  EXPECT_EQ(result.CheckSupportedOptions(whitelist), SUCCESS);
}

TEST_F(HixlOptionsUTest, CheckSupportedOptionsUnsupported) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_RDMA_TRAFFIC_CLASS] = "132";
  options[hixl::OPTION_ENABLE_USE_FABRIC_MEM] = "1";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  std::unordered_set<std::string> whitelist = {hixl::OPTION_RDMA_TRAFFIC_CLASS};
  EXPECT_EQ(result.CheckSupportedOptions(whitelist), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, CheckSupportedOptionsEmpty) {
  std::map<AscendString, AscendString> options;
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  std::unordered_set<std::string> whitelist = {hixl::OPTION_RDMA_TRAFFIC_CLASS};
  EXPECT_EQ(result.CheckSupportedOptions(whitelist), SUCCESS);
}

TEST_F(HixlOptionsUTest, RawOptionsPreserved) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_RDMA_TRAFFIC_CLASS] = "132";
  options[hixl::OPTION_LOCAL_COMM_RES] = "test_value";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  EXPECT_EQ(result.RawOptions().size(), 2U);
  EXPECT_EQ(result.RawOptions().at(hixl::OPTION_RDMA_TRAFFIC_CLASS).GetString(), std::string("132"));
}

TEST_F(HixlOptionsUTest, ParseConfigQosDefault) {
  std::map<ge::AscendString, ge::AscendString> options;

  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  EXPECT_FALSE(result.GlobalResourceCfg().has_value());
}

TEST_F(HixlOptionsUTest, ParseConfigQosMin) {
  std::map<ge::AscendString, ge::AscendString> options;
  std::string json_str = R"({"comm_resource_config.qos": 0})";
  options[ge::AscendString(hixl::OPTION_GLOBAL_RESOURCE_CONFIG)] = ge::AscendString(json_str.c_str());

  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  EXPECT_TRUE(result.GlobalResourceCfg().has_value());
  EXPECT_EQ(static_cast<uint32_t>(result.GlobalResourceCfg()->comm_resource_config.qos.value()), 0U);
}

TEST_F(HixlOptionsUTest, ParseConfigQosMax) {
  std::map<ge::AscendString, ge::AscendString> options;
  std::string json_str = R"({"comm_resource_config.qos": 7})";
  options[ge::AscendString(hixl::OPTION_GLOBAL_RESOURCE_CONFIG)] = ge::AscendString(json_str.c_str());

  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  EXPECT_TRUE(result.GlobalResourceCfg().has_value());
  EXPECT_EQ(static_cast<uint32_t>(result.GlobalResourceCfg()->comm_resource_config.qos.value()), 7U);
}

TEST_F(HixlOptionsUTest, ParseConfigQosInValidMin) {
  std::map<ge::AscendString, ge::AscendString> options;
  std::string json_str = R"({"comm_resource_config.qos": -1})";
  options[ge::AscendString(hixl::OPTION_GLOBAL_RESOURCE_CONFIG)] = ge::AscendString(json_str.c_str());

  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseConfigQosInValidMax) {
  std::map<ge::AscendString, ge::AscendString> options;
  std::string json_str = R"({"comm_resource_config.qos": 8})";
  options[ge::AscendString(hixl::OPTION_GLOBAL_RESOURCE_CONFIG)] = ge::AscendString(json_str.c_str());

  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseConfigQosInValidInt8) {
  std::map<ge::AscendString, ge::AscendString> options;
  std::string json_str = R"({"comm_resource_config.qos": 8888})";
  options[ge::AscendString(hixl::OPTION_GLOBAL_RESOURCE_CONFIG)] = ge::AscendString(json_str.c_str());

  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseConfigQosInValidPartString) {
  std::map<ge::AscendString, ge::AscendString> options;
  std::string json_str = R"({"comm_resource_config.qos": "0invalid"})";
  options[ge::AscendString(hixl::OPTION_GLOBAL_RESOURCE_CONFIG)] = ge::AscendString(json_str.c_str());

  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseConfigQosInValidAllString) {
  std::map<ge::AscendString, ge::AscendString> options;
  std::string json_str = R"({"comm_resource_config.qos": "invalid"})";
  options[ge::AscendString(hixl::OPTION_GLOBAL_RESOURCE_CONFIG)] = ge::AscendString(json_str.c_str());

  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseLocalCommResFromFilePath) {
  const std::string content = R"({"version":"1.3","net_instance_id":"from_file"})";
  const std::string file_path = test::CreateTempFileWithContent("/tmp/hixl_lcr_XXXXXX", content);
  ASSERT_FALSE(file_path.empty());

  const std::string grc = std::string(R"({"local_comm_res_path":")") + file_path + "\"}";
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(grc.c_str());
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.LocalCommRes().has_value());
  EXPECT_EQ(*result.LocalCommRes(), content);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  ASSERT_TRUE(result.GlobalResourceCfg()->local_comm_res_path.has_value());
  EXPECT_EQ(*result.GlobalResourceCfg()->local_comm_res_path, file_path);
  unlink(file_path.c_str());
}

TEST_F(HixlOptionsUTest, ParseLocalCommResOptionTakesPrecedenceOverFilePath) {
  const std::string option_content = R"({"version":"1.3","net_instance_id":"from_option"})";
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_LOCAL_COMM_RES] = AscendString(option_content.c_str());
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"local_comm_res_path":"/tmp/hixl_lcr_ignored.json"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.LocalCommRes().has_value());
  EXPECT_EQ(*result.LocalCommRes(), option_content);
}

TEST_F(HixlOptionsUTest, ParseEmptyLocalCommResOptionFromFilePath) {
  const std::string content = R"({"version":"1.3","net_instance_id":"from_file"})";
  const std::string file_path = test::CreateTempFileWithContent("/tmp/hixl_lcr_XXXXXX", content);
  ASSERT_FALSE(file_path.empty());

  const std::string grc = std::string(R"({"local_comm_res_path":")") + file_path + "\"}";
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_LOCAL_COMM_RES] = "";
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(grc.c_str());
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.LocalCommRes().has_value());
  EXPECT_EQ(*result.LocalCommRes(), content);
  unlink(file_path.c_str());
}

TEST_F(HixlOptionsUTest, ParseAdxlLocalCommResOptionTakesPrecedenceOverFilePath) {
  const std::string option_content = R"({"version":"1.3","net_instance_id":"from_adxl_option"})";
  std::map<AscendString, AscendString> options;
  options[adxl::OPTION_LOCAL_COMM_RES] = AscendString(option_content.c_str());
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"local_comm_res_path":"/tmp/hixl_lcr_ignored.json"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.LocalCommRes().has_value());
  EXPECT_EQ(*result.LocalCommRes(), option_content);
}

TEST_F(HixlOptionsUTest, ParseLocalCommResFilePathNotExistInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"local_comm_res_path":"/tmp/hixl_lcr_not_exist_12345.json"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseLocalCommResFilePathEmptyInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"local_comm_res_path":""})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseTopoFilePathSuccess) {
  const std::string content = R"({"version":"2.0","peer_count":8,"edge_list":[{}]})";
  const std::string file_path = test::CreateTempFileWithContent("/tmp/hixl_topo_XXXXXX", content);
  ASSERT_FALSE(file_path.empty());

  const std::string grc = std::string(R"({"topo_file_path":")") + file_path + "\"}";
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(grc.c_str());
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.TopoFilePath().has_value());
  EXPECT_EQ(*result.TopoFilePath(), file_path);
  unlink(file_path.c_str());
}

TEST_F(HixlOptionsUTest, ParseTopoFilePathMissingIsUnset) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.listen_port":26666})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  EXPECT_FALSE(result.TopoFilePath().has_value());
}

TEST_F(HixlOptionsUTest, ParseTopoFilePathEmptyIsUnset) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"topo_file_path":""})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  EXPECT_FALSE(result.TopoFilePath().has_value());
}

TEST_F(HixlOptionsUTest, ParseTopoFilePathTypeInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"topo_file_path":123})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseTopoFilePathNotExistInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"topo_file_path":"/tmp/hixl_topo_not_exist_12345.json"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseTopoFilePathDirectoryInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"topo_file_path":"/tmp"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseTopoFilePathFifoInvalid) {
  const std::string fifo_path = test::CreateTempFileWithContent("/tmp/hixl_topo_fifo_XXXXXX", "");
  ASSERT_FALSE(fifo_path.empty());
  ASSERT_EQ(unlink(fifo_path.c_str()), 0);
  ASSERT_EQ(mkfifo(fifo_path.c_str(), S_IRUSR | S_IWUSR), 0);

  const std::string grc = std::string(R"({"topo_file_path":")") + fifo_path + "\"}";
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(grc.c_str());
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
  unlink(fifo_path.c_str());
}

TEST_F(HixlOptionsUTest, ParseTopoFilePathEmptyFileInvalid) {
  const std::string file_path = test::CreateTempFileWithContent("/tmp/hixl_topo_empty_XXXXXX", "");
  ASSERT_FALSE(file_path.empty());

  const std::string grc = std::string(R"({"topo_file_path":")") + file_path + "\"}";
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(grc.c_str());
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
  unlink(file_path.c_str());
}

TEST_F(HixlOptionsUTest, ParseTopoFilePathOversizedFileInvalid) {
  constexpr off_t kOversizedFileSize = 1024U * 1024U + 1U;
  const std::string file_path = test::CreateTempFileWithContent("/tmp/hixl_topo_large_XXXXXX", "");
  ASSERT_FALSE(file_path.empty());
  ASSERT_EQ(truncate(file_path.c_str(), kOversizedFileSize), 0);

  const std::string grc = std::string(R"({"topo_file_path":")") + file_path + "\"}";
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(grc.c_str());
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
  unlink(file_path.c_str());
}

TEST_F(HixlOptionsUTest, ParseTopoFilePathSkippedWhenEndpointListProvided) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_LOCAL_COMM_RES] =
      R"({"version":"1.3","net_instance_id":"superpod_0","endpoint_list":[{"protocol":"ub_ctp","comm_id":"eid0","placement":"device"}]})";
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"topo_file_path":"/tmp/hixl_topo_not_exist_skip.json"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.TopoFilePath().has_value());
  EXPECT_EQ(*result.TopoFilePath(), "/tmp/hixl_topo_not_exist_skip.json");
}

TEST_F(HixlOptionsUTest, ParseNicTopoPathSuccess) {
  const std::string content = R"({"npu:0":[["mlx0"],[]]})";
  const std::string file_path = test::CreateTempFileWithContent("/tmp/hixl_nic_topo_XXXXXX", content);
  ASSERT_FALSE(file_path.empty());

  const std::string grc = std::string(R"({"comm_resource_config.nic_topo_path":")") + file_path + "\"}";
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(grc.c_str());
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.NicTopoPath().has_value());
  EXPECT_EQ(*result.NicTopoPath(), file_path);
  unlink(file_path.c_str());
}

TEST_F(HixlOptionsUTest, ParseNicTopoPathEmptyIsUnset) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"comm_resource_config.nic_topo_path":""})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  EXPECT_FALSE(result.NicTopoPath().has_value());
}

TEST_F(HixlOptionsUTest, ParseNicTopoPathNotExistInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] =
      R"({"comm_resource_config.nic_topo_path":"/tmp/hixl_nic_topo_not_exist_12345.json"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseNicTopoPathDoesNotCheckJsonContent) {
  const std::string file_path = test::CreateTempFileWithContent("/tmp/hixl_nic_topo_XXXXXX", "not-json");
  ASSERT_FALSE(file_path.empty());
  const std::string grc = std::string(R"({"comm_resource_config.nic_topo_path":")") + file_path + "\"}";
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(grc.c_str());
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.NicTopoPath().has_value());
  EXPECT_EQ(*result.NicTopoPath(), file_path);
  unlink(file_path.c_str());
}

TEST_F(HixlOptionsUTest, ParseNicTopoPathSkippedWhenEndpointListProvided) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_LOCAL_COMM_RES] =
      R"({"version":"1.3","net_instance_id":"superpod_0","endpoint_list":[{"protocol":"ub_ctp","comm_id":"eid0","placement":"device"}]})";
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] =
      R"({"comm_resource_config.nic_topo_path":"/tmp/hixl_nic_topo_not_exist_skip.json"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.NicTopoPath().has_value());
  EXPECT_EQ(*result.NicTopoPath(), "/tmp/hixl_nic_topo_not_exist_skip.json");
}

TEST_F(HixlOptionsUTest, ParseTopoFilePathSkippedWhenEndpointListProvidedViaFile) {
  const std::string lcr =
      R"({"version":"1.3","net_instance_id":"superpod_0","endpoint_list":[{"protocol":"ub_ctp","comm_id":"eid0","placement":"device"}]})";
  const std::string lcr_path = test::CreateTempFileWithContent("/tmp/hixl_lcr_XXXXXX", lcr);
  ASSERT_FALSE(lcr_path.empty());

  const std::string grc = std::string(R"({"local_comm_res_path":")") + lcr_path +
                          R"(","topo_file_path":"/tmp/hixl_topo_not_exist_skip.json"})";
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(grc.c_str());
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.TopoFilePath().has_value());
  EXPECT_EQ(*result.TopoFilePath(), "/tmp/hixl_topo_not_exist_skip.json");
  ASSERT_TRUE(result.LocalCommRes().has_value());
  EXPECT_EQ(*result.LocalCommRes(), lcr);
  unlink(lcr_path.c_str());
}

TEST_F(HixlOptionsUTest, ParseLocalCommResFilePathTypeInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"local_comm_res_path":123})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseLocalCommResDirectoryPathInvalid) {
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = R"({"local_comm_res_path":"/tmp"})";
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseLocalCommResFifoPathInvalid) {
  const std::string fifo_path = test::CreateTempFileWithContent("/tmp/hixl_lcr_fifo_XXXXXX", "");
  ASSERT_FALSE(fifo_path.empty());
  ASSERT_EQ(unlink(fifo_path.c_str()), 0);
  ASSERT_EQ(mkfifo(fifo_path.c_str(), S_IRUSR | S_IWUSR), 0);

  const std::string grc = std::string(R"({"local_comm_res_path":")") + fifo_path + "\"}";
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(grc.c_str());
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
  unlink(fifo_path.c_str());
}

TEST_F(HixlOptionsUTest, ParseLocalCommResEmptyFileInvalid) {
  const std::string file_path = test::CreateTempFileWithContent("/tmp/hixl_lcr_empty_XXXXXX", "");
  ASSERT_FALSE(file_path.empty());

  const std::string grc = std::string(R"({"local_comm_res_path":")") + file_path + "\"}";
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(grc.c_str());
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
  unlink(file_path.c_str());
}

TEST_F(HixlOptionsUTest, ParseLocalCommResOversizedFileInvalid) {
  constexpr off_t kOversizedFileSize = 1024U * 1024U + 1U;
  const std::string file_path = test::CreateTempFileWithContent("/tmp/hixl_lcr_large_XXXXXX", "");
  ASSERT_FALSE(file_path.empty());
  ASSERT_EQ(truncate(file_path.c_str(), kOversizedFileSize), 0);

  const std::string grc = std::string(R"({"local_comm_res_path":")") + file_path + "\"}";
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(grc.c_str());
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
  unlink(file_path.c_str());
}

namespace {
constexpr const char *kTestCertFile = "/tmp/cert.pem";
constexpr const char *kTestCaFile = "/tmp/ca.pem";

std::string TestKeyPem() {
  return std::string("-----BEGIN PRIVATE") + " KEY-----\nMIIB\n-----END PRIVATE" + " KEY-----\n";
}

std::string TestRsaKeyPem() {
  return std::string("-----BEGIN RSA PRIVATE") + " KEY-----\nMIIB\n-----END RSA PRIVATE" + " KEY-----\n";
}

std::string TestEcKeyPem() {
  return std::string("-----BEGIN EC PRIVATE") + " KEY-----\nMIIB\n-----END EC PRIVATE" + " KEY-----\n";
}
}  // namespace

TEST_F(HixlOptionsUTest, ParseTlsConfigKeyPem) {
  const nlohmann::json json{{"tls_config.cert_file", kTestCertFile},
                            {"tls_config.ca_file", kTestCaFile},
                            {"tls_config.key_pem", TestKeyPem()}};
  const std::string text = json.dump();
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(text.c_str());
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  EXPECT_TRUE(result.GlobalResourceCfg()->tls_config.Enabled());
  EXPECT_EQ(result.GlobalResourceCfg()->tls_config.cert_file, kTestCertFile);
  EXPECT_EQ(result.GlobalResourceCfg()->tls_config.ca_file, kTestCaFile);
  EXPECT_EQ(result.GlobalResourceCfg()->tls_config.key_pem, TestKeyPem());
  EXPECT_EQ(result.GlobalResourceCfg()->tls_config.key_fingerprint.size(), 64U);
}

TEST_F(HixlOptionsUTest, ParseTlsConfigAcceptsTraditionalPrivateKeyHeaders) {
  for (const auto &key : {TestRsaKeyPem(), TestEcKeyPem()}) {
    const nlohmann::json json{
        {"tls_config.cert_file", kTestCertFile}, {"tls_config.ca_file", kTestCaFile}, {"tls_config.key_pem", key}};
    const std::string text = json.dump();
    std::map<AscendString, AscendString> options;
    options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(text.c_str());
    HixlOptions result;
    EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  }
}

TEST_F(HixlOptionsUTest, ParseTlsConfigMissingCaRejected) {
  const nlohmann::json json{{"tls_config.cert_file", kTestCertFile}, {"tls_config.key_pem", TestKeyPem()}};
  const std::string text = json.dump();
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(text.c_str());
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseTlsConfigMissingKeyPemRejected) {
  const nlohmann::json json{{"tls_config.cert_file", kTestCertFile}, {"tls_config.ca_file", kTestCaFile}};
  const std::string text = json.dump();
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(text.c_str());
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID);
}

TEST_F(HixlOptionsUTest, ParseTlsConfigIgnoresDeprecatedFields) {
  const nlohmann::json json{{"tls_config.cert_file", kTestCertFile}, {"tls_config.ca_file", kTestCaFile},
                            {"tls_config.key_pem", TestKeyPem()},    {"tls_config.key_file", "/tmp/key.pem"},
                            {"tls_config.verify_peer", false},       {"tls_config.enable_cert_refresh", true}};
  const std::string text = json.dump();
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(text.c_str());
  HixlOptions result;
  EXPECT_EQ(HixlOptions::Parse(options, result), SUCCESS);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigSanitizesRawKeyPem) {
  const nlohmann::json json{{"comm_resource_config.listen_port", 1234},
                            {"tls_config.cert_file", kTestCertFile},
                            {"tls_config.ca_file", kTestCaFile},
                            {"tls_config.key_pem", TestKeyPem()}};
  const std::string text = json.dump();
  std::map<AscendString, AscendString> options;
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = AscendString(text.c_str());
  HixlOptions result;
  ASSERT_EQ(HixlOptions::Parse(options, result), SUCCESS);
  const std::string raw = result.RawOptions().at(hixl::OPTION_GLOBAL_RESOURCE_CONFIG).GetString();
  EXPECT_EQ(raw.find("key_pem"), std::string::npos);
  EXPECT_NE(raw.find("cert_file"), std::string::npos);
  EXPECT_NE(raw.find("ca_file"), std::string::npos);
  ASSERT_TRUE(result.GlobalResourceCfg().has_value());
  EXPECT_FALSE(result.GlobalResourceCfg()->tls_config.key_pem.empty());
  result.WipeTlsKey();
  EXPECT_TRUE(result.GlobalResourceCfg()->tls_config.key_pem.empty());
  EXPECT_EQ(result.RawOptions().find(hixl::OPTION_GLOBAL_RESOURCE_CONFIG), result.RawOptions().end());
}

TEST_F(HixlOptionsUTest, GlobalConfigWipeTlsKey) {
  const nlohmann::json json{{"tls_config.cert_file", kTestCertFile},
                            {"tls_config.ca_file", kTestCaFile},
                            {"tls_config.key_pem", TestKeyPem()}};
  const std::string text = json.dump();
  GlobalConfig cfg;
  ASSERT_EQ(GlobalConfig::Parse(text.c_str(), cfg), SUCCESS);
  EXPECT_FALSE(cfg.TlsCfg().key_pem.empty());
  cfg.WipeTlsKey();
  EXPECT_TRUE(cfg.TlsCfg().key_pem.empty());
}

TEST_F(HixlOptionsUTest, ParseRedactsKeyPemInOptionLog) {
  const nlohmann::json json{{"tls_config.cert_file", kTestCertFile},
                            {"tls_config.ca_file", kTestCaFile},
                            {"tls_config.key_pem", TestKeyPem()}};
  const std::string text = json.dump();
  auto capture = std::make_shared<llm::LogCaptureStub>();
  capture->SetLevelInfo();
  llm::SlogStub::SetInstance(capture);
  HixlOptions result;
  const Status ret = HixlOptions::Parse({{hixl::OPTION_GLOBAL_RESOURCE_CONFIG, text.c_str()}}, result);
  llm::SlogStub::SetInstance(nullptr);
  EXPECT_EQ(ret, SUCCESS);
  bool redacted = false;
  for (const auto &line : capture->GetCapturedLogs()) {
    EXPECT_EQ(line.find("MIIB"), std::string::npos);
    EXPECT_EQ(line.find("PRIVATE KEY"), std::string::npos);
    if (line.find("<redacted>") != std::string::npos) {
      redacted = true;
    }
  }
  EXPECT_TRUE(redacted);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigErrorDoesNotLogInput) {
  std::string text = R"({"tls_config.key_pem":"-----BEGIN CERTIFICATE-----)";
  text += "\nMIIB\n";
  text += R"("})";
  auto capture = std::make_shared<llm::LogCaptureStub>();
  capture->SetLevelInfo();
  llm::SlogStub::SetInstance(capture);
  HixlOptions result;
  const Status ret = HixlOptions::Parse({{hixl::OPTION_GLOBAL_RESOURCE_CONFIG, text.c_str()}}, result);
  llm::SlogStub::SetInstance(nullptr);
  EXPECT_EQ(ret, PARAM_INVALID);
  for (const auto &line : capture->GetCapturedLogs()) {
    EXPECT_EQ(line.find("MIIB"), std::string::npos);
    EXPECT_EQ(line.find("BEGIN"), std::string::npos);
  }
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigRoceFieldsAndRoundTrip) {
  for (const char *json : {
           R"({"roce_config.retry_cnt":1,"roce_config.timeout":5})",
           R"({"roce_config.retry_cnt":"7","roce_config.timeout":"20"})",
       }) {
    std::map<AscendString, AscendString> options{{OPTION_GLOBAL_RESOURCE_CONFIG, json}};
    HixlOptions result;
    ASSERT_EQ(HixlOptions::Parse(options, result), SUCCESS) << json;
    ASSERT_TRUE(result.GlobalResourceCfg().has_value());
    const auto cfg = *result.GlobalResourceCfg();
    ASSERT_TRUE(cfg.comm_resource_config.roce_retry_cnt.has_value());
    ASSERT_TRUE(cfg.comm_resource_config.roce_timeout.has_value());

    GlobalConfig client_cfg;
    GlobalConfig server_cfg;
    ASSERT_EQ(GlobalConfig::Parse(SerializeGlobalResourceConfigForClient(cfg, {}, {}).c_str(), client_cfg,
                                  GlobalConfig::ParseTarget::kClient),
              SUCCESS);
    ASSERT_EQ(GlobalConfig::Parse(SerializeGlobalResourceConfigForServer(cfg).c_str(), server_cfg,
                                  GlobalConfig::ParseTarget::kServer),
              SUCCESS);
    EXPECT_EQ(client_cfg.RoceRetryCnt(), cfg.comm_resource_config.roce_retry_cnt);
    EXPECT_EQ(client_cfg.RoceTimeout(), cfg.comm_resource_config.roce_timeout);
    EXPECT_EQ(server_cfg.RoceRetryCnt(), cfg.comm_resource_config.roce_retry_cnt);
    EXPECT_EQ(server_cfg.RoceTimeout(), cfg.comm_resource_config.roce_timeout);
  }

  // Unconfigured roce_config.retry_cnt / timeout are omitted from serialized configs.
  GlobalResourceConfig default_cfg{};
  const std::string client_json = SerializeGlobalResourceConfigForClient(default_cfg, {}, {});
  const std::string server_json = SerializeGlobalResourceConfigForServer(default_cfg);
  EXPECT_EQ(client_json.find(kGlobalResCfgRoceRetryCnt), std::string::npos);
  EXPECT_EQ(client_json.find(kGlobalResCfgRoceTimeout), std::string::npos);
  EXPECT_EQ(server_json.find(kGlobalResCfgRoceRetryCnt), std::string::npos);
  EXPECT_EQ(server_json.find(kGlobalResCfgRoceTimeout), std::string::npos);
}

TEST_F(HixlOptionsUTest, ParseGlobalResourceConfigRoceRejectsInvalidValues) {
  for (const char *json : {
           R"({"roce_config.retry_cnt":0})",
           R"({"roce_config.retry_cnt":8})",
           R"({"roce_config.retry_cnt":-1})",
           R"({"roce_config.retry_cnt":"invalid"})",
           R"({"roce_config.retry_cnt":false})",
           R"({"roce_config.timeout":0})",
           R"({"roce_config.timeout":4})",
           R"({"roce_config.timeout":21})",
           R"({"roce_config.timeout":-1})",
           R"({"roce_config.timeout":"invalid"})",
           R"({"roce_config.timeout":null})",
       }) {
    std::map<AscendString, AscendString> options{{OPTION_GLOBAL_RESOURCE_CONFIG, json}};
    HixlOptions result;
    EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID) << json;
    GlobalConfig cfg;
    EXPECT_EQ(GlobalConfig::Parse(json, cfg, GlobalConfig::ParseTarget::kClient), PARAM_INVALID) << json;
  }
}
// ==================== connect_config.listen_info / connect_config.timeout ====================

TEST_F(HixlOptionsUTest, ParseListenInfo) {
  // IPv4, IPv6 and both boundary ports
  for (const char *listen_info : {"10.0.0.12:38521", "[fd00::1]:38521", "10.0.0.12:1", "10.0.0.12:65535"}) {
    std::map<AscendString, AscendString> options;
    const std::string config = std::string(R"({"connect_config.listen_info":")") + listen_info + R"("})";
    options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = config.c_str();
    HixlOptions result;
    ASSERT_EQ(HixlOptions::Parse(options, result), SUCCESS) << listen_info;
    ASSERT_TRUE(result.GlobalResourceCfg().has_value());
    ASSERT_TRUE(result.GlobalResourceCfg()->listen_info.has_value());
    EXPECT_EQ(*result.GlobalResourceCfg()->listen_info, listen_info);
  }
  // port 0, missing port, port out of range, non-string
  for (const char *json : {
           R"({"connect_config.listen_info":"10.0.0.12:0"})",
           R"({"connect_config.listen_info":"10.0.0.12"})",
           R"({"connect_config.listen_info":"10.0.0.12:65536"})",
           R"({"connect_config.listen_info":123})",
       }) {
    std::map<AscendString, AscendString> options{{hixl::OPTION_GLOBAL_RESOURCE_CONFIG, json}};
    HixlOptions result;
    EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID) << json;
  }
}

TEST_F(HixlOptionsUTest, ParseConnectTimeout) {
  // integer, numeric string, and both boundaries in either form
  const std::vector<std::pair<const char *, int32_t>> cases{
      {"5000", 5000}, {R"("6000")", 6000}, {"1", 1}, {"3600000", 3600000}, {R"("1")", 1}, {R"("3600000")", 3600000}};
  for (const auto &value : cases) {
    std::map<AscendString, AscendString> options;
    const std::string config = std::string(R"({"connect_config.timeout":)") + value.first + "}";
    options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] = config.c_str();
    HixlOptions result;
    ASSERT_EQ(HixlOptions::Parse(options, result), SUCCESS) << value.first;
    ASSERT_TRUE(result.GlobalResourceCfg()->connect_timeout_ms.has_value());
    EXPECT_EQ(*result.GlobalResourceCfg()->connect_timeout_ms, value.second) << value.first;
  }
  // zero, negative, out of range, non-numeric string, float, bool
  for (const char *json : {
           R"({"connect_config.timeout":0})",
           R"({"connect_config.timeout":-100})",
           R"({"connect_config.timeout":3600001})",
           R"({"connect_config.timeout":"abc"})",
           R"({"connect_config.timeout":3.5})",
           R"({"connect_config.timeout":true})",
       }) {
    std::map<AscendString, AscendString> options{{hixl::OPTION_GLOBAL_RESOURCE_CONFIG, json}};
    HixlOptions result;
    EXPECT_EQ(HixlOptions::Parse(options, result), PARAM_INVALID) << json;
  }
}

TEST_F(HixlOptionsUTest, ParseConnectConfigAbsentAndPresent) {
  // Neither key configured: both stay unset
  std::map<AscendString, AscendString> options{{hixl::OPTION_GLOBAL_RESOURCE_CONFIG, R"({"fabric_memory":{}})"}};
  HixlOptions absent;
  ASSERT_EQ(HixlOptions::Parse(options, absent), SUCCESS);
  ASSERT_TRUE(absent.GlobalResourceCfg().has_value());
  EXPECT_FALSE(absent.GlobalResourceCfg()->listen_info.has_value());
  EXPECT_FALSE(absent.GlobalResourceCfg()->connect_timeout_ms.has_value());

  // Both configured: both are filled
  options[hixl::OPTION_GLOBAL_RESOURCE_CONFIG] =
      R"({"connect_config.listen_info":"10.0.0.12:38521","connect_config.timeout":5000})";
  HixlOptions present;
  ASSERT_EQ(HixlOptions::Parse(options, present), SUCCESS);
  EXPECT_EQ(*present.GlobalResourceCfg()->listen_info, "10.0.0.12:38521");
  EXPECT_EQ(*present.GlobalResourceCfg()->connect_timeout_ms, 5000);
}
}  // namespace hixl

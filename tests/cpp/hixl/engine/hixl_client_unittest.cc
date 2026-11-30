/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <algorithm>
#include <memory>
#include <vector>
#include <map>
#include <cstdint>
#include <cstdlib>
#include <thread>
#include <chrono>
#include <fstream>
#include <cstdio>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/timerfd.h>
#include <unistd.h>
#include <gtest/gtest.h>
#include <gmock/gmock.h>

#include "depends/ctrl_msg_test_helper.h"

#include "cs/hixl_cs.h"
#include "cs/hixl_cs_client.h"
#include "cs/hcomm_host_channel.h"
#include "engine/endpoint_test_utils.h"
#define private public
#include "engine/hixl_client.h"
#include "engine/direct_client_handler.h"
#include "engine/direct_multi_channel_handler.h"
#include "engine/ub_client_handler.h"
#include "engine/ub_multi_channel_handler.h"
#undef private
#include "engine/client_handler_factory.h"
#include "engine/endpoint_generator/endpoint_generator.h"
#include "engine/endpoint_matcher.h"
#include "common/hixl_inner_types.h"
#include "profiling/prof_reporter.h"
#include "depends/ascendcl/src/ascendcl_stub.h"
#include "depends/mmpa/src/mmpa_stub.h"
#include "depends/sys_api/src/sys_api_wrap.h"
#include "depends/runtime/src/runtime_stub.h"
#include "depends/slog/src/slog_stub.h"
#include "engine/test_mmpa_utils.h"
#include "common/hixl_utils.h"
#include "common/ctrl_msg_plugin.h"
#include "common/segment.h"

using namespace ::testing;

namespace hixl {
static constexpr uint32_t kServerPort = 26380;
static constexpr uint32_t kBackLog = 1024U;
static constexpr uint32_t kDefaultTimeoutMs = 5000;
static constexpr uint32_t kShortMs = 1;
static constexpr uint32_t kMilliSeconds1 = 1;
static constexpr uint32_t kSleepMs = 10;
static constexpr uint32_t kSleepLongTimeMs = 30000;
static constexpr uint32_t kCaptureLogTimeoutMs = 1000U;
static constexpr uint32_t kMemNum = 100U;
static constexpr uint32_t kNum1 = 1;
static constexpr uint32_t kNum2 = 2;
static constexpr uint32_t default_list_num = 2;
static constexpr uint32_t list_num_4ub = 4;
static constexpr uint8_t kDefaultRdmaTc = 132;
static constexpr uint8_t kDefaultRdmaSl = 4;
static std::vector<uint32_t> kLocalMems(kMemNum, kNum1);
static std::vector<uint32_t> kRemoteMems(kMemNum, kNum2);

namespace {
uint32_t g_client_destroy_count = 0U;
}

extern "C" HixlStatus __real_HixlCSClientDestroy(HixlClientHandle client_handle);
extern "C" HixlStatus __wrap_HixlCSClientDestroy(HixlClientHandle client_handle) {
  ++g_client_destroy_count;
  return __real_HixlCSClientDestroy(client_handle);
}

enum class MockHixlServerMode : uint32_t {
  k4UbNormal = 0,
  k2UbNormal,
  // GetEndpointInfoResp 相关异常
  kGetEndpointInfoResp_BadMagic,
  kGetEndpointInfoResp_BadMsgType,
  kGetEndpointInfoResp_BadBodySizeTooSmall,  // body_size <= sizeof(CtrlMsgType)
  kGetEndpointInfoResp_BadJson,
  kGetEndpointInfoResp_JsonIsNotArray,
  kGetEndpointInfoResp_MissingField,
};
// server 内存信息
static CommMem default_remote_mem_list[] = {{COMM_MEM_TYPE_HOST, &kRemoteMems[0], sizeof(uint32_t)},
                                            {COMM_MEM_TYPE_DEVICE, &kRemoteMems[2], sizeof(uint32_t)}};
static CommMem remote_mem_list_4ub[] = {{COMM_MEM_TYPE_HOST, &kRemoteMems[0], sizeof(uint32_t)},
                                        {COMM_MEM_TYPE_DEVICE, &kRemoteMems[2], sizeof(uint32_t)},
                                        {COMM_MEM_TYPE_HOST, &kRemoteMems[4], sizeof(uint32_t)},
                                        {COMM_MEM_TYPE_DEVICE, &kRemoteMems[6], sizeof(uint32_t)}};
// client 内存信息
static CommMem default_local_mem_list[] = {{COMM_MEM_TYPE_HOST, &kLocalMems[0], sizeof(uint32_t)},
                                           {COMM_MEM_TYPE_DEVICE, &kLocalMems[2], sizeof(uint32_t)}};
static CommMem local_mem_list_4ub[] = {{COMM_MEM_TYPE_DEVICE, &kLocalMems[0], sizeof(uint32_t)},
                                       {COMM_MEM_TYPE_DEVICE, &kLocalMems[2], sizeof(uint32_t)},
                                       {COMM_MEM_TYPE_HOST, &kLocalMems[4], sizeof(uint32_t)},
                                       {COMM_MEM_TYPE_HOST, &kLocalMems[6], sizeof(uint32_t)}};

class MockHixlServer {
 public:
  MockHixlServer() : mode_(MockHixlServerMode::k4UbNormal) {}
  ~MockHixlServer() {
    DestroyServerAndUnreg();
  }
  void SetMode(MockHixlServerMode m) {
    mode_ = m;
  }

  Status CreateServer(const std::vector<EndpointConfig> &remote_endpoint_list) {
    HixlServerConfig config{};
    std::vector<EndpointDesc> endpointInfoList;
    for (const auto &ep : remote_endpoint_list) {
      EndpointDesc endpointInfo;
      EndpointGenerator::ConvertToEndpointDesc(ep, endpointInfo);
      endpointInfoList.push_back(endpointInfo);
    }
    HixlServerDesc server_desc{};
    server_desc.server_ip = "127.0.0.1";
    server_desc.server_port = kServerPort;
    server_desc.endpoint_list = endpointInfoList.data();
    server_desc.endpoint_list_num = static_cast<uint32_t>(endpointInfoList.size());
    HixlStatus ret = HixlCSServerCreate(&server_desc, &config, &server_handle_);
    if (ret != HIXL_SUCCESS) {
      std::cerr << "Failed to create CsServer" << std::endl;
      return FAILED;
    }
    std::cout << "success to create CsServer" << std::endl;
    return SUCCESS;
  }

  void RegMem(CommMem *mem_list, size_t size) {
    for (size_t i = 0; i < size; ++i) {
      MemHandle mem_handle = nullptr;
      HixlStatus ret = HixlCSServerRegMem(server_handle_, std::to_string(i).c_str(), &mem_list[i], &mem_handle);
      if (ret != HIXL_SUCCESS) {
        std::cerr << "CsServer failed to RegMem" << std::endl;
        return;
      }
      mem_handles_.emplace_back(mem_handle);
      // 跟踪已注册内存信息，用于构建端点响应中的 mem_info 字段
      MemInfo info;
      info.type = (mem_list[i].type == COMM_MEM_TYPE_DEVICE) ? MEM_DEVICE : MEM_HOST;
      info.addr = reinterpret_cast<uintptr_t>(mem_list[i].addr);
      info.size = mem_list[i].size;
      registered_mem_.push_back(info);
    }
  }

  Status SetEndpointResponse(const std::vector<EndpointConfig> &endpoints) {
    return EndpointGenerator::SerializeEndpointConfigList(endpoints, endpoint_response_);
  }

  void ListenServer() {
    MsgProcessor send_endpoint_cb = [this](const CtrlMsgPluginPtr &connection, const char *msg,
                                           uint64_t msg_len) -> Status {
      (void)msg;
      (void)msg_len;
      connection_ = connection;
      SendResponse();
      return SUCCESS;
    };
    HixlStatus ret = HixlCSServerRegProc(server_handle_, CtrlMsgType::kGetEndpointInfoReq, send_endpoint_cb);
    if (ret != HIXL_SUCCESS) {
      std::cerr << "Failed to reg endpoint proc CsServer" << std::endl;
      return;
    }

    MsgProcessor send_mem_info_cb = [this](const CtrlMsgPluginPtr &connection, const char *msg,
                                           uint64_t msg_len) -> Status {
      (void)msg;
      (void)msg_len;
      connection_ = connection;
      SendMemInfoResponse();
      return SUCCESS;
    };
    ret = HixlCSServerRegProc(server_handle_, CtrlMsgType::kGetMemInfoReq, send_mem_info_cb);
    if (ret != HIXL_SUCCESS) {
      std::cerr << "Failed to reg mem info proc CsServer" << std::endl;
      return;
    }

    ret = HixlCSServerListen(server_handle_, kBackLog);
    if (ret != HIXL_SUCCESS) {
      std::cerr << "Failed to listen CsServer" << std::endl;
      return;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(kSleepMs));
  }

  void DestroyServerAndUnreg() {
    if (server_handle_ == nullptr) {
      return;
    }

    for (auto mem_handle : mem_handles_) {
      HixlStatus ret = HixlCSServerUnregMem(server_handle_, mem_handle);
      if (ret != HIXL_SUCCESS) {
        std::cerr << "CsServer failed to UnregMem" << std::endl;
        return;
      }
    }
    // 清空内存句柄列表
    mem_handles_.clear();

    // 销毁服务器
    HixlStatus ret = HixlCSServerDestroy(server_handle_);
    server_handle_ = nullptr;
    if (ret != HIXL_SUCCESS) {
      std::cerr << "CsServer failed to Destroy" << std::endl;
      return;
    }
  }

 private:
  HixlServerHandle server_handle_ = nullptr;
  std::vector<MemHandle> mem_handles_{};
  std::vector<MemInfo> registered_mem_{};
  CtrlMsgPluginPtr connection_;
  MockHixlServerMode mode_;
  std::string endpoint_response_;

  // JSON字符串常量
  static const std::string kErrorJson;
  static const std::string kRoceEndpointJson;
  static const std::string kUbCtpHostEndpointJson;
  static const std::string kUbCtpDeviceEndpointJson;
  static const std::string kUbCtpPlaneAEndpointJson;
  static const std::string kUbCtpPlaneBEndpointJson;
  static const std::string k2UbJson;
  static const std::string k4UbJson;
  static const std::string kNotArrayJson;
  static const std::string kMissingFieldJson;

  // 通用响应发送方法
  void SendResponseImpl(uint32_t magic, CtrlMsgType msg_type, size_t body_size, const std::string &json_content) {
    // 发送头部
    CtrlMsgHeader header{};
    header.magic = magic;
    header.body_size = body_size;
    test::Connection(connection_)->Send(&header, sizeof(header));

    // 发送消息体
    test::Connection(connection_)->Send(&msg_type, sizeof(msg_type));
    if (!json_content.empty()) {
      test::Connection(connection_)->Send(json_content.data(), json_content.size());
    }
  }

  void SendResponse() {
    if (!endpoint_response_.empty()) {
      SendResponseImpl(kMagicNumber, CtrlMsgType::kGetEndpointInfoResp, sizeof(CtrlMsgType) + endpoint_response_.size(),
                       endpoint_response_);
      return;
    }
    switch (mode_) {
      case MockHixlServerMode::k4UbNormal:
        SendResponseImpl(kMagicNumber, CtrlMsgType::kGetEndpointInfoResp, sizeof(CtrlMsgType) + k4UbJson.size(),
                         k4UbJson);
        break;
      case MockHixlServerMode::k2UbNormal:
        SendResponseImpl(kMagicNumber, CtrlMsgType::kGetEndpointInfoResp, sizeof(CtrlMsgType) + k2UbJson.size(),
                         k2UbJson);
        break;
      case MockHixlServerMode::kGetEndpointInfoResp_BadMagic:
        SendResponseImpl(0xDEADBEEF, CtrlMsgType::kGetEndpointInfoResp, sizeof(CtrlMsgType) + k4UbJson.size(),
                         k4UbJson);
        break;
      case MockHixlServerMode::kGetEndpointInfoResp_BadMsgType:
        SendResponseImpl(kMagicNumber, CtrlMsgType::kCreateChannelReq, sizeof(CtrlMsgType) + k4UbJson.size(), k4UbJson);
        break;
      case MockHixlServerMode::kGetEndpointInfoResp_BadBodySizeTooSmall:
        SendResponseImpl(kMagicNumber, CtrlMsgType::kGetEndpointInfoResp, sizeof(CtrlMsgType) - 1, "");
        break;
      case MockHixlServerMode::kGetEndpointInfoResp_BadJson:
        SendResponseImpl(kMagicNumber, CtrlMsgType::kGetEndpointInfoResp, sizeof(CtrlMsgType) + kErrorJson.size(),
                         kErrorJson);
        break;
      case MockHixlServerMode::kGetEndpointInfoResp_JsonIsNotArray:
        SendResponseImpl(kMagicNumber, CtrlMsgType::kGetEndpointInfoResp, sizeof(CtrlMsgType) + kNotArrayJson.size(),
                         kNotArrayJson);
        break;
      case MockHixlServerMode::kGetEndpointInfoResp_MissingField:
        SendResponseImpl(kMagicNumber, CtrlMsgType::kGetEndpointInfoResp,
                         sizeof(CtrlMsgType) + kMissingFieldJson.size(), kMissingFieldJson);
        break;
      default:
        SendResponseImpl(kMagicNumber, CtrlMsgType::kGetEndpointInfoResp, sizeof(CtrlMsgType) + k4UbJson.size(),
                         k4UbJson);
        break;
    }
  }

  void SendMemInfoResponse() {
    std::string mem_info_json = "[";
    for (size_t i = 0; i < registered_mem_.size(); ++i) {
      if (i > 0) mem_info_json += ",";
      mem_info_json += R"({"type":)" + std::to_string(static_cast<int>(registered_mem_[i].type));
      mem_info_json += R"(,"addr":)" + std::to_string(registered_mem_[i].addr);
      mem_info_json += R"(,"size":)" + std::to_string(registered_mem_[i].size);
      mem_info_json += R"(,"share_handle":[0]})";
    }
    mem_info_json += "]";
    SendResponseImpl(kMagicNumber, CtrlMsgType::kGetMemInfoResp, sizeof(CtrlMsgType) + mem_info_json.size(),
                     mem_info_json);
  }
};

const std::string MockHixlServer::kErrorJson = R"({ invalid json )";
const std::string MockHixlServer::kRoceEndpointJson = R"({
      "protocol": "roce",
      "comm_id": "127.0.0.1",
      "dst_eid": "",
      "plane": "",
      "placement": "host",
      "net_instance_id": "superpod1-1"
    })";

const std::string MockHixlServer::kUbCtpHostEndpointJson = R"({
      "protocol": "ub_ctp",
      "comm_id": "000000000000000000000000c0a80463",
      "dst_eid" : "000000000000000000000000c0a80563",
      "plane": "",
      "placement" : "host",
      "net_instance_id" : "superpod1-1"
    })";

const std::string MockHixlServer::kUbCtpDeviceEndpointJson = R"({
      "protocol": "ub_ctp",
      "comm_id": "000000000000000000000000c0a80663",
      "dst_eid" : "000000000000000000000000c0a80763",
      "plane": "",
      "placement" : "device",
      "net_instance_id" : "superpod1-1",
      "device_info": {
        "phy_device_id": 12,
        "super_device_id": -1,
        "super_pod_id": -1
      }
    })";

const std::string MockHixlServer::kUbCtpPlaneAEndpointJson = R"({
      "protocol": "ub_ctp",
      "comm_id": "000000000000000000000000c0a80063",
      "dst_eid": "",
      "plane" : "plane-a",
      "placement" : "device",
      "net_instance_id" : "superpod1-1",
      "device_info": {
        "phy_device_id": 12,
        "super_device_id": -1,
        "super_pod_id": -1
      }
    })";

const std::string MockHixlServer::kUbCtpPlaneBEndpointJson = R"({
      "protocol": "ub_ctp",
      "comm_id": "000000000000000000000000c0a80163",
      "dst_eid": "",
      "plane" : "plane-b",
      "placement" : "host",
      "net_instance_id" : "superpod1-1"
    })";

// 使用原始字符串字面量构建k2UbJson和k4UbJson
const std::string MockHixlServer::k2UbJson =
    R"([)" + kRoceEndpointJson + R"(,)" + kUbCtpHostEndpointJson + R"(,)" + kUbCtpDeviceEndpointJson + R"(])";

const std::string MockHixlServer::k4UbJson = R"([)" + kRoceEndpointJson + R"(,)" + kUbCtpHostEndpointJson + R"(,)" +
                                             kUbCtpDeviceEndpointJson + R"(,)" + kUbCtpPlaneAEndpointJson + R"(,)" +
                                             kUbCtpPlaneBEndpointJson + R"(])";
const std::string MockHixlServer::kNotArrayJson = R"(
    {
      "protocol": "roce",
      "comm_id": "127.0.0.1",
      "dst_eid": "",
      "plane": "",
      "placement": "device",
      "net_instance_id": "superpod1-1"
    }
  )";
const std::string MockHixlServer::kMissingFieldJson = R"([
    {
      "comm_id": "127.0.0.1",
      "dst_eid": "",
      "plane": "",
      "placement": "device",
      "net_instance_id": "superpod1-1"
    }
  ])";

// Use common KernelJsonMmpaStub from test_mmpa_utils.h
using ClientMmpaStub = hixl::test::KernelJsonMmpaStub;

class HixlClientUTest : public hixl::test::PlainTlsTest {
 protected:
  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(hixl::test::PlainTlsTest::SetUp());
    // TransferPool initialization loads device kernels, so MmpaStub must be ready before Create.
    hixl_test::InstallSysApiHooks(std::make_shared<ClientMmpaStub>());
    ClientConfig config{};
    config.rdma_tc = kDefaultRdmaTc;
    config.rdma_sl = kDefaultRdmaSl;
    server_ = MakeUnique<MockHixlServer>();
    client_ = MakeUnique<HixlClient>("127.0.0.1", kServerPort, config);
  }

  void TearDown() override {
    client_->Finalize();
    server_->DestroyServerAndUnreg();
    hixl_test::ResetSysApiHooks();
  }

  void StartServer(MockHixlServerMode mode) {
    server_->SetMode(mode);
    auto st = server_->CreateServer(Make4UbRemoteEpList());
    ASSERT_EQ(st, SUCCESS) << "Failed to start mock server";
    server_->RegMem(default_remote_mem_list, default_list_num);
    server_->ListenServer();
  }

  void StartServerReg4Ub(MockHixlServerMode mode) {
    server_->SetMode(mode);
    auto st = server_->CreateServer(Make4UbRemoteEpList());
    ASSERT_EQ(st, SUCCESS) << "Failed to start mock server";
    server_->RegMem(remote_mem_list_4ub, list_num_4ub);
    server_->ListenServer();
  }

  std::unique_ptr<HixlClient> client_;
  std::unique_ptr<MockHixlServer> server_;

  EndpointConfig MakeRoceHostLocalEp() {
    EndpointConfig ep{};
    ep.protocol = "roce";
    ep.comm_id = "127.0.0.1";
    ep.placement = "host";
    ep.net_instance_id = "superpod1-1";
    return ep;
  }

  EndpointConfig MakeRoceHostRemoteEp() {
    EndpointConfig ep{};
    ep.protocol = "roce";
    ep.comm_id = "127.0.0.1";
    ep.placement = "host";
    ep.net_instance_id = "superpod1-1";
    return ep;
  }

  EndpointConfig MakeUbHostLocalEp1() {
    EndpointConfig ep{};
    ep.protocol = "ub_ctp";
    ep.comm_id = "000000000000000000000000c0a80563";
    ep.dst_eid = "000000000000000000000000c0a80463";
    ep.placement = "host";
    ep.net_instance_id = "superpod1-1";
    return ep;
  }

  EndpointConfig MakeUbHostRemoteEp1() {
    EndpointConfig ep{};
    ep.protocol = "ub_ctp";
    ep.comm_id = "000000000000000000000000c0a80463";
    ep.dst_eid = "000000000000000000000000c0a80563";
    ep.placement = "host";
    ep.net_instance_id = "superpod1-1";
    return ep;
  }

  EndpointConfig MakeUbHostLocalEp2() {
    EndpointConfig ep{};
    ep.protocol = "ub_ctp";
    ep.comm_id = "000000000000000000000000c0a80763";
    ep.dst_eid = "000000000000000000000000c0a80663";
    ep.placement = "host";
    ep.net_instance_id = "superpod1-1";
    return ep;
  }

  EndpointConfig MakeUbDeviceRemoteEp2() {
    EndpointConfig ep{};
    ep.protocol = "ub_ctp";
    ep.comm_id = "000000000000000000000000c0a80663";
    ep.dst_eid = "000000000000000000000000c0a80763";
    ep.placement = "device";
    ep.net_instance_id = "superpod1-1";
    ep.device_info.phy_device_id = 12;
    return ep;
  }

  EndpointConfig MakeUbDeviceLocalEp3() {
    EndpointConfig ep{};
    ep.protocol = "ub_ctp";
    ep.comm_id = "000000000000000000000000c0a80363";
    ep.plane = "plane-a";
    ep.placement = "device";
    ep.net_instance_id = "superpod1-1";
    ep.device_info.phy_device_id = 12;
    return ep;
  }

  EndpointConfig MakeUbDeviceRemoteEp3() {
    EndpointConfig ep{};
    ep.protocol = "ub_ctp";
    ep.comm_id = "000000000000000000000000c0a80063";
    ep.plane = "plane-a";
    ep.placement = "device";
    ep.net_instance_id = "superpod1-1";
    ep.device_info.phy_device_id = 12;
    return ep;
  }

  EndpointConfig MakeUbDeviceLocalEp4() {
    EndpointConfig ep{};
    ep.protocol = "ub_ctp";
    ep.comm_id = "000000000000000000000000c0a80263";
    ep.plane = "plane-b";
    ep.placement = "device";
    ep.net_instance_id = "superpod1-1";
    ep.device_info.phy_device_id = 12;
    return ep;
  }

  EndpointConfig MakeUbHostRemoteEp4() {
    EndpointConfig ep{};
    ep.protocol = "ub_ctp";
    ep.comm_id = "000000000000000000000000c0a80163";
    ep.plane = "plane-b";
    ep.placement = "host";
    ep.net_instance_id = "superpod1-1";
    return ep;
  }

  EndpointConfig MakeUbDiffNetLocalEp1() {
    EndpointConfig ep{};
    ep.protocol = "ub_ctp";
    ep.comm_id = "000000000000000000000000c0a80563";
    ep.dst_eid = "000000000000000000000000c0a80463";
    ep.placement = "host";
    ep.net_instance_id = "superpod2-2";
    return ep;
  }

  EndpointConfig MakeUbDiffNetLocalEp2() {
    EndpointConfig ep{};
    ep.protocol = "ub_ctp";
    ep.comm_id = "000000000000000000000000c0a80763";
    ep.dst_eid = "000000000000000000000000c0a80663";
    ep.placement = "host";
    ep.net_instance_id = "superpod2-2";
    return ep;
  }

  EndpointConfig MakeRoceDiffNetLocalEp() {
    EndpointConfig ep{};
    ep.protocol = "roce";
    ep.comm_id = "127.0.0.1";
    ep.placement = "host";
    ep.net_instance_id = "superpod2-2";
    return ep;
  }

  std::vector<EndpointConfig> Make4UbRemoteEpList() {
    std::vector<EndpointConfig> ep_list;
    ep_list.push_back(MakeRoceHostRemoteEp());
    ep_list.push_back(MakeUbHostRemoteEp1());
    ep_list.push_back(MakeUbDeviceRemoteEp2());
    ep_list.push_back(MakeUbDeviceRemoteEp3());
    ep_list.push_back(MakeUbHostRemoteEp4());
    return ep_list;
  }

  static MemHandleInfo MakeMemInfo(uint32_t *buf, MemType type) {
    MemHandleInfo info{};
    info.mem_handle = reinterpret_cast<MemHandle>(buf);
    info.mem.addr = reinterpret_cast<uintptr_t>(buf);
    info.mem.len = sizeof(uint32_t);
    info.type = type;
    return info;
  }

  std::vector<MemHandleInfo> MakeMemInfoList() {
    return {MakeMemInfo(&kLocalMems[0], MEM_DEVICE), MakeMemInfo(&kLocalMems[2], MEM_HOST)};
  }

  std::vector<MemHandleInfo> Make4UbMemInfoList() {
    return {MakeMemInfo(&kLocalMems[0], MEM_DEVICE), MakeMemInfo(&kLocalMems[2], MEM_DEVICE),
            MakeMemInfo(&kLocalMems[4], MEM_HOST), MakeMemInfo(&kLocalMems[6], MEM_HOST)};
  }

  void InitializeBadJson(MockHixlServerMode bad_json_mode) {
    StartServer(bad_json_mode);
    std::vector<EndpointConfig> local_endpoint_list;
    local_endpoint_list.push_back(MakeRoceDiffNetLocalEp());
    Status st = client_->Initialize(local_endpoint_list, kDefaultTimeoutMs);
    EXPECT_EQ(st, PARAM_INVALID);
    st = client_->Finalize();
    EXPECT_EQ(st, SUCCESS);
    server_->DestroyServerAndUnreg();
  }

  void SetupTransferTest(bool use_4ub = false, bool is_lazy = false) {
    if (use_4ub) {
      StartServerReg4Ub(MockHixlServerMode::k4UbNormal);
    } else {
      StartServer(MockHixlServerMode::k4UbNormal);
    }

    std::vector<EndpointConfig> local_endpoint_list;
    if (use_4ub) {
      local_endpoint_list.push_back(MakeRoceHostLocalEp());
      local_endpoint_list.push_back(MakeUbHostLocalEp1());
      local_endpoint_list.push_back(MakeUbHostLocalEp2());
      local_endpoint_list.push_back(MakeUbDeviceLocalEp3());
      local_endpoint_list.push_back(MakeUbDeviceLocalEp4());
    } else {
      local_endpoint_list.push_back(MakeRoceDiffNetLocalEp());
    }

    Status st = client_->Initialize(local_endpoint_list, kDefaultTimeoutMs, is_lazy);
    EXPECT_EQ(st, SUCCESS);

    st = client_->RegisterMem(use_4ub ? Make4UbMemInfoList() : MakeMemInfoList());
    EXPECT_EQ(st, SUCCESS);

    st = client_->Connect(kDefaultTimeoutMs);
    EXPECT_EQ(st, SUCCESS);
  }

  void SetupLazyTransferTest(bool use_4ub = true) {
    SetupTransferTest(use_4ub, true);
  }

  // 创建单个传输操作
  TransferOpDesc CreateTransferOp(uint32_t index = 0, uint32_t *local_mem = &kLocalMems[0],
                                  uint32_t *remote_mem = &kRemoteMems[0]) {
    TransferOpDesc op_desc;
    op_desc.local_addr = reinterpret_cast<uintptr_t>(local_mem + index);
    op_desc.remote_addr = reinterpret_cast<uintptr_t>(remote_mem + index);
    op_desc.len = sizeof(uint32_t);
    return op_desc;
  }

  // 创建多个传输操作
  std::vector<TransferOpDesc> CreateTransferOps(size_t count = 1, uint32_t *local_mem = &kLocalMems[0],
                                                uint32_t *remote_mem = &kRemoteMems[0]) {
    std::vector<TransferOpDesc> op_descs;
    for (size_t i = 0; i < count; ++i) {
      op_descs.push_back(CreateTransferOp(i * 2, local_mem, remote_mem));
    }
    return op_descs;
  }

  // 创建异步传输请求
  TransferReq CreateAsyncTransfer(const std::vector<TransferOpDesc> &op_descs, TransferOp operation) {
    TransferReq req = nullptr;
    Status st = client_->TransferAsync(op_descs, operation, {}, req);
    EXPECT_EQ(st, SUCCESS);
    EXPECT_NE(req, nullptr);
    return req;
  }

  void SetupUbHandlerWithSegments(UbClientHandler &handler) {
    handler.handles_[CommType::COMM_TYPE_UB_D2D] = reinterpret_cast<HixlClientHandle>(0x1000);
    handler.handles_[CommType::COMM_TYPE_UB_D2H] = reinterpret_cast<HixlClientHandle>(0x2000);
    handler.handles_[CommType::COMM_TYPE_UB_H2D] = reinterpret_cast<HixlClientHandle>(0x3000);
    handler.handles_[CommType::COMM_TYPE_UB_H2H] = reinterpret_cast<HixlClientHandle>(0x4000);
    auto dev_seg = std::make_shared<Segment>(MEM_DEVICE);
    EXPECT_EQ(dev_seg->AddRange(0x1000, 0x2000), SUCCESS);
    handler.local_segments_.push_back(dev_seg);
    handler.remote_segments_.push_back(std::make_shared<Segment>(MEM_DEVICE));
    EXPECT_EQ(handler.remote_segments_[0]->AddRange(0x3000, 0x2000), SUCCESS);

    auto host_seg = std::make_shared<Segment>(MEM_HOST);
    EXPECT_EQ(host_seg->AddRange(0x5000, 0x2000), SUCCESS);
    handler.local_segments_.push_back(host_seg);
    handler.remote_segments_.push_back(std::make_shared<Segment>(MEM_HOST));
    EXPECT_EQ(handler.remote_segments_[1]->AddRange(0x7000, 0x2000), SUCCESS);
  }

  static bool LocalSegContains(const UbClientHandler &handler, uintptr_t addr, size_t len) {
    for (const auto &seg : handler.local_segments_) {
      if (seg->Contains(addr, addr + len)) {
        return true;
      }
    }
    return false;
  }

  static bool LocalSegContainsType(const UbClientHandler &handler, uintptr_t addr, size_t len, MemType type) {
    for (const auto &seg : handler.local_segments_) {
      if (seg->GetMemType() == type && seg->Contains(addr, addr + len)) {
        return true;
      }
    }
    return false;
  }

  void VerifyClassifyResult(const std::map<CommType, std::vector<TransferOpDesc>> &table, CommType type,
                            uintptr_t expected_addr) {
    ASSERT_EQ(table.at(type).size(), 1U);
    EXPECT_EQ(table.at(type)[0].local_addr, expected_addr);
  }

  static EndpointDesc MakeStatusHostEndpoint() {
    EndpointDesc ep{};
    ep.loc.locType = ENDPOINT_LOC_TYPE_HOST;
    ep.protocol = COMM_PROTOCOL_ROCE;
    ep.commAddr.type = COMM_ADDR_TYPE_IP_V4;
    inet_pton(AF_INET, "127.0.0.1", &ep.commAddr.addr);
    return ep;
  }

  static Status CreateStatusHostClient(HixlCSClient &client) {
    EndpointDesc local = MakeStatusHostEndpoint();
    EndpointDesc remote = MakeStatusHostEndpoint();
    HixlClientConfig config{};
    HixlClientDesc desc{};
    desc.server_ip = "127.0.0.1";
    desc.server_port = kServerPort;
    desc.local_endpoint = &local;
    desc.remote_endpoint = &remote;
    return client.Create(&desc, &config);
  }

  static MemHandleInfo MakeHostMemInfo(int32_t *buf) {
    MemHandleInfo info{};
    info.mem.addr = reinterpret_cast<uintptr_t>(buf);
    info.mem.len = sizeof(*buf);
    info.type = MEM_HOST;
    info.mem_handle = reinterpret_cast<MemHandle>(buf);
    return info;
  }

  static MemHandleInfo MakeDeviceMemInfo(int32_t *buf) {
    MemHandleInfo info = MakeHostMemInfo(buf);
    info.type = MEM_DEVICE;
    info.mem_handle = reinterpret_cast<MemHandle>(reinterpret_cast<uintptr_t>(buf) | 1U);
    return info;
  }

  static CompleteHandleInfo *MakeHostCompleteHandle(uint64_t *flag) {
    constexpr uint32_t kRoceCompleteMagicForTest = 0x524F4345U;
    auto *complete_handle = new CompleteHandleInfo{};
    complete_handle->magic = kRoceCompleteMagicForTest;
    complete_handle->flag_index = 0;
    complete_handle->flag_address = flag;
    return complete_handle;
  }

  // EndpointMatcher helpers
  static GlobalResourceConfig MakeLinkPriorityConfig(LinkType priority) {
    GlobalResourceConfig config;
    config.comm_resource_config.link_priority = std::vector<LinkType>{priority};
    return config;
  }

  static EndpointConfig MakeUbEp(const std::string &comm_id, const std::string &dst_eid, const std::string &placement,
                                 const std::string &plane = "") {
    EndpointConfig ep;
    ep.protocol = "ub_ctp";
    ep.comm_id = comm_id;
    ep.dst_eid = dst_eid;
    ep.plane = plane;
    ep.placement = placement;
    ep.net_instance_id = "superpod1-1";
    return ep;
  }

  static EndpointConfig MakeUbHostEpWithServerId(const std::string &comm_id, const std::string &server_id) {
    EndpointConfig ep = MakeUbEp(comm_id, "", kPlacementHost, "plane-a");
    ep.server_id = server_id;
    return ep;
  }

  static EndpointConfig MakeDirectEp(const std::string &protocol, const std::string &net_instance_id) {
    EndpointConfig ep{};
    ep.protocol = protocol;
    ep.comm_id = (protocol == kProtocolUbRtp) ? "0000000000ff0ac0000000000a140200" : "127.0.0.1";
    ep.placement = kPlacementDevice;
    ep.net_instance_id = net_instance_id;
    return ep;
  }

  void MatchAndVerify(const std::vector<EndpointConfig> &local, const std::vector<EndpointConfig> &remote,
                      size_t expected_pair_count, HandlerCreateArgs::HandlerType expected_type) {
    std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
    HandlerCreateArgs::HandlerType handler_type;
    Status st = EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type);
    EXPECT_EQ(st, SUCCESS);
    EXPECT_EQ(handler_type, expected_type);
    ASSERT_EQ(matched_pairs.size(), expected_pair_count);
  }

  void MatchAndVerifyCommType(const std::vector<EndpointConfig> &local, const std::vector<EndpointConfig> &remote,
                              CommType expected_comm_type) {
    std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
    HandlerCreateArgs::HandlerType handler_type;
    Status st = EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type);
    EXPECT_EQ(st, SUCCESS);
    EXPECT_EQ(handler_type, HandlerCreateArgs::HandlerType::DIRECT);
    ASSERT_EQ(matched_pairs.size(), 1U);
    EXPECT_EQ(matched_pairs[0].type, expected_comm_type);
  }

  void MatchSingleDirectAndVerify(const std::vector<EndpointConfig> &local, const std::vector<EndpointConfig> &remote,
                                  CommType expected_comm_type, HandlerCreateArgs::EndpointPair &matched_pair) {
    std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
    HandlerCreateArgs::HandlerType handler_type;
    ASSERT_EQ(EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type), SUCCESS);
    EXPECT_EQ(handler_type, HandlerCreateArgs::HandlerType::DIRECT);
    ASSERT_EQ(matched_pairs.size(), 1U);
    EXPECT_EQ(matched_pairs[0].type, expected_comm_type);
    matched_pair = matched_pairs[0];
  }
};

// Initialize 接口测试：正常场景 创建 ub 链路4条
TEST_F(HixlClientUTest, Initialize4UBTest) {
  // 启动模拟服务端
  StartServer(MockHixlServerMode::k4UbNormal);
  std::vector<EndpointConfig> local_endpoint_list;
  local_endpoint_list.push_back(MakeRoceHostLocalEp());
  local_endpoint_list.push_back(MakeUbHostLocalEp1());
  local_endpoint_list.push_back(MakeUbHostLocalEp2());
  local_endpoint_list.push_back(MakeUbDeviceLocalEp3());
  local_endpoint_list.push_back(MakeUbDeviceLocalEp4());
  Status st = client_->Initialize(local_endpoint_list, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);
  EXPECT_NE(client_->connection_, nullptr);
  EXPECT_EQ(client_->Finalize(), SUCCESS);
}

TEST_F(HixlClientUTest, InitializeUsesParsedLinkPriority) {
  auto local_pg = MakeUbDeviceLocalEp3();
  auto remote_pg = MakeUbDeviceRemoteEp3();
  local_pg.plane = remote_pg.plane = "plane_pg_0";
  auto local_direct = MakeUbDeviceLocalEp4();
  auto remote_direct = MakeUbHostRemoteEp4();
  remote_direct.placement = "device";
  remote_direct.device_info = remote_pg.device_info;
  local_direct.plane = remote_direct.plane = "mesh";
  local_direct.dst_eid = remote_direct.comm_id;
  remote_direct.dst_eid = local_direct.comm_id;
  ASSERT_EQ(server_->CreateServer({remote_pg, remote_direct}), SUCCESS);
  ASSERT_EQ(server_->SetEndpointResponse({remote_pg, remote_direct}), SUCCESS);
  server_->ListenServer();
  for (const auto *json : {"{}", R"({"comm_resource_config.link_priority":"PEER2NET"})",
                           R"({"comm_resource_config.link_priority":"PEER2PEER"})"}) {
    SCOPED_TRACE(json);
    HixlOptions options;
    ASSERT_EQ(HixlOptions::Parse({{OPTION_GLOBAL_RESOURCE_CONFIG, json}}, options), SUCCESS);
    ClientConfig config{};
    config.global_config = options.GlobalResourceCfg().value();
    HixlClient client("127.0.0.1", kServerPort, config);
    ASSERT_EQ(client.Initialize({local_direct, local_pg}, kDefaultTimeoutMs, true), SUCCESS);
    ASSERT_EQ(client.link_pairs_.size(), 1U);
    EXPECT_EQ(client.link_pairs_[0].local.comm_id,
              std::string(json).find("PEER2PEER") != std::string::npos ? local_direct.comm_id : local_pg.comm_id);
    EXPECT_EQ(client.Finalize(), SUCCESS);
  }
}

TEST_F(HixlClientUTest, InitializeKeepsControlSocket) {
  StartServer(MockHixlServerMode::k4UbNormal);
  ClientConfig config{};
  config.rdma_tc = kDefaultRdmaTc;
  config.rdma_sl = kDefaultRdmaSl;
  HixlClient client("127.0.0.1", kServerPort, config);
  std::vector<EndpointConfig> local_endpoint_list;
  local_endpoint_list.push_back(MakeRoceHostLocalEp());
  local_endpoint_list.push_back(MakeUbHostLocalEp1());
  local_endpoint_list.push_back(MakeUbHostLocalEp2());
  local_endpoint_list.push_back(MakeUbDeviceLocalEp3());
  local_endpoint_list.push_back(MakeUbDeviceLocalEp4());

  Status st = client.Initialize(local_endpoint_list, kDefaultTimeoutMs);

  EXPECT_EQ(st, SUCCESS);
  EXPECT_NE(client.connection_, nullptr);
  EXPECT_EQ(client.Finalize(), SUCCESS);
}

// Initialize 失败（对端无监听）时 connection_ 必须被置为 nullptr，Finalize 不得误关复用该 fd 号的无关资源
TEST_F(HixlClientUTest, InitializeConnectFailClearsCtrlSocket) {
  std::vector<EndpointConfig> local_endpoint_list(1);
  const Status ret = client_->Initialize(local_endpoint_list, kDefaultTimeoutMs);
  EXPECT_NE(ret, SUCCESS);
  EXPECT_EQ(client_->connection_, nullptr);

  const int reused_fd = ::socket(AF_INET, SOCK_STREAM, 0);
  ASSERT_GE(reused_fd, 0);
  EXPECT_EQ(client_->Finalize(), SUCCESS);
  EXPECT_NE(::fcntl(reused_fd, F_GETFD), -1);
  EXPECT_EQ(::close(reused_fd), 0);
}

// CtrlMsgPlugin::Connect 失败时输出 fd 必须被清理为 -1
TEST_F(HixlClientUTest, CtrlMsgPluginConnectClearsFdOnFailure) {
  int32_t client_fd = -1;
  const Status ret = test::Connect("127.0.0.1", kServerPort, client_fd, kDefaultTimeoutMs);
  EXPECT_NE(ret, SUCCESS);
  EXPECT_EQ(client_fd, -1);
}

// Initialize 接口测试：正常场景 创建 ub 链路2条
TEST_F(HixlClientUTest, Initialize2UBTest) {
  // 启动模拟服务端
  StartServer(MockHixlServerMode::k4UbNormal);
  std::vector<EndpointConfig> local_endpoint_list;
  local_endpoint_list.push_back(MakeRoceHostLocalEp());
  local_endpoint_list.push_back(MakeUbHostLocalEp1());
  local_endpoint_list.push_back(MakeUbHostLocalEp2());
  Status st = client_->Initialize(local_endpoint_list, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);
}

// Initialize 接口测试：正常场景 创建 ub 链路1条
TEST_F(HixlClientUTest, Initialize1UBTest) {
  // 启动模拟服务端
  StartServer(MockHixlServerMode::k2UbNormal);
  std::vector<EndpointConfig> local_endpoint_list;
  local_endpoint_list.push_back(MakeRoceHostLocalEp());
  local_endpoint_list.push_back(MakeUbHostLocalEp1());
  local_endpoint_list.push_back(MakeUbDeviceLocalEp3());
  Status st = client_->Initialize(local_endpoint_list, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);
}

// Initialize 接口测试：正常场景 环境变量设为1，不影响endpoint匹配策略
TEST_F(HixlClientUTest, InitializeEnvTest) {
  StartServer(MockHixlServerMode::k2UbNormal);
  std::vector<EndpointConfig> local_endpoint_list;
  local_endpoint_list.push_back(MakeRoceHostLocalEp());
  local_endpoint_list.push_back(MakeUbHostLocalEp1());
  local_endpoint_list.push_back(MakeUbHostLocalEp2());
  {
    EnvGuard env_guard("HCCL_INTRA_ROCE_ENABLE", "1");
    Status st = client_->Initialize(local_endpoint_list, kDefaultTimeoutMs);
    EXPECT_EQ(st, SUCCESS);
    st = client_->Finalize();
    EXPECT_EQ(st, SUCCESS);
    server_->DestroyServerAndUnreg();
  }
}

// Initialize 接口测试：正常场景 两端不在同一节点，创建ROCE链路
TEST_F(HixlClientUTest, InitializeDiffNetTest) {
  StartServer(MockHixlServerMode::k2UbNormal);
  std::vector<EndpointConfig> local_endpoint_list;
  local_endpoint_list.push_back(MakeRoceDiffNetLocalEp());
  local_endpoint_list.push_back(MakeUbDiffNetLocalEp1());
  local_endpoint_list.push_back(MakeUbDiffNetLocalEp2());
  Status st = client_->Initialize(local_endpoint_list, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);
  st = client_->Finalize();
  EXPECT_EQ(st, SUCCESS);
  server_->DestroyServerAndUnreg();
}

// Initialize 接口测试：异常场景 没有roce但必需roce(两端不在同一节点)
TEST_F(HixlClientUTest, InitializeNoRoceTest) {
  StartServer(MockHixlServerMode::k2UbNormal);
  std::vector<EndpointConfig> local_endpoint_list;
  local_endpoint_list.push_back(MakeUbDiffNetLocalEp1());
  local_endpoint_list.push_back(MakeUbDiffNetLocalEp2());
  Status st = client_->Initialize(local_endpoint_list, kDefaultTimeoutMs);
  EXPECT_EQ(st, PARAM_INVALID);  // 重构后 handler 创建失败返回 PARAM_INVALID
  st = client_->Finalize();
  EXPECT_EQ(st, SUCCESS);
  server_->DestroyServerAndUnreg();
}

// Initialize 接口测试：异常场景 没有可配对的 endpoint
TEST_F(HixlClientUTest, InitializeNoPairTest) {
  StartServer(MockHixlServerMode::k2UbNormal);
  std::vector<EndpointConfig> local_endpoint_list;
  local_endpoint_list.push_back(MakeDirectEp(kProtocolRoce, "superpod1-1"));
  local_endpoint_list.push_back(MakeUbDeviceLocalEp3());
  local_endpoint_list.push_back(MakeUbDeviceLocalEp4());
  Status st = client_->Initialize(local_endpoint_list, kDefaultTimeoutMs);
  EXPECT_EQ(st, PARAM_INVALID);  // 重构后 handler 创建失败返回 PARAM_INVALID
  st = client_->Finalize();
  EXPECT_EQ(st, SUCCESS);
  server_->DestroyServerAndUnreg();
}

// Initialize 接口测试：异常场景 错误的magic响应
TEST_F(HixlClientUTest, InitializeBadMagicTest) {
  InitializeBadJson(MockHixlServerMode::kGetEndpointInfoResp_BadMagic);
}

// Initialize 接口测试：异常场景 错误的msg_type响应
TEST_F(HixlClientUTest, InitializeBadMsgTypeTest) {
  InitializeBadJson(MockHixlServerMode::kGetEndpointInfoResp_BadMsgType);
}

// Initialize 接口测试：异常场景 错误的body_size响应
TEST_F(HixlClientUTest, InitializeBadBodySizeTest) {
  InitializeBadJson(MockHixlServerMode::kGetEndpointInfoResp_BadBodySizeTooSmall);
}

// Initialize 接口测试：异常场景 错误的json响应
TEST_F(HixlClientUTest, InitializeBadJsonTest) {
  InitializeBadJson(MockHixlServerMode::kGetEndpointInfoResp_BadJson);
}

// Initialize 接口测试：异常场景 json 不是数组
TEST_F(HixlClientUTest, InitializeJsonIsNotArrayTest) {
  InitializeBadJson(MockHixlServerMode::kGetEndpointInfoResp_JsonIsNotArray);
}

// Initialize 接口测试：异常场景 json 缺少字段
TEST_F(HixlClientUTest, InitializeJsonMissingFieldTest) {
  InitializeBadJson(MockHixlServerMode::kGetEndpointInfoResp_MissingField);
}

// RegisterMem 接口测试：正常场景
TEST_F(HixlClientUTest, RegisterMemTest) {
  StartServer(MockHixlServerMode::k4UbNormal);
  // 初始化 roce 链路
  std::vector<EndpointConfig> local_endpoint_list;
  local_endpoint_list.push_back(MakeRoceDiffNetLocalEp());
  Status st = client_->Initialize(local_endpoint_list, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);
  std::vector<MemHandleInfo> mem_info_list = MakeMemInfoList();
  st = client_->RegisterMem(mem_info_list);
  EXPECT_EQ(st, SUCCESS);
  st = client_->Finalize();
  EXPECT_EQ(st, SUCCESS);
  server_->DestroyServerAndUnreg();
}

// Connect 接口测试：正常场景 - 成功连接并获取远程内存信息
TEST_F(HixlClientUTest, ConnectSuccessTest) {
  StartServer(MockHixlServerMode::k4UbNormal);
  // 初始化 roce 链路
  std::vector<EndpointConfig> local_endpoint_list;
  local_endpoint_list.push_back(MakeRoceDiffNetLocalEp());
  Status st = client_->Initialize(local_endpoint_list, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);
  // 调用 Connect 方法
  st = client_->Connect(kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);
  st = client_->Finalize();
  EXPECT_EQ(st, SUCCESS);
  server_->DestroyServerAndUnreg();
}

// Connect 接口测试：异常场景 - 未初始化
TEST_F(HixlClientUTest, ConnectNotInitializedTest) {
  StartServer(MockHixlServerMode::k4UbNormal);
  // 未初始化客户端
  Status st = client_->Connect(kDefaultTimeoutMs);
  EXPECT_EQ(st, FAILED);
  st = client_->Finalize();
  EXPECT_EQ(st, SUCCESS);
  server_->DestroyServerAndUnreg();
}

// TransferSync 接口测试：正常场景 - roce
TEST_F(HixlClientUTest, TransferSyncSuccessTest) {
  SetupTransferTest();
  auto op_descs = CreateTransferOps();
  Status st = client_->TransferSync(op_descs, WRITE, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);
  std::cout << kRemoteMems[0] << std::endl;

  st = client_->TransferSync(op_descs, READ, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);
  std::cout << kLocalMems[0] << std::endl;
}

// TransferSync 接口测试：正常场景 - UB协议传输 (D2D, D2H, H2D, H2H)
TEST_F(HixlClientUTest, TransferSyncSuccessWithUbTest) {
  SetupTransferTest(true);  // use_4ub = true, 启用 UB 协议传输
  auto op_descs = CreateTransferOps(4, &kLocalMems[0], &kRemoteMems[0]);

  // WRITE 操作：测试 UB 协议的 D2D, D2H, H2D, H2H 传输
  Status st = client_->TransferSync(op_descs, WRITE, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);

  // READ 操作：测试 UB 协议的反向传输
  st = client_->TransferSync(op_descs, READ, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);
}

// TransferAsync 接口测试：正常场景 - UB协议异步传输
TEST_F(HixlClientUTest, TransferAsyncSuccessWithUbTest) {
  SetupTransferTest(true);
  auto op_descs = CreateTransferOps(4, &kLocalMems[0], &kRemoteMems[0]);
  CreateAsyncTransfer(op_descs, WRITE);
  CreateAsyncTransfer(op_descs, READ);
}

// TransferSync 接口测试：异常场景 - 未建链
TEST_F(HixlClientUTest, TransferSyncNoConnectTest) {
  StartServer(MockHixlServerMode::k4UbNormal);
  std::vector<EndpointConfig> local_endpoint_list;
  local_endpoint_list.push_back(MakeRoceDiffNetLocalEp());
  Status st = client_->Initialize(local_endpoint_list, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);

  st = client_->RegisterMem(MakeMemInfoList());
  EXPECT_EQ(st, SUCCESS);

  auto op_descs = CreateTransferOps();
  st = client_->TransferSync(op_descs, WRITE, kDefaultTimeoutMs);
  EXPECT_EQ(st, NOT_CONNECTED);
}

// TransferSync 接口测试：异常场景 - 未RegisterMem
TEST_F(HixlClientUTest, TransferSyncNoRegisterMemTest) {
  StartServer(MockHixlServerMode::k4UbNormal);
  std::vector<EndpointConfig> local_endpoint_list;
  local_endpoint_list.push_back(MakeRoceDiffNetLocalEp());
  Status st = client_->Initialize(local_endpoint_list, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);

  st = client_->Connect(kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);

  auto op_descs = CreateTransferOps();
  st = client_->TransferSync(op_descs, WRITE, kDefaultTimeoutMs);
  EXPECT_EQ(st, PARAM_INVALID);
}

// TransferSync 接口测试：异常场景 - 空的op_descs列表
TEST_F(HixlClientUTest, TransferSyncEmptyOpDescsTest) {
  SetupTransferTest();
  std::vector<TransferOpDesc> op_descs;
  Status st = client_->TransferSync(op_descs, WRITE, kDefaultTimeoutMs);
  EXPECT_EQ(st, PARAM_INVALID);
}

// TransferSync 接口测试：异常场景 - 内存未注册
TEST_F(HixlClientUTest, TransferSyncMemMismatchTest) {
  SetupTransferTest();
  std::vector<TransferOpDesc> op_descs1;
  uint32_t tmp = 10;
  auto op_desc = CreateTransferOp(0, &tmp, &kRemoteMems[0]);
  op_descs1.push_back(op_desc);

  Status st = client_->TransferSync(op_descs1, WRITE, kDefaultTimeoutMs);
  EXPECT_EQ(st, PARAM_INVALID);

  std::vector<TransferOpDesc> op_descs2;
  op_desc = CreateTransferOp(0, &kLocalMems[0], &tmp);
  op_descs2.push_back(op_desc);

  st = client_->TransferSync(op_descs2, READ, kDefaultTimeoutMs);
  EXPECT_EQ(st, PARAM_INVALID);
}

// TransferSync 接口测试：异常场景 - 传输超时
TEST_F(HixlClientUTest, TransferSyncTimeoutTest) {
  SetupTransferTest();

  auto op_descs = CreateTransferOps();
  // 0ms 预算：BatchTransferSync 在发起传输前即判定超时，避免桩快速完成导致无法覆盖 TIMEOUT 路径
  Status st = client_->TransferSync(op_descs, WRITE, 0U);
  EXPECT_EQ(st, TIMEOUT);
}

// TransferAsync 接口测试：正常场景
TEST_F(HixlClientUTest, TransferAsyncSuccessTest) {
  SetupTransferTest();
  auto op_descs = CreateTransferOps();
  CreateAsyncTransfer(op_descs, WRITE);
}

// GetTransferStatus 接口测试：正常场景 - WAITING 和 COMPLETED
TEST_F(HixlClientUTest, GetTransferStatusSuccessTest) {
  SetupTransferTest();
  auto op_descs = CreateTransferOps();
  auto req = CreateAsyncTransfer(op_descs, WRITE);
  TransferStatus status = TransferStatus::TIMEOUT;
  Status st = client_->GetTransferStatus(req, status);
  EXPECT_EQ(st, SUCCESS);
  EXPECT_EQ(status, TransferStatus::COMPLETED);
  std::cout << "TransferStatus: " << static_cast<int>(status) << std::endl;
}

// GetTransferStatus 接口测试：异常场景 - 未传输
TEST_F(HixlClientUTest, GetTransferStatusNoTransferTest) {
  SetupTransferTest();
  TransferReq req = nullptr;
  TransferStatus status;
  Status st = client_->GetTransferStatus(req, status);
  EXPECT_EQ(st, PARAM_INVALID);
  EXPECT_EQ(status, TransferStatus::FAILED);
}

// GetTransferStatus 接口测试：异常场景 - req不对
TEST_F(HixlClientUTest, GetTransferStatusReqInvalidTest) {
  SetupTransferTest();
  auto op_descs = CreateTransferOps();
  auto req = CreateAsyncTransfer(op_descs, WRITE);
  TransferStatus status = TransferStatus::TIMEOUT;
  Status st = client_->GetTransferStatus(static_cast<void *>(static_cast<char *>(req) + 1), status);
  EXPECT_EQ(st, PARAM_INVALID);
  std::cout << "TransferStatus: " << static_cast<int>(status) << std::endl;
}

// Segment::AddRange 函数测试：正常场景 - 添加单个内存范围
TEST_F(HixlClientUTest, SegmentAddRangeSuccessTest) {
  Segment segment(MemType::MEM_DEVICE);

  // 测试添加单个内存范围
  Status st = segment.AddRange(0x1000, 0x100);
  EXPECT_EQ(st, SUCCESS);

  // 验证范围是否被正确添加
  EXPECT_TRUE(segment.Contains(0x1000, 0x1100));
}

// Segment::AddRange 函数测试：异常场景 - 地址溢出
TEST_F(HixlClientUTest, SegmentAddRangeOverflowTest) {
  Segment segment(MemType::MEM_DEVICE);

  // 测试添加导致地址溢出的内存范围
  uint64_t start = UINT64_MAX - 0x100;
  uint64_t len = 0x200;
  Status st = segment.AddRange(start, len);
  EXPECT_EQ(st, PARAM_INVALID);
}

TEST_F(HixlClientUTest, DeserializePreservesDeviceInfoAfterSerializeRoundTrip) {
  std::vector<EndpointConfig> input_list = {endpoint_test::BuildSampleDeviceRoceEndpoint()};

  std::string msg_str;
  EXPECT_EQ(EndpointGenerator::SerializeEndpointConfigList(input_list, msg_str), SUCCESS);

  std::vector<EndpointConfig> output_list;
  EXPECT_EQ(EndpointGenerator::DeserializeEndpointConfigList(msg_str, output_list), SUCCESS);
  ASSERT_EQ(output_list.size(), 1U);

  const auto &out = output_list[0];
  EXPECT_EQ(out.protocol, kProtocolRoce);
  EXPECT_EQ(out.comm_id, "127.0.0.1");
  EXPECT_EQ(out.placement, kPlacementDevice);
  EXPECT_EQ(out.plane, "plane-a");
  EXPECT_EQ(out.dst_eid, "00010002000300040005000600070008");
  EXPECT_EQ(out.net_instance_id, "superpod_1");
  EXPECT_EQ(out.device_info.phy_device_id, 3);
  EXPECT_EQ(out.device_info.super_device_id, 7);
  EXPECT_EQ(out.device_info.super_pod_id, 9);
}

TEST_F(HixlClientUTest, DeserializeOldFormatWithoutDeviceInfoSuccess) {
  const std::string json_str = endpoint_test::BuildLegacyEndpointListJson();

  std::vector<EndpointConfig> endpoint_list;
  EXPECT_EQ(EndpointGenerator::DeserializeEndpointConfigList(json_str, endpoint_list), SUCCESS);
  ASSERT_EQ(endpoint_list.size(), 1U);

  const auto &ep = endpoint_list[0];
  EXPECT_EQ(ep.protocol, kProtocolRoce);
  EXPECT_EQ(ep.comm_id, "127.0.0.1");
  EXPECT_EQ(ep.placement, kPlacementDevice);
  EXPECT_EQ(ep.plane, "plane-a");
  EXPECT_EQ(ep.dst_eid, "00010002000300040005000600070008");
  EXPECT_EQ(ep.net_instance_id, "superpod_legacy");
  EXPECT_EQ(ep.device_info.phy_device_id, -1);
  EXPECT_EQ(ep.device_info.super_device_id, -1);
  EXPECT_EQ(ep.device_info.super_pod_id, -1);
}

TEST_F(HixlClientUTest, DirectClientHandlerSingleHandle) {
  auto handle = reinterpret_cast<HixlClientHandle>(0x1234);
  DirectClientHandler handler(handle);
  EXPECT_NE(&handler, nullptr);
}

TEST_F(HixlClientUTest, DirectClientHandlerGetTransferStatusWaiting) {
  constexpr uint32_t kRoceCompleteMagicForTest = 0x524F4345U;
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  DirectClientHandler handler(static_cast<HixlClientHandle>(&client));
  uint64_t flag = 0;
  CompleteHandleInfo complete_handle{};
  complete_handle.magic = kRoceCompleteMagicForTest;
  complete_handle.flag_index = 0;
  complete_handle.flag_address = &flag;
  auto req = reinterpret_cast<TransferReq>(0x1234);
  handler.complete_handles_[req] = static_cast<CompleteHandle>(&complete_handle);
  TransferStatus status = TransferStatus::TIMEOUT;
  EXPECT_EQ(handler.GetTransferStatus(req, status), SUCCESS);
  EXPECT_EQ(status, TransferStatus::WAITING);
  EXPECT_EQ(handler.complete_handles_.count(req), 1U);
}

TEST_F(HixlClientUTest, DirectClientHandlerDeregisterMemMissingHandleSucceeds) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  DirectClientHandler handler(static_cast<HixlClientHandle>(&client));
  EXPECT_EQ(handler.DeregisterMem(reinterpret_cast<MemHandle>(0x1000)), SUCCESS);
}

TEST_F(HixlClientUTest, DirectClientHandlerSkipsHccsClientRegWhenLocalOnly) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  HandlerCreateArgs::EndpointPair pair{};
  pair.type = CommType::COMM_TYPE_HCCS;
  DirectClientHandler handler(static_cast<HixlClientHandle>(&client), "", "", pair);
  int32_t buf = 0;
  auto info = MakeHostMemInfo(&buf);
  info.mem.local_only = true;
  EXPECT_EQ(handler.RegisterMem(info), SUCCESS);
  EXPECT_TRUE(handler.handle_to_mem_handle_.empty());
  EXPECT_TRUE(handler.mem_handles_.empty());
}

TEST_F(HixlClientUTest, DirectClientHandlerSkipsUbmemClientRegWhenLocalOnly) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  HandlerCreateArgs::EndpointPair pair{};
  pair.type = CommType::COMM_TYPE_UBMEM;
  DirectClientHandler handler(static_cast<HixlClientHandle>(&client), "", "", pair);
  int32_t buf = 0;
  auto info = MakeHostMemInfo(&buf);
  info.mem.local_only = true;
  EXPECT_EQ(handler.RegisterMem(info), SUCCESS);
  EXPECT_TRUE(handler.handle_to_mem_handle_.empty());
  EXPECT_TRUE(handler.mem_handles_.empty());
}

TEST_F(HixlClientUTest, DirectClientHandlerStillRegistersRoceWhenLocalOnly) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  HandlerCreateArgs::EndpointPair pair{};
  pair.type = CommType::COMM_TYPE_ROCE;
  DirectClientHandler handler(static_cast<HixlClientHandle>(&client), "", "", pair);
  int32_t buf = 0;
  auto info = MakeHostMemInfo(&buf);
  info.mem.local_only = true;
  EXPECT_EQ(handler.RegisterMem(info), SUCCESS);
  EXPECT_EQ(handler.handle_to_mem_handle_.size(), 1U);
  EXPECT_EQ(handler.mem_handles_.size(), 1U);
  EXPECT_EQ(handler.DeregisterMem(info.mem_handle), SUCCESS);
}

TEST_F(HixlClientUTest, DirectClientHandlerDeregisterMemClearsOnlyTarget) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  DirectClientHandler handler(static_cast<HixlClientHandle>(&client));
  int32_t buf1 = 0;
  int32_t buf2 = 0;
  const auto info1 = MakeHostMemInfo(&buf1);
  const auto info2 = MakeHostMemInfo(&buf2);
  ASSERT_EQ(handler.RegisterMem(info1), SUCCESS);
  ASSERT_EQ(handler.RegisterMem(info2), SUCCESS);
  ASSERT_EQ(handler.handle_to_mem_handle_.size(), 2U);

  EXPECT_EQ(handler.DeregisterMem(info1.mem_handle), SUCCESS);
  EXPECT_EQ(handler.handle_to_mem_handle_.count(info1.mem_handle), 0U);
  EXPECT_EQ(handler.handle_to_mem_handle_.count(info2.mem_handle), 1U);
  EXPECT_EQ(handler.mem_handles_.size(), 1U);
  EXPECT_EQ(handler.DeregisterMem(info1.mem_handle), SUCCESS);
  EXPECT_EQ(handler.DeregisterMem(info2.mem_handle), SUCCESS);
}

TEST_F(HixlClientUTest, DirectClientHandlerDeregisterMemUnregFailKeepsMapping) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  DirectClientHandler handler(static_cast<HixlClientHandle>(&client));
  MemHandle engine_handle = reinterpret_cast<MemHandle>(0x2000);
  MemHandle fake_handle = reinterpret_cast<MemHandle>(0xDEAD);
  handler.handle_to_mem_handle_[engine_handle] = fake_handle;
  handler.mem_handles_.push_back(fake_handle);

  EXPECT_EQ(handler.DeregisterMem(engine_handle), PARAM_INVALID);
  EXPECT_EQ(handler.handle_to_mem_handle_.count(engine_handle), 1U);
  EXPECT_EQ(handler.mem_handles_.size(), 1U);
}

TEST_F(HixlClientUTest, DirectClientHandlerDeregisterMemIsolatesHandle) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  DirectClientHandler handler(static_cast<HixlClientHandle>(&client));
  int32_t buf = 0;
  const auto host_info = MakeHostMemInfo(&buf);
  ASSERT_EQ(handler.RegisterMem(host_info), SUCCESS);
  MemHandle other_handle = reinterpret_cast<MemHandle>(0xBEEF);
  MemHandle fake_device_handle = reinterpret_cast<MemHandle>(0xBEEF);
  handler.handle_to_mem_handle_[other_handle] = fake_device_handle;

  EXPECT_EQ(handler.DeregisterMem(host_info.mem_handle), SUCCESS);
  EXPECT_EQ(handler.handle_to_mem_handle_.count(host_info.mem_handle), 0U);
  EXPECT_EQ(handler.handle_to_mem_handle_.count(other_handle), 1U);
  EXPECT_TRUE(handler.mem_handles_.empty());
}

TEST_F(HixlClientUTest, DirectClientHandlerRegisterMemSameHandleIsIdempotent) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  DirectClientHandler handler(static_cast<HixlClientHandle>(&client));
  int32_t buf = 0;
  const auto info = MakeHostMemInfo(&buf);
  ASSERT_EQ(handler.RegisterMem(info), SUCCESS);
  ASSERT_EQ(handler.RegisterMem(info), SUCCESS);
  EXPECT_EQ(handler.handle_to_mem_handle_.size(), 1U);
  EXPECT_EQ(handler.mem_handles_.size(), 1U);
  EXPECT_EQ(handler.DeregisterMem(info.mem_handle), SUCCESS);
}

TEST_F(HixlClientUTest, DirectMultiChannelHandlerDeregisterMemMissingHandleSucceeds) {
  HixlCSClient client1;
  HixlCSClient client2;
  ASSERT_EQ(CreateStatusHostClient(client1), SUCCESS);
  ASSERT_EQ(CreateStatusHostClient(client2), SUCCESS);
  DirectMultiChannelHandler handler;
  handler.dispatcher_.handles_ = {static_cast<HixlClientHandle>(&client1), static_cast<HixlClientHandle>(&client2)};
  EXPECT_EQ(handler.DeregisterMem(reinterpret_cast<MemHandle>(0x1000)), SUCCESS);
}

TEST_F(HixlClientUTest, DirectMultiChannelHandlerDeregisterMemClearsOnlyTarget) {
  HixlCSClient client1;
  HixlCSClient client2;
  ASSERT_EQ(CreateStatusHostClient(client1), SUCCESS);
  ASSERT_EQ(CreateStatusHostClient(client2), SUCCESS);
  DirectMultiChannelHandler handler;
  handler.dispatcher_.handles_ = {static_cast<HixlClientHandle>(&client1), static_cast<HixlClientHandle>(&client2)};
  int32_t buf1 = 0;
  int32_t buf2 = 0;
  const auto info1 = MakeHostMemInfo(&buf1);
  const auto info2 = MakeHostMemInfo(&buf2);
  ASSERT_EQ(handler.RegisterMem(info1), SUCCESS);
  ASSERT_EQ(handler.RegisterMem(info2), SUCCESS);
  ASSERT_EQ(handler.handle_to_mem_handles_.size(), 2U);
  EXPECT_EQ(handler.mem_handles_.size(), 4U);

  EXPECT_EQ(handler.DeregisterMem(info1.mem_handle), SUCCESS);
  EXPECT_EQ(handler.handle_to_mem_handles_.count(info1.mem_handle), 0U);
  EXPECT_EQ(handler.handle_to_mem_handles_.count(info2.mem_handle), 1U);
  EXPECT_EQ(handler.handle_to_mem_handles_[info2.mem_handle].size(), 2U);
  EXPECT_EQ(handler.mem_handles_.size(), 2U);
  EXPECT_EQ(handler.DeregisterMem(info1.mem_handle), SUCCESS);
  EXPECT_EQ(handler.DeregisterMem(info2.mem_handle), SUCCESS);
}

TEST_F(HixlClientUTest, DirectMultiChannelHandlerDeregisterMemUnregFailKeepsMapping) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  DirectMultiChannelHandler handler;
  handler.dispatcher_.handles_ = {static_cast<HixlClientHandle>(&client)};
  MemHandle engine_handle = reinterpret_cast<MemHandle>(0x2000);
  MemHandle fake_handle = reinterpret_cast<MemHandle>(0xDEAD);
  auto handle = static_cast<HixlClientHandle>(&client);
  handler.handle_to_mem_handles_[engine_handle] = {{handle, fake_handle}};
  handler.mem_handles_.push_back({handle, fake_handle});

  EXPECT_EQ(handler.DeregisterMem(engine_handle), PARAM_INVALID);
  EXPECT_EQ(handler.handle_to_mem_handles_.count(engine_handle), 1U);
  EXPECT_EQ(handler.mem_handles_.size(), 1U);
}

TEST_F(HixlClientUTest, DirectMultiChannelHandlerDeregisterMemPartialUnregFailKeepsFailedHandle) {
  HixlCSClient client1;
  HixlCSClient client2;
  ASSERT_EQ(CreateStatusHostClient(client1), SUCCESS);
  ASSERT_EQ(CreateStatusHostClient(client2), SUCCESS);
  DirectMultiChannelHandler handler;
  handler.dispatcher_.handles_ = {static_cast<HixlClientHandle>(&client1), static_cast<HixlClientHandle>(&client2)};
  int32_t buf = 0;
  const auto info = MakeHostMemInfo(&buf);
  ASSERT_EQ(handler.RegisterMem(info), SUCCESS);
  ASSERT_EQ(handler.handle_to_mem_handles_[info.mem_handle].size(), 2U);
  MemHandle fake_handle = reinterpret_cast<MemHandle>(0xDEAD);
  handler.handle_to_mem_handles_[info.mem_handle][1].second = fake_handle;
  handler.mem_handles_[1].second = fake_handle;

  EXPECT_EQ(handler.DeregisterMem(info.mem_handle), PARAM_INVALID);
  ASSERT_EQ(handler.handle_to_mem_handles_.count(info.mem_handle), 1U);
  ASSERT_EQ(handler.handle_to_mem_handles_[info.mem_handle].size(), 1U);
  EXPECT_EQ(handler.handle_to_mem_handles_[info.mem_handle][0].second, fake_handle);
  ASSERT_EQ(handler.mem_handles_.size(), 1U);
  EXPECT_EQ(handler.mem_handles_[0].second, fake_handle);
}

TEST_F(HixlClientUTest, DirectMultiChannelHandlerDeregisterMemIsolatesHandle) {
  HixlCSClient client1;
  HixlCSClient client2;
  ASSERT_EQ(CreateStatusHostClient(client1), SUCCESS);
  ASSERT_EQ(CreateStatusHostClient(client2), SUCCESS);
  DirectMultiChannelHandler handler;
  handler.dispatcher_.handles_ = {static_cast<HixlClientHandle>(&client1), static_cast<HixlClientHandle>(&client2)};
  int32_t buf = 0;
  const auto host_info = MakeHostMemInfo(&buf);
  ASSERT_EQ(handler.RegisterMem(host_info), SUCCESS);
  MemHandle other_handle = reinterpret_cast<MemHandle>(0xBEEF);
  MemHandle fake_device_handle = reinterpret_cast<MemHandle>(0xBEEF);
  handler.handle_to_mem_handles_[other_handle] = {{static_cast<HixlClientHandle>(&client1), fake_device_handle}};

  EXPECT_EQ(handler.DeregisterMem(host_info.mem_handle), SUCCESS);
  EXPECT_EQ(handler.handle_to_mem_handles_.count(host_info.mem_handle), 0U);
  EXPECT_EQ(handler.handle_to_mem_handles_.count(other_handle), 1U);
  EXPECT_TRUE(handler.mem_handles_.empty());
}

TEST_F(HixlClientUTest, DirectMultiChannelHandlerRegisterMemSameHandleIsIdempotent) {
  HixlCSClient client1;
  HixlCSClient client2;
  ASSERT_EQ(CreateStatusHostClient(client1), SUCCESS);
  ASSERT_EQ(CreateStatusHostClient(client2), SUCCESS);
  DirectMultiChannelHandler handler;
  handler.dispatcher_.handles_ = {static_cast<HixlClientHandle>(&client1), static_cast<HixlClientHandle>(&client2)};
  int32_t buf = 0;
  const auto info = MakeHostMemInfo(&buf);
  ASSERT_EQ(handler.RegisterMem(info), SUCCESS);
  ASSERT_EQ(handler.RegisterMem(info), SUCCESS);
  EXPECT_EQ(handler.handle_to_mem_handles_.size(), 1U);
  EXPECT_EQ(handler.mem_handles_.size(), 2U);
  EXPECT_EQ(handler.DeregisterMem(info.mem_handle), SUCCESS);
}

TEST_F(HixlClientUTest, UbClientHandlerGetTransferStatusNoTransfer) {
  UbClientHandler handler({});

  TransferStatus status = TransferStatus::WAITING;
  EXPECT_EQ(handler.GetTransferStatus(reinterpret_cast<TransferReq>(0x1234), status), FAILED);
  EXPECT_EQ(status, TransferStatus::FAILED);
}

TEST_F(HixlClientUTest, UbClientHandlerCreateReleasesHandlesWhenLaterPairFails) {
  HandlerCreateArgs args{};
  args.server_ip = "127.0.0.1";
  args.server_port = kServerPort;
  args.rdma_tc = kDefaultRdmaTc;
  args.rdma_sl = kDefaultRdmaSl;
  args.handler_type = HandlerCreateArgs::HandlerType::UB;
  args.matched_pairs = {
      {MakeRoceHostLocalEp(), MakeRoceHostRemoteEp(), CommType::COMM_TYPE_ROCE},
      {EndpointConfig{}, EndpointConfig{}, CommType::COMM_TYPE_UB_D2D},
  };

  std::unique_ptr<UbClientHandler> handler;
  g_client_destroy_count = 0U;
  const Status ret = UbClientHandler::Create(args, handler);
  const uint32_t destroy_count = g_client_destroy_count;
  g_client_destroy_count = 0U;

  EXPECT_EQ(ret, PARAM_INVALID);
  EXPECT_NE(handler, nullptr);
  EXPECT_EQ(destroy_count, 1U);
}

TEST_F(HixlClientUTest, UbClientHandlerDeregisterMemMissingHandleSucceeds) {
  UbClientHandler handler({});
  EXPECT_EQ(handler.DeregisterMem(reinterpret_cast<MemHandle>(0x1000)), SUCCESS);
}

TEST_F(HixlClientUTest, UbClientHandlerDeregisterMemNullHandleClearsTarget) {
  UbClientHandler handler({});
  SetupUbHandlerWithSegments(handler);
  const uintptr_t addr = 0x1000U;
  constexpr uint64_t kRangeLen = 0x2000U;
  MemHandle engine_handle = reinterpret_cast<MemHandle>(addr);
  UbClientHandler::AddrMemRecord rec{};
  rec.addr = addr;
  rec.len = kRangeLen;
  rec.type = MEM_DEVICE;
  handler.handle_to_mem_record_[engine_handle] = rec;
  EXPECT_EQ(handler.DeregisterMem(engine_handle), SUCCESS);
  EXPECT_FALSE((handler.handle_to_mem_record_.count(engine_handle) > 0U));
  EXPECT_FALSE(LocalSegContains(handler, addr, kRangeLen));
  ASSERT_EQ(handler.local_segments_.size(), 1U);
  EXPECT_EQ(handler.local_segments_[0]->GetMemType(), MEM_HOST);
}

TEST_F(HixlClientUTest, UbClientHandlerDeregisterMemClearsOnlyTarget) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  auto handle = static_cast<HixlClientHandle>(&client);
  UbClientHandler handler({{CommType::COMM_TYPE_UB_H2H, handle}});
  int32_t buf1 = 0;
  int32_t buf2 = 0;
  const auto info1 = MakeHostMemInfo(&buf1);
  const auto info2 = MakeHostMemInfo(&buf2);
  ASSERT_EQ(handler.RegisterMem(info1), SUCCESS);
  ASSERT_EQ(handler.RegisterMem(info2), SUCCESS);
  ASSERT_EQ(handler.handle_to_mem_record_.size(), 2U);

  const uintptr_t addr1 = reinterpret_cast<uintptr_t>(&buf1);
  const uintptr_t addr2 = reinterpret_cast<uintptr_t>(&buf2);
  EXPECT_EQ(handler.DeregisterMem(info1.mem_handle), SUCCESS);
  EXPECT_FALSE((handler.handle_to_mem_record_.count(info1.mem_handle) > 0U));
  EXPECT_TRUE((handler.handle_to_mem_record_.count(info2.mem_handle) > 0U));
  EXPECT_EQ(handler.handle_to_mem_record_.at(info2.mem_handle).handles.size(), 1U);
  EXPECT_FALSE(LocalSegContains(handler, addr1, sizeof(buf1)));
  EXPECT_TRUE(LocalSegContains(handler, addr2, sizeof(buf2)));
  EXPECT_EQ(handler.DeregisterMem(info2.mem_handle), SUCCESS);
  EXPECT_FALSE(LocalSegContains(handler, addr2, sizeof(buf2)));
  EXPECT_TRUE(handler.local_segments_.empty());
}

TEST_F(HixlClientUTest, UbClientHandlerDeregisterMemUnregFailKeepsMapping) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  auto handle = static_cast<HixlClientHandle>(&client);
  UbClientHandler handler({{CommType::COMM_TYPE_UB_H2H, handle}});
  const uintptr_t addr = 0x2000U;
  MemHandle engine_handle = reinterpret_cast<MemHandle>(addr);
  MemHandle fake_handle = reinterpret_cast<MemHandle>(0xDEAD);
  UbClientHandler::AddrMemRecord rec{};
  rec.addr = addr;
  rec.len = sizeof(int32_t);
  rec.type = MEM_HOST;
  rec.handles[handle] = fake_handle;
  handler.handle_to_mem_record_[engine_handle] = rec;

  EXPECT_EQ(handler.DeregisterMem(engine_handle), PARAM_INVALID);
  ASSERT_TRUE((handler.handle_to_mem_record_.count(engine_handle) > 0U));
  EXPECT_EQ(handler.handle_to_mem_record_.at(engine_handle).handles.size(), 1U);
}

TEST_F(HixlClientUTest, UbClientHandlerRollbackKeepsHandleWhenUnregFails) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  auto handle = static_cast<HixlClientHandle>(&client);
  UbClientHandler handler({{CommType::COMM_TYPE_UB_H2H, handle}});
  MemHandle fake_handle = reinterpret_cast<MemHandle>(0xDEAD);
  handler.mem_handles_[CommType::COMM_TYPE_UB_H2H].push_back(fake_handle);

  const std::map<HixlClientHandle, MemHandle> addr_handles{{handle, fake_handle}};
  EXPECT_EQ(handler.RollbackRegisteredHandles(addr_handles, 0x1000U), PARAM_INVALID);
  ASSERT_EQ(handler.mem_handles_[CommType::COMM_TYPE_UB_H2H].size(), 1U);
  EXPECT_EQ(handler.mem_handles_[CommType::COMM_TYPE_UB_H2H][0], fake_handle);
}

TEST_F(HixlClientUTest, UbClientHandlerRollbackNullHandleClearsMemHandle) {
  UbClientHandler handler({});
  handler.mem_handles_[CommType::COMM_TYPE_UB_D2D].push_back(nullptr);

  const std::map<HixlClientHandle, MemHandle> addr_handles{{reinterpret_cast<HixlClientHandle>(0x1000U), nullptr}};
  EXPECT_EQ(handler.RollbackRegisteredHandles(addr_handles, 0x1000U), SUCCESS);
  EXPECT_TRUE(handler.mem_handles_[CommType::COMM_TYPE_UB_D2D].empty());
}

TEST_F(HixlClientUTest, UbClientHandlerRollbackUnregsSucceededHandle) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  auto handle = static_cast<HixlClientHandle>(&client);
  UbClientHandler handler({{CommType::COMM_TYPE_UB_H2H, handle}});
  int32_t buf = 0;
  const auto info = MakeHostMemInfo(&buf);
  ASSERT_EQ(handler.RegisterMem(info), SUCCESS);
  ASSERT_EQ(handler.mem_handles_[CommType::COMM_TYPE_UB_H2H].size(), 1U);
  const MemHandle mh = handler.mem_handles_[CommType::COMM_TYPE_UB_H2H][0];

  const std::map<HixlClientHandle, MemHandle> addr_handles{{handle, mh}};
  EXPECT_EQ(handler.RollbackRegisteredHandles(addr_handles, info.mem.addr), SUCCESS);
  EXPECT_TRUE(handler.mem_handles_[CommType::COMM_TYPE_UB_H2H].empty());
}

TEST_F(HixlClientUTest, UbClientHandlerSameAddrDifferentTypeKeepsBoth) {
  HixlCSClient host_client;
  HixlCSClient device_client;
  ASSERT_EQ(CreateStatusHostClient(host_client), SUCCESS);
  ASSERT_EQ(CreateStatusHostClient(device_client), SUCCESS);
  UbClientHandler handler({{CommType::COMM_TYPE_UB_H2H, static_cast<HixlClientHandle>(&host_client)},
                           {CommType::COMM_TYPE_UB_D2D, static_cast<HixlClientHandle>(&device_client)}});
  int32_t src = 1;
  int32_t dst = 2;
  const auto host_info = MakeHostMemInfo(&src);
  const auto device_info = MakeDeviceMemInfo(&src);
  ASSERT_EQ(handler.RegisterMem(host_info), SUCCESS);
  ASSERT_EQ(handler.RegisterMem(device_info), SUCCESS);

  const uintptr_t addr = reinterpret_cast<uintptr_t>(&src);
  EXPECT_EQ(handler.handle_to_mem_record_.size(), 2U);
  EXPECT_TRUE((handler.handle_to_mem_record_.count(host_info.mem_handle) > 0U));
  EXPECT_TRUE((handler.handle_to_mem_record_.count(device_info.mem_handle) > 0U));
  EXPECT_TRUE(LocalSegContainsType(handler, addr, sizeof(src), MEM_HOST));
  EXPECT_TRUE(LocalSegContainsType(handler, addr, sizeof(src), MEM_DEVICE));

  auto remote_seg = std::make_shared<Segment>(MEM_DEVICE);
  ASSERT_EQ(remote_seg->AddRange(reinterpret_cast<uintptr_t>(&dst), sizeof(dst)), SUCCESS);
  handler.remote_segments_.push_back(remote_seg);

  EXPECT_EQ(handler.DeregisterMem(host_info.mem_handle), SUCCESS);
  EXPECT_FALSE((handler.handle_to_mem_record_.count(host_info.mem_handle) > 0U));
  EXPECT_TRUE((handler.handle_to_mem_record_.count(device_info.mem_handle) > 0U));
  EXPECT_FALSE(LocalSegContainsType(handler, addr, sizeof(src), MEM_HOST));
  EXPECT_TRUE(LocalSegContainsType(handler, addr, sizeof(src), MEM_DEVICE));

  TransferOpDesc op{addr, reinterpret_cast<uintptr_t>(&dst), sizeof(src)};
  std::map<CommType, std::vector<TransferOpDesc>> table;
  EXPECT_EQ(handler.ClassifyTransfers({op}, table), SUCCESS);
  ASSERT_EQ(table[CommType::COMM_TYPE_UB_D2D].size(), 1U);
  EXPECT_EQ(handler.DeregisterMem(device_info.mem_handle), SUCCESS);
}

TEST_F(HixlClientUTest, UbClientHandlerRegisterMemSameHandleIsIdempotent) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  auto handle = static_cast<HixlClientHandle>(&client);
  UbClientHandler handler({{CommType::COMM_TYPE_UB_H2H, handle}});
  int32_t buf = 0;
  const auto info = MakeHostMemInfo(&buf);
  ASSERT_EQ(handler.RegisterMem(info), SUCCESS);
  ASSERT_EQ(handler.RegisterMem(info), SUCCESS);
  EXPECT_EQ(handler.handle_to_mem_record_.size(), 1U);
  EXPECT_EQ(handler.handle_to_mem_record_.at(info.mem_handle).handles.size(), 1U);
  EXPECT_EQ(handler.DeregisterMem(info.mem_handle), SUCCESS);
}

TEST_F(HixlClientUTest, UbClientHandlerDumpIncludesEndpointPair) {
  auto handle = reinterpret_cast<HixlClientHandle>(0x1234);
  HandlerCreateArgs::EndpointPair pair{MakeUbEp("local_eid", "remote_eid", "device"),
                                       MakeUbEp("remote_eid", "local_eid", "device"), CommType::COMM_TYPE_UB_D2D};
  UbClientHandler handler({{pair.type, handle}}, "local_engine", "remote_engine", {{pair.type, pair}});
  auto log_capture = std::make_shared<llm::LogCaptureStub>();
  const std::string local_pattern = "local_endpoint:{EndpointConfig{protocol: ub_ctp, comm_id: local_eid";
  const std::string remote_pattern = "remote_endpoint:{EndpointConfig{protocol: ub_ctp, comm_id: remote_eid";
  log_capture->AddCapturePattern(local_pattern);
  log_capture->AddCapturePattern(remote_pattern);
  log_capture->SetLevelInfo();
  llm::SlogStub::SetInstance(log_capture);

  handler.Dump("unit test");

  EXPECT_TRUE(log_capture->IsPatternCaptured(local_pattern));
  EXPECT_TRUE(log_capture->IsPatternCaptured(remote_pattern));
  llm::SlogStub::SetInstance(nullptr);
}

TEST_F(HixlClientUTest, UbClientHandlerDumpHandlesMissingEndpointPair) {
  auto handle = reinterpret_cast<HixlClientHandle>(0x1234);
  UbClientHandler handler({{CommType::COMM_TYPE_UB_D2D, handle}});
  auto log_capture = std::make_shared<llm::LogCaptureStub>();
  const std::string pattern = "local_endpoint:{}, remote_endpoint:{}";
  log_capture->AddCapturePattern(pattern);
  log_capture->SetLevelInfo();
  llm::SlogStub::SetInstance(log_capture);

  handler.Dump("unit test");

  EXPECT_TRUE(log_capture->IsPatternCaptured(pattern));
  llm::SlogStub::SetInstance(nullptr);
}

TEST_F(HixlClientUTest, UbClientHandlerLazyTransferSyncLogsUnavailableType) {
  UbClientHandler handler({}, "local_engine", "remote_engine");
  SetupUbHandlerWithSegments(handler);
  handler.handles_.erase(CommType::COMM_TYPE_UB_H2D);
  handler.handles_.erase(CommType::COMM_TYPE_UB_H2H);
  handler.lazy_mode_ = true;
  auto log_capture = std::make_shared<llm::LogCaptureStub>();
  const std::string pattern =
      "Requested communication type:UB_H2H is unavailable, available communication types:UB_D2D,UB_D2H";
  log_capture->AddCapturePattern(pattern);
  log_capture->SetLevelInfo();
  llm::SlogStub::SetInstance(log_capture);

  TransferOpDesc op{0x5100U, 0x7100U, 0x100U};
  EXPECT_EQ(handler.TransferSync({op}, WRITE, kDefaultTimeoutMs), FAILED);

  EXPECT_TRUE(log_capture->IsPatternCaptured(pattern));
  llm::SlogStub::SetInstance(nullptr);
}

TEST_F(HixlClientUTest, UbClientHandlerTransferAsyncLogsUnavailableType) {
  UbClientHandler handler({}, "local_engine", "remote_engine");
  SetupUbHandlerWithSegments(handler);
  handler.handles_.erase(CommType::COMM_TYPE_UB_H2H);
  auto log_capture = std::make_shared<llm::LogCaptureStub>();
  const std::string pattern = "Requested communication type:UB_H2H is unavailable";
  log_capture->AddCapturePattern(pattern);
  log_capture->SetLevelInfo();
  llm::SlogStub::SetInstance(log_capture);

  TransferReq req = nullptr;
  TransferOpDesc op{0x5100U, 0x7100U, 0x100U};
  EXPECT_EQ(handler.TransferAsync({op}, WRITE, req), FAILED);
  EXPECT_EQ(req, nullptr);

  EXPECT_TRUE(log_capture->IsPatternCaptured(pattern));
  llm::SlogStub::SetInstance(nullptr);
}

TEST_F(HixlClientUTest, UbClientHandlerTransferLogsNoAvailableTypes) {
  UbClientHandler handler({}, "local_engine", "remote_engine");
  SetupUbHandlerWithSegments(handler);
  handler.handles_.clear();
  auto log_capture = std::make_shared<llm::LogCaptureStub>();
  const std::string pattern = "Requested communication type:UB_H2H is unavailable, available communication types:none";
  log_capture->AddCapturePattern(pattern);
  log_capture->SetLevelInfo();
  llm::SlogStub::SetInstance(log_capture);

  TransferOpDesc op{0x5100U, 0x7100U, 0x100U};
  EXPECT_EQ(handler.TransferSync({op}, WRITE, kDefaultTimeoutMs), FAILED);

  EXPECT_TRUE(log_capture->IsPatternCaptured(pattern));
  llm::SlogStub::SetInstance(nullptr);
}

TEST_F(HixlClientUTest, UbClientHandlerGetTransferStatusInvalidReq) {
  UbClientHandler handler({});
  handler.async_workers_[reinterpret_cast<TransferReq>(0x1234)] = {};

  TransferStatus status = TransferStatus::WAITING;
  EXPECT_EQ(handler.GetTransferStatus(reinterpret_cast<TransferReq>(0x5678), status), PARAM_INVALID);
  EXPECT_EQ(status, TransferStatus::FAILED);
  EXPECT_EQ(handler.async_workers_.count(reinterpret_cast<TransferReq>(0x1234)), 1U);
}

TEST_F(HixlClientUTest, UbClientHandlerGetTransferStatusWaiting) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  UbClientHandler handler({{CommType::COMM_TYPE_UB_D2D, static_cast<HixlClientHandle>(&client)}});
  uint64_t flag = 0;
  auto *complete_handle = MakeHostCompleteHandle(&flag);
  auto req = reinterpret_cast<TransferReq>(0x1234);
  handler.async_workers_[req] = {{CommType::COMM_TYPE_UB_D2D, reinterpret_cast<TransferReq>(complete_handle)}};

  TransferStatus status = TransferStatus::TIMEOUT;
  EXPECT_EQ(handler.GetTransferStatus(req, status), SUCCESS);
  EXPECT_EQ(status, TransferStatus::WAITING);
  EXPECT_EQ(handler.async_workers_.count(req), 1U);

  handler.async_workers_.clear();
  delete complete_handle;
}

TEST_F(HixlClientUTest, UbClientHandlerTerminalCacheSkipsCompletedSub) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  UbClientHandler handler({{CommType::COMM_TYPE_UB_D2D, static_cast<HixlClientHandle>(&client)}});
  // 跨子请求父记录：sub1 已终态（flag=1），sub2 未终态（flag=0）
  uint64_t flag1 = 1ULL;
  uint64_t flag2 = 0;
  auto *h1 = MakeHostCompleteHandle(&flag1);
  auto *h2 = MakeHostCompleteHandle(&flag2);
  auto req = reinterpret_cast<TransferReq>(0x1234);
  handler.async_workers_[req] = {{CommType::COMM_TYPE_UB_D2D, reinterpret_cast<TransferReq>(h1)},
                                 {CommType::COMM_TYPE_UB_D2D, reinterpret_cast<TransferReq>(h2)}};

  TransferStatus status = TransferStatus::TIMEOUT;
  EXPECT_EQ(handler.GetTransferStatus(req, status), SUCCESS);
  EXPECT_EQ(status, TransferStatus::WAITING);

  // sub1 首查即终态：CS 层在 CheckStatusHost 中已 delete 该句柄（hixl_cs_client.cc ReleaseCompleteHandle）。
  // 终态缓存保证后续查询不再下查 sub1——若无缓存，下次查询将触碰已释放内存（UAF）
  flag2 = 1ULL;
  EXPECT_EQ(handler.GetTransferStatus(req, status), SUCCESS);
  EXPECT_EQ(status, TransferStatus::COMPLETED);
  EXPECT_EQ(handler.async_workers_.count(req), 0U);
}

TEST_F(HixlClientUTest, UbClientHandlerGetTransferStatusCompleted) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  UbClientHandler handler({{CommType::COMM_TYPE_UB_D2D, static_cast<HixlClientHandle>(&client)}});
  uint64_t flag = 1ULL;
  auto req = reinterpret_cast<TransferReq>(0x1234);
  handler.async_workers_[req] = {
      {CommType::COMM_TYPE_UB_D2D, reinterpret_cast<TransferReq>(MakeHostCompleteHandle(&flag))}};

  TransferStatus status = TransferStatus::TIMEOUT;
  EXPECT_EQ(handler.GetTransferStatus(req, status), SUCCESS);
  EXPECT_EQ(status, TransferStatus::COMPLETED);
  EXPECT_EQ(handler.async_workers_.count(req), 0U);
}

TEST_F(HixlClientUTest, UbHandlerClassifyD2D) {
  UbClientHandler handler({});
  SetupUbHandlerWithSegments(handler);

  TransferOpDesc op{0x1100, 0x3100, 0x100};
  std::map<CommType, std::vector<TransferOpDesc>> table;
  EXPECT_EQ(handler.ClassifyTransfers({op}, table), SUCCESS);
  VerifyClassifyResult(table, CommType::COMM_TYPE_UB_D2D, 0x1100U);

  handler.local_segments_.clear();
  handler.remote_segments_.clear();
  handler.handles_.clear();
}

TEST_F(HixlClientUTest, UbHandlerClassifyD2H) {
  UbClientHandler handler({});
  SetupUbHandlerWithSegments(handler);

  TransferOpDesc op{0x1100, 0x7100, 0x100};
  std::map<CommType, std::vector<TransferOpDesc>> table;
  EXPECT_EQ(handler.ClassifyTransfers({op}, table), SUCCESS);
  VerifyClassifyResult(table, CommType::COMM_TYPE_UB_D2H, 0x1100U);

  handler.local_segments_.clear();
  handler.remote_segments_.clear();
  handler.handles_.clear();
}

TEST_F(HixlClientUTest, UbHandlerClassifyH2D) {
  UbClientHandler handler({});
  SetupUbHandlerWithSegments(handler);

  TransferOpDesc op{0x5100, 0x3100, 0x100};
  std::map<CommType, std::vector<TransferOpDesc>> table;
  EXPECT_EQ(handler.ClassifyTransfers({op}, table), SUCCESS);
  VerifyClassifyResult(table, CommType::COMM_TYPE_UB_H2D, 0x5100U);

  handler.local_segments_.clear();
  handler.remote_segments_.clear();
  handler.handles_.clear();
}

TEST_F(HixlClientUTest, UbHandlerClassifyH2H) {
  UbClientHandler handler({});
  SetupUbHandlerWithSegments(handler);

  TransferOpDesc op{0x5100, 0x7100, 0x100};
  std::map<CommType, std::vector<TransferOpDesc>> table;
  EXPECT_EQ(handler.ClassifyTransfers({op}, table), SUCCESS);
  VerifyClassifyResult(table, CommType::COMM_TYPE_UB_H2H, 0x5100U);

  handler.local_segments_.clear();
  handler.remote_segments_.clear();
  handler.handles_.clear();
}

TEST_F(HixlClientUTest, UbHandlerClassifyLocalAddrOverflow) {
  UbClientHandler handler({});
  SetupUbHandlerWithSegments(handler);

  TransferOpDesc op{static_cast<uintptr_t>(UINTPTR_MAX) - 10U, 0x3100, 20U};
  std::map<CommType, std::vector<TransferOpDesc>> table;
  EXPECT_EQ(handler.ClassifyTransfers({op}, table), PARAM_INVALID);

  handler.local_segments_.clear();
  handler.remote_segments_.clear();
  handler.handles_.clear();
}

// Verify explicit direct priority precedes CLOS wildcard endpoints.
TEST_F(HixlClientUTest, EndpointMatcherDstEidPriorityTest) {
  std::vector<EndpointConfig> remote = {MakeUbEp("remote_1", "eid_x", "device"),
                                        MakeUbEp("remote_2", "", "device", "default")};
  // Keep distinct planes so the direct peer cannot be confused with the CLOS wildcard.
  std::vector<EndpointConfig> local = {MakeUbEp("wildcard", "", "device", "default"),
                                       MakeUbEp("eid_x", "remote_1", "device"),
                                       MakeUbEp("host_local", "", "host", "host_plane")};

  std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
  HandlerCreateArgs::HandlerType handler_type;
  Status st = EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type,
                                              MakeLinkPriorityConfig(LinkType::PEER2PEER));
  EXPECT_EQ(st, SUCCESS);
  EXPECT_EQ(handler_type, HandlerCreateArgs::HandlerType::UB);
  // The configured direct pair fills the D2D slot before the CLOS wildcard.
  ASSERT_EQ(matched_pairs.size(), 1U);
  EXPECT_EQ(matched_pairs[0].local.comm_id, "eid_x");
  EXPECT_EQ(matched_pairs[0].local.dst_eid, "remote_1");
  EXPECT_EQ(matched_pairs[0].remote.comm_id, "remote_1");
  EXPECT_EQ(matched_pairs[0].remote.dst_eid, "eid_x");
  EXPECT_EQ(matched_pairs[0].type, CommType::COMM_TYPE_UB_D2D);
}

TEST_F(HixlClientUTest, EndpointMatcherPrefersPg0InGeneratorOrderTest) {
  std::vector<EndpointConfig> local;
  for (size_t i = 0; i < 7U; ++i) {
    local.push_back(MakeUbEp("local_head_" + std::to_string(i), "unmatched_head_" + std::to_string(i), "device",
                             "head_plane_" + std::to_string(i)));
  }
  local.push_back(MakeUbEp("local_device_pg0", "", "device", "plane_pg_0"));
  local.push_back(MakeUbEp("local_device_pg1", "", "device", "plane_pg_1"));
  local.push_back(MakeUbEp("local_host_pg0", "", "host", "plane_pg_0"));
  local.push_back(MakeUbEp("local_host_pg1", "", "host", "plane_pg_1"));
  for (size_t i = 0; i < 9U; ++i) {
    local.push_back(MakeUbEp("local_tail_" + std::to_string(i), "unmatched_tail_" + std::to_string(i), "device",
                             "tail_plane_" + std::to_string(i)));
  }
  std::vector<EndpointConfig> remote = {MakeUbEp("remote_device_pg0", "", "device", "plane_pg_0"),
                                        MakeUbEp("remote_device_pg1", "", "device", "plane_pg_1"),
                                        MakeUbEp("remote_host_pg0", "", "host", "plane_pg_0"),
                                        MakeUbEp("remote_host_pg1", "", "host", "plane_pg_1")};

  std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
  HandlerCreateArgs::HandlerType handler_type;
  ASSERT_EQ(EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type), SUCCESS);
  EXPECT_EQ(handler_type, HandlerCreateArgs::HandlerType::UB);
  ASSERT_EQ(matched_pairs.size(), 4U);
  for (const auto &pair : matched_pairs) {
    EXPECT_EQ(pair.local.plane, "plane_pg_0");
    EXPECT_EQ(pair.remote.plane, "plane_pg_0");
  }
}

TEST_F(HixlClientUTest, EndpointMatcherPrefersPg0WhenPg1ComesFirstTest) {
  std::vector<EndpointConfig> local = {
      MakeUbEp("local_device_pg1", "", "device", "plane_pg_1"), MakeUbEp("local_host_pg1", "", "host", "plane_pg_1"),
      MakeUbEp("local_device_pg0", "", "device", "plane_pg_0"), MakeUbEp("local_host_pg0", "", "host", "plane_pg_0")};
  std::vector<EndpointConfig> remote = {
      MakeUbEp("remote_device_pg1", "", "device", "plane_pg_1"), MakeUbEp("remote_host_pg1", "", "host", "plane_pg_1"),
      MakeUbEp("remote_device_pg0", "", "device", "plane_pg_0"), MakeUbEp("remote_host_pg0", "", "host", "plane_pg_0")};

  std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
  HandlerCreateArgs::HandlerType handler_type;
  ASSERT_EQ(EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type), SUCCESS);
  EXPECT_EQ(handler_type, HandlerCreateArgs::HandlerType::UB);
  ASSERT_EQ(matched_pairs.size(), 4U);
  std::map<CommType, size_t> type_counts;
  for (const auto &pair : matched_pairs) {
    EXPECT_EQ(pair.local.plane, "plane_pg_0");
    EXPECT_EQ(pair.remote.plane, "plane_pg_0");
    ++type_counts[pair.type];
  }
  for (const auto type : {CommType::COMM_TYPE_UB_D2D, CommType::COMM_TYPE_UB_D2H, CommType::COMM_TYPE_UB_H2D,
                          CommType::COMM_TYPE_UB_H2H}) {
    EXPECT_EQ(type_counts[type], 1U);
  }
}

TEST_F(HixlClientUTest, EndpointMatcherPreservesOrderWithinSameDstAndPlanePriorityTest) {
  for (const std::string &dst_eid : {std::string(""), std::string("remote_device")}) {
    std::vector<EndpointConfig> local;
    for (size_t i = 0; i < 20U; ++i) {
      local.push_back(MakeUbEp("local_device_" + std::to_string(i), dst_eid, "device", "plane_pg_0"));
    }
    std::vector<EndpointConfig> remote = {MakeUbEp("remote_device", "", "device", "plane_pg_0")};

    std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
    HandlerCreateArgs::HandlerType handler_type;
    ASSERT_EQ(EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type), SUCCESS);
    ASSERT_EQ(matched_pairs.size(), 1U);
    EXPECT_EQ(matched_pairs[0].local.comm_id, "local_device_0");
    EXPECT_EQ(matched_pairs[0].remote.comm_id, "remote_device");
    EXPECT_EQ(matched_pairs[0].type, CommType::COMM_TYPE_UB_D2D);
  }
}

TEST_F(HixlClientUTest, EndpointMatcherLinkPrioritySelectsD2DWithoutChangingOtherDirections) {
  for (const bool with_host : {false, true}) {
    std::vector<EndpointConfig> local = {MakeUbEp("local_direct", "remote_direct", "device", "mesh"),
                                         MakeUbEp("local_pg1", "", "device", "plane_pg_1"),
                                         MakeUbEp("local_pg0", "", "device", "plane_pg_0")};
    std::vector<EndpointConfig> remote = {MakeUbEp("remote_direct", "local_direct", "device", "mesh"),
                                          MakeUbEp("remote_pg1", "", "device", "plane_pg_1"),
                                          MakeUbEp("remote_pg0", "", "device", "plane_pg_0")};
    if (with_host) {
      local.push_back(MakeUbEp("local_host", "", "host", "mesh"));
      remote.push_back(MakeUbEp("remote_host", "", "host", "mesh"));
    }
    for (const auto priority : {LinkType::PEER2NET, LinkType::PEER2PEER}) {
      std::vector<HandlerCreateArgs::EndpointPair> pairs;
      HandlerCreateArgs::HandlerType handler;
      ASSERT_EQ(EndpointMatcher::MatchEndpoints(local, remote, pairs, handler, MakeLinkPriorityConfig(priority)),
                SUCCESS);
      EXPECT_EQ(handler, with_host ? HandlerCreateArgs::HandlerType::UB : HandlerCreateArgs::HandlerType::DIRECT);
      // The mesh device peer targets local_direct, so this fixture has no H2D pair.
      ASSERT_EQ(pairs.size(), with_host ? 3U : 1U);
      for (const auto &pair : pairs) {
        if (pair.type == CommType::COMM_TYPE_UB_D2D) {
          EXPECT_EQ(pair.local.comm_id, priority == LinkType::PEER2NET ? "local_pg0" : "local_direct");
        } else {
          EXPECT_EQ(pair.local.plane, "mesh");
        }
      }
    }
    std::vector<HandlerCreateArgs::EndpointPair> pairs;
    HandlerCreateArgs::HandlerType handler;
    ASSERT_EQ(EndpointMatcher::MatchEndpoints(local, remote, pairs, handler), SUCCESS);
    EXPECT_EQ(pairs.front().local.comm_id, "local_pg0");
  }
}

TEST_F(HixlClientUTest, EndpointMatcherLinkPriorityFallsBackWhenPreferredTypeCannotMatch) {
  const std::vector<EndpointConfig> local = {MakeUbEp("local_direct", "remote_direct", "device", "mesh"),
                                             MakeUbEp("local_pg1", "", "device", "plane_pg_1"),
                                             MakeUbEp("local_pg0", "", "device", "plane_pg_0")};
  for (const auto priority : {LinkType::PEER2NET, LinkType::PEER2PEER}) {
    for (const bool only_pg : {false, true}) {
      std::vector<EndpointConfig> remote =
          only_pg ? std::vector<EndpointConfig>{MakeUbEp("remote_pg1", "", "device", "plane_pg_1")}
                  : std::vector<EndpointConfig>{MakeUbEp("remote_direct", "local_direct", "device", "mesh")};
      std::vector<HandlerCreateArgs::EndpointPair> pairs;
      HandlerCreateArgs::HandlerType handler;
      ASSERT_EQ(EndpointMatcher::MatchEndpoints(local, remote, pairs, handler, MakeLinkPriorityConfig(priority)),
                SUCCESS);
      ASSERT_EQ(pairs.size(), 1U);
      EXPECT_EQ(pairs[0].local.comm_id, only_pg ? "local_pg1" : "local_direct");
    }
  }
}

TEST_F(HixlClientUTest, EndpointMatcherLogsPreferredLinkStatusAndBothCandidateCounts) {
  const std::vector<std::string> statuses = {"no_local_candidate", "no_remote_candidate", "no_matching_pair",
                                             "matched"};
  for (const auto priority : {LinkType::PEER2NET, LinkType::PEER2PEER}) {
    for (size_t scenario = 0; scenario < statuses.size(); ++scenario) {
      SCOPED_TRACE(statuses[scenario]);
      std::vector<EndpointConfig> local = {MakeUbEp("local_pg", "", "device", "plane_pg_0"),
                                           MakeUbEp("local_direct", "remote_direct", "device", "mesh")};
      std::vector<EndpointConfig> remote = {MakeUbEp("remote_pg", "", "device", "plane_pg_0"),
                                            MakeUbEp("remote_direct", "local_direct", "device", "mesh")};
      const size_t index = priority == LinkType::PEER2NET ? 0U : 1U;
      if (scenario == 0U) {
        local.erase(local.begin() + index);
      } else if (scenario == 1U) {
        remote.erase(remote.begin() + index);
      } else if (scenario == 2U) {
        remote[index].plane = priority == LinkType::PEER2NET ? "plane_pg_1" : "mesh";
        remote[index].dst_eid = priority == LinkType::PEER2PEER ? "unmatched" : "";
      }
      auto capture = std::make_shared<llm::LogCaptureStub>();
      capture->AddCapturePattern("EndpointMatcher D2D priority:");
      capture->SetLevelInfo();
      std::vector<HandlerCreateArgs::EndpointPair> pairs;
      HandlerCreateArgs::HandlerType handler;
      llm::SlogStub::SetInstance(capture);
      const Status ret =
          EndpointMatcher::MatchEndpoints(local, remote, pairs, handler, MakeLinkPriorityConfig(priority));
      llm::SlogStub::SetInstance(nullptr);
      ASSERT_EQ(ret, SUCCESS);
      ASSERT_EQ(pairs.size(), 1U);
      const std::string selected = pairs[0].local.dst_eid.empty() ? "PEER2NET" : "PEER2PEER";
      const auto &captured = capture->GetCapturedLogs();
      const auto it = std::find_if(captured.begin(), captured.end(), [](const std::string &log) {
        return log.find("EndpointMatcher D2D priority:") != std::string::npos;
      });
      ASSERT_NE(it, captured.end());
      const std::string &log = *it;
      EXPECT_NE(log.find("selected:" + selected + ", preferred_status:" + statuses[scenario]), std::string::npos);
      EXPECT_NE(log.find("local PEER2NET candidates:" + std::to_string(scenario == 0U && index == 0U ? 0 : 1)),
                std::string::npos);
      EXPECT_NE(log.find("local PEER2PEER candidates:" + std::to_string(scenario == 0U && index == 1U ? 0 : 1)),
                std::string::npos);
      EXPECT_NE(log.find("remote PEER2NET candidates:" + std::to_string(scenario == 1U && index == 0U ? 0 : 1)),
                std::string::npos);
      EXPECT_NE(log.find("remote PEER2PEER candidates:" + std::to_string(scenario == 1U && index == 1U ? 0 : 1)),
                std::string::npos);
    }
  }
}

TEST_F(HixlClientUTest, EndpointMatcherLinkPriorityUsesOnlyAvailableTypeAndKeepsPgOrder) {
  for (const auto *plane : {"mesh", "plane_pg_0", "other"}) {
    const std::string dst = std::string(plane) == "mesh" ? "remote" : "";
    std::vector<EndpointConfig> local = {MakeUbEp("local", dst, "device", plane)};
    std::vector<EndpointConfig> remote = {MakeUbEp("remote", "", "device", plane)};
    if (std::string(plane) == "plane_pg_0") {
      local.insert(local.begin(), MakeUbEp("local_pg1", "", "device", "plane_pg_1"));
      remote.insert(remote.begin(), MakeUbEp("remote_pg1", "", "device", "plane_pg_1"));
    }
    for (const auto priority : {LinkType::PEER2NET, LinkType::PEER2PEER}) {
      std::vector<HandlerCreateArgs::EndpointPair> pairs;
      HandlerCreateArgs::HandlerType handler;
      ASSERT_EQ(EndpointMatcher::MatchEndpoints(local, remote, pairs, handler, MakeLinkPriorityConfig(priority)),
                SUCCESS);
      ASSERT_EQ(pairs.size(), 1U);
      EXPECT_EQ(pairs[0].local.comm_id, "local");
      EXPECT_EQ(pairs[0].remote.comm_id, "remote");
    }
  }
}

TEST_F(HixlClientUTest, EndpointMatcherClassifiesLinksWithoutFixedPlaneNames) {
  for (const auto *plane : {"plane_pg_2", "renamed_clos_plane", ""}) {
    for (const auto priority : {LinkType::PEER2NET, LinkType::PEER2PEER}) {
      SCOPED_TRACE(plane);
      const std::vector<EndpointConfig> local = {MakeUbEp("local_direct", "remote_direct", "device", "direct_plane"),
                                                 MakeUbEp("local_other", "", "device", plane)};
      const std::vector<EndpointConfig> remote = {MakeUbEp("remote_direct", "local_direct", "device", "direct_plane"),
                                                  MakeUbEp("remote_other", "", "device", plane)};
      auto capture = std::make_shared<llm::LogCaptureStub>();
      capture->AddCapturePattern("EndpointMatcher D2D priority:");
      capture->SetLevelInfo();
      std::vector<HandlerCreateArgs::EndpointPair> pairs;
      HandlerCreateArgs::HandlerType handler;
      auto config = MakeLinkPriorityConfig(priority);
      config.channel_pool.max_channel = 100U;
      llm::SlogStub::SetInstance(capture);
      const auto ret = EndpointMatcher::MatchEndpoints(local, remote, pairs, handler, config);
      llm::SlogStub::SetInstance(nullptr);
      ASSERT_EQ(ret, SUCCESS);
      ASSERT_EQ(pairs.size(), 1U);
      const bool has_plane = plane[0] != '\0';
      const bool select_clos = has_plane && priority == LinkType::PEER2NET;
      EXPECT_EQ(pairs[0].local.comm_id, select_clos ? "local_other" : "local_direct");
      EXPECT_EQ(pairs[0].remote.comm_id, select_clos ? "remote_other" : "remote_direct");
      EXPECT_EQ(pairs[0].type, CommType::COMM_TYPE_UB_D2D);
      const std::string count = has_plane ? "1" : "0";
      bool found = false;
      for (const auto &log : capture->GetCapturedLogs()) {
        found = found || (log.find("local PEER2NET candidates:" + count) != std::string::npos &&
                          log.find("remote PEER2NET candidates:" + count) != std::string::npos &&
                          log.find("local PEER2PEER candidates:1") != std::string::npos &&
                          log.find("remote PEER2PEER candidates:1") != std::string::npos);
      }
      EXPECT_TRUE(found);
    }
  }
}

TEST_F(HixlClientUTest, EndpointMatcherSelectsValidClosOrDirectEndpointsByPriority) {
  // CLOS PG endpoints have empty dst_eid; direct endpoints have reciprocal dst_eid and no PG plane.
  const std::vector<EndpointConfig> local = {MakeUbEp("local_pg1", "", "device", "plane_pg_1"),
                                             MakeUbEp("local_direct", "remote_direct", "device"),
                                             MakeUbEp("local_pg0", "", "device", "plane_pg_0")};
  const std::vector<EndpointConfig> remote = {MakeUbEp("remote_pg1", "", "device", "plane_pg_1"),
                                              MakeUbEp("remote_direct", "local_direct", "device"),
                                              MakeUbEp("remote_pg0", "", "device", "plane_pg_0")};
  for (const auto *priority : {"default", "PEER2NET", "PEER2PEER"}) {
    SCOPED_TRACE(priority);
    const bool direct = std::string(priority) == "PEER2PEER";
    std::vector<HandlerCreateArgs::EndpointPair> pairs;
    HandlerCreateArgs::HandlerType handler;
    Status ret;
    if (std::string(priority) == "default") {
      ret = EndpointMatcher::MatchEndpoints(local, remote, pairs, handler);
    } else {
      ret = EndpointMatcher::MatchEndpoints(local, remote, pairs, handler,
                                            MakeLinkPriorityConfig(direct ? LinkType::PEER2PEER : LinkType::PEER2NET));
    }
    ASSERT_EQ(ret, SUCCESS);
    ASSERT_EQ(pairs.size(), 1U);
    EXPECT_EQ(handler, HandlerCreateArgs::HandlerType::DIRECT);
    EXPECT_EQ(pairs[0].type, CommType::COMM_TYPE_UB_D2D);
    EXPECT_EQ(pairs[0].local.comm_id, direct ? "local_direct" : "local_pg0");
    EXPECT_EQ(pairs[0].remote.comm_id, direct ? "remote_direct" : "remote_pg0");
    EXPECT_EQ(pairs[0].local.plane, direct ? "" : "plane_pg_0");
    EXPECT_EQ(pairs[0].remote.plane, direct ? "" : "plane_pg_0");
    EXPECT_EQ(pairs[0].local.dst_eid, direct ? "remote_direct" : "");
    EXPECT_EQ(pairs[0].remote.dst_eid, direct ? "local_direct" : "");
  }
}

TEST_F(HixlClientUTest, EndpointMatcherFallsBackToPg1WhenPg0DoesNotMatchTest) {
  std::vector<EndpointConfig> local = {MakeUbEp("local_pg1", "", "device", "plane_pg_1"),
                                       MakeUbEp("local_pg0", "", "device", "plane_pg_0")};
  std::vector<EndpointConfig> remote = {MakeUbEp("remote_pg1", "", "device", "plane_pg_1")};

  std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
  HandlerCreateArgs::HandlerType handler_type;
  ASSERT_EQ(EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type), SUCCESS);
  ASSERT_EQ(matched_pairs.size(), 1U);
  EXPECT_EQ(matched_pairs[0].local.comm_id, "local_pg1");
  EXPECT_EQ(matched_pairs[0].remote.comm_id, "remote_pg1");
  EXPECT_EQ(matched_pairs[0].type, CommType::COMM_TYPE_UB_D2D);
}

TEST_F(HixlClientUTest, EndpointMatcherUsesPgPlaneWhenDirectEidsDoNotMatch) {
  std::vector<EndpointConfig> local = {MakeUbEp("local_direct", "other_remote", "device"),
                                       MakeUbEp("local_pg", "", "device", "plane_pg_0"),
                                       MakeUbEp("host_local", "", "host", "host_plane")};
  std::vector<EndpointConfig> remote = {MakeUbEp("remote_direct", "other_local", "device"),
                                        MakeUbEp("remote_pg", "", "device", "plane_pg_0")};

  for (const auto priority : {LinkType::PEER2NET, LinkType::PEER2PEER}) {
    std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
    HandlerCreateArgs::HandlerType handler_type;
    ASSERT_EQ(
        EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type, MakeLinkPriorityConfig(priority)),
        SUCCESS);
    ASSERT_EQ(matched_pairs.size(), 1U);
    EXPECT_EQ(matched_pairs[0].local.comm_id, "local_pg");
    EXPECT_EQ(matched_pairs[0].remote.comm_id, "remote_pg");
    EXPECT_EQ(matched_pairs[0].local.plane, "plane_pg_0");
    EXPECT_EQ(matched_pairs[0].type, CommType::COMM_TYPE_UB_D2D);
  }
}

TEST_F(HixlClientUTest, EndpointMatcherDoesNotUseUbCtpAcrossSuperPods) {
  std::vector<EndpointConfig> local = {MakeUbEp("local_pg", "", "device", "plane_pg_0")};
  std::vector<EndpointConfig> remote = {MakeUbEp("remote_pg", "", "device", "plane_pg_0")};
  remote[0].net_instance_id = "superpod2-2";

  std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
  HandlerCreateArgs::HandlerType handler_type;
  EXPECT_EQ(EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type), PARAM_INVALID);
  EXPECT_TRUE(matched_pairs.empty());
}

// 所有local dst_eid和plane相同时保留输入顺序，匹配不受影响
TEST_F(HixlClientUTest, EndpointMatcherAllDstEidEmptyTest) {
  std::vector<EndpointConfig> remote = {MakeUbEp("remote_1", "", "device", "default"),
                                        MakeUbEp("remote_2", "", "host", "default")};
  std::vector<EndpointConfig> local = {MakeUbEp("local_1", "", "device", "default"),
                                       MakeUbEp("local_2", "", "host", "default")};
  MatchAndVerify(local, remote, 4U, HandlerCreateArgs::HandlerType::UB);
}

// 所有local dst_eid都非空时排序也不影响匹配结果
TEST_F(HixlClientUTest, EndpointMatcherAllDstEidNonEmptyTest) {
  std::vector<EndpointConfig> remote = {MakeUbEp("remote_1", "l1_eid", "device"),
                                        MakeUbEp("remote_2", "l2_eid", "host")};
  std::vector<EndpointConfig> local = {MakeUbEp("l1_eid", "remote_1", "device"),
                                       MakeUbEp("l2_eid", "remote_2", "host")};
  MatchAndVerify(local, remote, 2U, HandlerCreateArgs::HandlerType::UB);
}

TEST_F(HixlClientUTest, EndpointExchangeExpandsCommonHostForDeviceToHostMatchTest) {
  std::vector<EndpointConfig> physical_remote = {
      MakeUbEp("common-host-eid", "eid-first;eid-middle;eid-last", kPlacementHost, "plane-a")};
  std::string msg_str;
  ASSERT_EQ(EndpointGenerator::SerializeEndpointConfigList(physical_remote, msg_str), SUCCESS);
  std::vector<EndpointConfig> remote;
  ASSERT_EQ(EndpointGenerator::DeserializeEndpointConfigList(msg_str, remote), SUCCESS);
  ASSERT_EQ(physical_remote.size(), 1U);
  ASSERT_EQ(remote.size(), 3U);

  std::vector<EndpointConfig> local = {MakeUbEp("eid-middle", "", kPlacementDevice, "plane-a")};

  std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
  HandlerCreateArgs::HandlerType handler_type;
  ASSERT_EQ(EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type), SUCCESS);
  ASSERT_EQ(matched_pairs.size(), 1U);
  EXPECT_EQ(matched_pairs[0].local.comm_id, "eid-middle");
  EXPECT_EQ(matched_pairs[0].remote.comm_id, "common-host-eid");
  EXPECT_EQ(matched_pairs[0].type, CommType::COMM_TYPE_UB_D2H);
}

TEST_F(HixlClientUTest, EndpointMatcherKeepsPhysicalCommonHostForHostToDeviceMatchTest) {
  std::vector<EndpointConfig> remote = {MakeUbEp("eid-middle", "common-host-eid", kPlacementDevice, "plane-a")};
  std::vector<EndpointConfig> local = {
      MakeUbEp("common-host-eid", "eid-first;eid-middle;eid-last", kPlacementHost, "plane-a")};

  std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
  HandlerCreateArgs::HandlerType handler_type;
  ASSERT_EQ(EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type), SUCCESS);
  ASSERT_EQ(matched_pairs.size(), 1U);
  EXPECT_EQ(matched_pairs[0].local.comm_id, "common-host-eid");
  EXPECT_EQ(matched_pairs[0].remote.comm_id, "eid-middle");
  EXPECT_EQ(matched_pairs[0].type, CommType::COMM_TYPE_UB_H2D);
}

TEST_F(HixlClientUTest, EndpointMatcherSameServerHostUbCreatesLoopbackH2H) {
  std::vector<EndpointConfig> local = {MakeUbHostEpWithServerId("local_host_eid", "server-0")};
  std::vector<EndpointConfig> remote = {MakeUbHostEpWithServerId("remote_host_eid", "server-0")};

  std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
  HandlerCreateArgs::HandlerType handler_type;
  EXPECT_EQ(EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type), SUCCESS);
  EXPECT_EQ(handler_type, HandlerCreateArgs::HandlerType::UB);
  ASSERT_EQ(matched_pairs.size(), 1U);
  EXPECT_EQ(matched_pairs[0].type, CommType::COMM_TYPE_UB_H2H);
  EXPECT_EQ(matched_pairs[0].local.comm_id, "remote_host_eid");
  EXPECT_EQ(matched_pairs[0].remote.comm_id, "remote_host_eid");
}

TEST_F(HixlClientUTest, EndpointMatcherDifferentServerHostUbKeepsNormalMatching) {
  std::vector<EndpointConfig> local = {MakeUbHostEpWithServerId("local_host_eid", "server-0")};
  std::vector<EndpointConfig> remote = {MakeUbHostEpWithServerId("remote_host_eid", "server-1")};

  std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
  HandlerCreateArgs::HandlerType handler_type;
  EXPECT_EQ(EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type), SUCCESS);
  EXPECT_EQ(handler_type, HandlerCreateArgs::HandlerType::UB);
  ASSERT_EQ(matched_pairs.size(), 1U);
  EXPECT_EQ(matched_pairs[0].type, CommType::COMM_TYPE_UB_H2H);
  EXPECT_EQ(matched_pairs[0].local.comm_id, "local_host_eid");
  EXPECT_EQ(matched_pairs[0].remote.comm_id, "remote_host_eid");
}

TEST_F(HixlClientUTest, EndpointMatcherEmptyServerIdHostUbKeepsNormalMatching) {
  std::vector<EndpointConfig> local = {MakeUbHostEpWithServerId("local_host_eid", "server-0")};
  std::vector<EndpointConfig> remote = {MakeUbHostEpWithServerId("remote_host_eid", "")};

  std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
  HandlerCreateArgs::HandlerType handler_type;
  EXPECT_EQ(EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type), SUCCESS);
  EXPECT_EQ(handler_type, HandlerCreateArgs::HandlerType::UB);
  ASSERT_EQ(matched_pairs.size(), 1U);
  EXPECT_EQ(matched_pairs[0].type, CommType::COMM_TYPE_UB_H2H);
  EXPECT_EQ(matched_pairs[0].local.comm_id, "local_host_eid");
  EXPECT_EQ(matched_pairs[0].remote.comm_id, "remote_host_eid");
}

TEST_F(HixlClientUTest, EndpointMatcherCrossInstancePrefersUboe) {
  std::vector<EndpointConfig> local = {MakeDirectEp(kProtocolUboe, "superpod2-2"),
                                       MakeDirectEp(kProtocolUbRtp, "superpod2-2"),
                                       MakeDirectEp(kProtocolRoce, "superpod2-2")};
  std::vector<EndpointConfig> remote = {MakeDirectEp(kProtocolUboe, "superpod1-1"),
                                        MakeDirectEp(kProtocolUbRtp, "superpod1-1"),
                                        MakeDirectEp(kProtocolRoce, "superpod1-1")};
  MatchAndVerifyCommType(local, remote, CommType::COMM_TYPE_UBOE);
}

TEST_F(HixlClientUTest, EndpointMatcherCrossInstancePrefersUbgWhenNoUboe) {
  std::vector<EndpointConfig> local = {MakeDirectEp(kProtocolUbRtp, "superpod2-2"),
                                       MakeDirectEp(kProtocolRoce, "superpod2-2")};
  std::vector<EndpointConfig> remote = {MakeDirectEp(kProtocolUbRtp, "superpod1-1"),
                                        MakeDirectEp(kProtocolRoce, "superpod1-1")};
  MatchAndVerifyCommType(local, remote, CommType::COMM_TYPE_UBG);
}

TEST_F(HixlClientUTest, EndpointMatcherCrossInstanceFallsBackToDeviceRoce) {
  std::vector<EndpointConfig> local = {MakeDirectEp(kProtocolRoce, "superpod2-2")};
  std::vector<EndpointConfig> remote = {MakeDirectEp(kProtocolRoce, "superpod1-1")};
  MatchAndVerifyCommType(local, remote, CommType::COMM_TYPE_ROCE);
}

TEST_F(HixlClientUTest, EndpointMatcherSameInstanceUbPreemptsDirectPriority) {
  std::vector<EndpointConfig> local = {
      MakeUbEp("local_1", "", "device", "default"), MakeUbEp("local_2", "", "host", "default"),
      MakeDirectEp(kProtocolHccs, kPlacementDevice), MakeDirectEp(kProtocolUboe, kPlacementDevice)};
  std::vector<EndpointConfig> remote = {
      MakeUbEp("remote_1", "", "device", "default"), MakeUbEp("remote_2", "", "host", "default"),
      MakeDirectEp(kProtocolHccs, kPlacementDevice), MakeDirectEp(kProtocolUboe, kPlacementDevice)};

  std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
  HandlerCreateArgs::HandlerType handler_type;
  Status st = EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type);
  EXPECT_EQ(st, SUCCESS);
  EXPECT_EQ(handler_type, HandlerCreateArgs::HandlerType::UB);
  ASSERT_EQ(matched_pairs.size(), 4U);
}

TEST_F(HixlClientUTest, EndpointMatcherSameInstancePrefersHccs) {
  std::vector<EndpointConfig> local = {
      MakeDirectEp(kProtocolHccs, "superpod1-1"), MakeDirectEp(kProtocolUboe, "superpod1-1"),
      MakeDirectEp(kProtocolUbRtp, "superpod1-1"), MakeDirectEp(kProtocolRoce, "superpod1-1")};
  std::vector<EndpointConfig> remote = local;
  MatchAndVerifyCommType(local, remote, CommType::COMM_TYPE_HCCS);
}

TEST_F(HixlClientUTest, EndpointMatcherSameInstanceFallsBackToUboe) {
  std::vector<EndpointConfig> local = {MakeDirectEp(kProtocolUboe, "superpod1-1"),
                                       MakeDirectEp(kProtocolUbRtp, "superpod1-1"),
                                       MakeDirectEp(kProtocolRoce, "superpod1-1")};
  std::vector<EndpointConfig> remote = local;
  MatchAndVerifyCommType(local, remote, CommType::COMM_TYPE_UBOE);
}

TEST_F(HixlClientUTest, EndpointMatcherSameInstanceFallsBackToUbg) {
  std::vector<EndpointConfig> local = {MakeDirectEp(kProtocolUbRtp, "superpod1-1"),
                                       MakeDirectEp(kProtocolRoce, "superpod1-1")};
  std::vector<EndpointConfig> remote = local;
  MatchAndVerifyCommType(local, remote, CommType::COMM_TYPE_UBG);
}

TEST_F(HixlClientUTest, EndpointMatcherSameInstanceFallsBackToDeviceRoce) {
  std::vector<EndpointConfig> local = {MakeDirectEp(kProtocolRoce, "superpod1-1")};
  std::vector<EndpointConfig> remote = local;
  MatchAndVerifyCommType(local, remote, CommType::COMM_TYPE_ROCE);
}

TEST_F(HixlClientUTest, EndpointMatcherSameInstancePrefersUbBeforeScaleOut) {
  std::vector<EndpointConfig> local = {
      MakeUbEp("local_1", "remote_1", "device"), MakeUbEp("local_2", "remote_2", "host"),
      MakeDirectEp(kProtocolUbRtp, "superpod1-1"), MakeDirectEp(kProtocolRoce, "superpod1-1")};
  std::vector<EndpointConfig> remote = {
      MakeUbEp("remote_1", "local_1", "device"), MakeUbEp("remote_2", "local_2", "host"),
      MakeDirectEp(kProtocolUbRtp, "superpod1-1"), MakeDirectEp(kProtocolRoce, "superpod1-1")};
  MatchAndVerify(local, remote, 2U, HandlerCreateArgs::HandlerType::UB);
}

TEST_F(HixlClientUTest, EndpointMatcherDirectMatchRequiresSamePlacement) {
  auto makeEp = [](const std::string &protocol, const std::string &placement) {
    EndpointConfig ep{};
    ep.protocol = protocol;
    ep.comm_id = "127.0.0.1";
    ep.placement = placement;
    ep.net_instance_id = "superpod1-1";
    return ep;
  };
  std::vector<EndpointConfig> local = {makeEp(kProtocolRoce, kPlacementDevice)};
  std::vector<EndpointConfig> remote = {makeEp(kProtocolRoce, kPlacementHost)};
  std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
  HandlerCreateArgs::HandlerType handler_type;
  Status st = EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type);
  EXPECT_EQ(st, PARAM_INVALID);
  EXPECT_TRUE(matched_pairs.empty());
}

TEST_F(HixlClientUTest, EndpointMatcherPureDeviceUbCtpUsesDirectHandler) {
  std::vector<EndpointConfig> local = {MakeUbEp("local_1", "remote_1", "device")};
  std::vector<EndpointConfig> remote = {MakeUbEp("remote_1", "local_1", "device")};

  HandlerCreateArgs::EndpointPair matched_pair;
  MatchSingleDirectAndVerify(local, remote, CommType::COMM_TYPE_UB_D2D, matched_pair);
  EXPECT_EQ(matched_pair.local.protocol, kProtocolUbCtp);
  EXPECT_EQ(matched_pair.remote.protocol, kProtocolUbCtp);
}

TEST_F(HixlClientUTest, EndpointMatcherDeviceUbCtpDirectUsesGroupMatchResult) {
  std::vector<EndpointConfig> local = {MakeUbEp("local_direct", "other_remote", "device"),
                                       MakeUbEp("local_pg", "", "device", "plane_pg_0")};
  std::vector<EndpointConfig> remote = {MakeUbEp("remote_direct", "other_local", "device"),
                                        MakeUbEp("remote_pg", "", "device", "plane_pg_0")};

  HandlerCreateArgs::EndpointPair matched_pair;
  MatchSingleDirectAndVerify(local, remote, CommType::COMM_TYPE_UB_D2D, matched_pair);
  EXPECT_EQ(matched_pair.local.comm_id, "local_pg");
  EXPECT_EQ(matched_pair.remote.comm_id, "remote_pg");
  EXPECT_EQ(matched_pair.local.plane, "plane_pg_0");
}

TEST_F(HixlClientUTest, EndpointMatcherUbCtpAllDeviceUsesDirectWithOtherEndpoint) {
  std::vector<EndpointConfig> local = {MakeUbEp("local_1", "remote_1", "device"),
                                       MakeDirectEp(kProtocolUboe, kPlacementDevice)};
  std::vector<EndpointConfig> remote = {MakeUbEp("remote_1", "local_1", "device"),
                                        MakeDirectEp(kProtocolUboe, kPlacementDevice)};

  HandlerCreateArgs::EndpointPair matched_pair;
  MatchSingleDirectAndVerify(local, remote, CommType::COMM_TYPE_UB_D2D, matched_pair);
  EXPECT_EQ(matched_pair.local.protocol, kProtocolUbCtp);
  EXPECT_EQ(matched_pair.remote.protocol, kProtocolUbCtp);
}

TEST_F(HixlClientUTest, EndpointMatcherDeviceAndHostUbCtpKeepsUbHandler) {
  std::vector<EndpointConfig> local = {MakeUbEp("local_1", "", "device", "default"),
                                       MakeUbEp("local_2", "", "host", "default")};
  std::vector<EndpointConfig> remote = {MakeUbEp("remote_1", "", "device", "default"),
                                        MakeUbEp("remote_2", "", "host", "default")};

  MatchAndVerify(local, remote, 4U, HandlerCreateArgs::HandlerType::UB);
}

TEST_F(HixlClientUTest, EndpointMatcherIgnoresIntraRoceEnv) {
  std::vector<EndpointConfig> local = {MakeUbEp("local_1", "", "device", "default"),
                                       MakeDirectEp(kProtocolRoce, kPlacementDevice)};
  std::vector<EndpointConfig> remote = {MakeUbEp("remote_1", "", "device", "default"),
                                        MakeDirectEp(kProtocolRoce, kPlacementDevice)};

  EnvGuard env_guard("HCCL_INTRA_ROCE_ENABLE", "1");
  std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
  HandlerCreateArgs::HandlerType handler_type;
  Status st = EndpointMatcher::MatchEndpoints(local, remote, matched_pairs, handler_type);
  EXPECT_EQ(st, SUCCESS);
  EXPECT_EQ(handler_type, HandlerCreateArgs::HandlerType::DIRECT);
  ASSERT_EQ(matched_pairs.size(), 1U);
  EXPECT_EQ(matched_pairs[0].type, CommType::COMM_TYPE_UB_D2D);
  EXPECT_EQ(matched_pairs[0].local.protocol, kProtocolUbCtp);
  EXPECT_EQ(matched_pairs[0].remote.protocol, kProtocolUbCtp);
}

TEST_F(HixlClientUTest, EndpointMatcherCrossInstanceFailureLogsEndpointDetails) {
  auto log_capture = std::make_shared<llm::LogCaptureStub>();
  const std::vector<std::string> patterns = {"EndpointMatcher failed, cross_instance:1",
                                             "local endpoint[0]:{EndpointConfig{protocol: hccs",
                                             "net_instance_id: superpod-local",
                                             "remote endpoint[0]:{EndpointConfig{protocol: roce",
                                             "net_instance_id: superpod-remote",
                                             "placement: host",
                                             "device_info: DeviceInfoConfig"};
  for (const auto &pattern : patterns) {
    log_capture->AddCapturePattern(pattern);
  }
  log_capture->SetLevelInfo();
  llm::SlogStub::SetInstance(log_capture);

  EndpointConfig local = MakeDirectEp(kProtocolHccs, "superpod-local");
  EndpointConfig remote = MakeDirectEp(kProtocolRoce, "superpod-remote");
  remote.placement = kPlacementHost;
  std::vector<EndpointConfig> local_eps = {local};
  std::vector<EndpointConfig> remote_eps = {remote};
  std::vector<HandlerCreateArgs::EndpointPair> matched_pairs;
  HandlerCreateArgs::HandlerType handler_type;

  Status st = EndpointMatcher::MatchEndpoints(local_eps, remote_eps, matched_pairs, handler_type);

  EXPECT_EQ(st, PARAM_INVALID);
  EXPECT_TRUE(log_capture->WaitForAllPatternsCaptured(kCaptureLogTimeoutMs));
  for (const auto &pattern : patterns) {
    EXPECT_TRUE(log_capture->IsPatternCaptured(pattern)) << "Log pattern capture failed: " << pattern;
  }
  llm::SlogStub::SetInstance(nullptr);
}

TEST_F(HixlClientUTest, CheckAliveWritesControlSocket) {
  ClientConfig config{};
  config.remote_engine = "127.0.0.1:16001";
  HixlClient client("127.0.0.1", kServerPort, config);
  int32_t fds[2] = {-1, -1};
  ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
  client.connection_ = CtrlMsgPluginTestAccess::Own(fds[0]);

  Status ret = client.CheckAlive();
  EXPECT_EQ(ret, SUCCESS);

  CtrlMsgHeader header{};
  ASSERT_EQ(read(fds[1], &header, sizeof(header)), static_cast<ssize_t>(sizeof(header)));
  EXPECT_EQ(header.magic, kMagicNumber);
  EXPECT_EQ(header.body_size, sizeof(CtrlMsgType));
  CtrlMsgType msg_type{};
  ASSERT_EQ(read(fds[1], &msg_type, sizeof(msg_type)), static_cast<ssize_t>(sizeof(msg_type)));
  EXPECT_EQ(msg_type, CtrlMsgType::kHeartBeat);

  EXPECT_EQ(client.Finalize(), SUCCESS);
  close(fds[1]);
}

TEST_F(HixlClientUTest, CheckAliveBrokenPipeReturnsFailed) {
  ClientConfig config{};
  config.remote_engine = "127.0.0.1:16001";
  HixlClient client("127.0.0.1", kServerPort, config);
  int32_t fds[2] = {-1, -1};
  ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
  client.connection_ = CtrlMsgPluginTestAccess::Own(fds[0]);
  close(fds[1]);

  Status ret = client.CheckAlive();
  EXPECT_EQ(ret, FAILED);
  EXPECT_EQ(client.connection_, nullptr);
}

TEST_F(HixlClientUTest, CheckAliveNonDisconnectedSendFailureKeepsClient) {
  ClientConfig config{};
  config.remote_engine = "127.0.0.1:16001";
  HixlClient client("127.0.0.1", kServerPort, config);
  int32_t timer_fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC);
  ASSERT_GE(timer_fd, 0);
  client.connection_ = CtrlMsgPluginTestAccess::Own(timer_fd);

  Status ret = client.CheckAlive();
  EXPECT_EQ(ret, SUCCESS);
  EXPECT_EQ(client.connection_->Fd(), timer_fd);

  EXPECT_EQ(client.Finalize(), SUCCESS);
}

TEST_F(HixlClientUTest, CheckAliveInvalidControlSocketFails) {
  ClientConfig config{};
  config.remote_engine = "127.0.0.1:16001";
  HixlClient client("127.0.0.1", kServerPort, config);

  Status ret = client.CheckAlive();
  EXPECT_EQ(ret, FAILED);
}

TEST_F(HixlClientUTest, RecvNotifyAckValidatesResultField) {
  struct NotifyAckCase {
    const char *name;
    const char *json;
    Status expected;
  };
  const NotifyAckCase cases[] = {
      {"missing_result", "{}", PARAM_INVALID},
      {"valid_success", R"({"result":0})", SUCCESS},
      {"valid_failure", R"({"result":103900})", PARAM_INVALID},
      {"malformed", "{", PARAM_INVALID},
  };

  for (const auto &test_case : cases) {
    const std::string json = test_case.json;
    int32_t fds[2] = {-1, -1};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0) << test_case.name;

    CtrlMsgHeader header{};
    header.magic = kMagicNumber;
    header.body_size = sizeof(CtrlMsgType) + json.size();
    CtrlMsgType msg_type = CtrlMsgType::kNotifyAck;
    ASSERT_EQ(test::Connection(fds[1])->Send(&header, sizeof(header)), SUCCESS) << test_case.name;
    ASSERT_EQ(test::Connection(fds[1])->Send(&msg_type, sizeof(msg_type)), SUCCESS) << test_case.name;
    ASSERT_EQ(test::Connection(fds[1])->Send(json.data(), json.size()), SUCCESS) << test_case.name;

    EXPECT_EQ(client_->RecvNotifyAck(test::Connection(fds[0]), kDefaultTimeoutMs), test_case.expected)
        << test_case.name;
    close(fds[0]);
    close(fds[1]);
  }
}

class FailClientHandler : public IClientHandler {
 public:
  Status Connect(uint32_t) override {
    return FAILED;
  }
  Status Disconnect() override {
    return FAILED;
  }
  Status RegisterMem(const MemHandleInfo &) override {
    return SUCCESS;
  }
  Status DeregisterMem(MemHandle) override {
    return SUCCESS;
  }
  Status TransferAsync(const std::vector<TransferOpDesc> &, TransferOp, TransferReq &) override {
    return FAILED;
  }
  Status TransferSync(const std::vector<TransferOpDesc> &, TransferOp, uint32_t) override {
    return FAILED;
  }
  Status GetTransferStatus(const TransferReq &, TransferStatus &status) override {
    status = TransferStatus::FAILED;
    return SUCCESS;
  }
  Status Finalize() override {
    return SUCCESS;
  }
  void Dump(const char *, DumpLogLevel) const override {}
};

TEST_F(HixlClientUTest, GetTransferStatusFailureDestroysProfRange) {
  llm::AclProfStampEnabled acl_prof_stamp;
  client_->client_handler_ = std::make_unique<FailClientHandler>();
  auto req = reinterpret_cast<TransferReq>(0xABCD);
  const uint64_t create_count = llm::GetAclProfStampCreateCount();
  const uint64_t destroy_count = llm::GetAclProfStampDestroyCount();
  auto prof_start = GetProfStart(HixlProfType::HixlOpBatchWrite);
  EXPECT_EQ(llm::GetAclProfStampCreateCount(), create_count + 1U);
  client_->request_manager_.requests_[req] = TransferRequest{req, TransferInfo{prof_start, WRITE, AscendString()}};
  prof_start.reset();

  TransferStatus status = TransferStatus::WAITING;
  EXPECT_EQ(client_->GetTransferStatus(req, status), SUCCESS);
  EXPECT_EQ(status, TransferStatus::FAILED);
  EXPECT_TRUE(client_->request_manager_.Empty());
  EXPECT_EQ(llm::GetAclProfStampDestroyCount(), destroy_count + 1U);
}

static bool ReadHeartbeatFromPeer(int32_t fd) {
  CtrlMsgHeader header{};
  if (read(fd, &header, sizeof(header)) != static_cast<ssize_t>(sizeof(header))) {
    return false;
  }
  CtrlMsgType msg_type{};
  if (read(fd, &msg_type, sizeof(msg_type)) != static_cast<ssize_t>(sizeof(msg_type))) {
    return false;
  }
  return header.magic == kMagicNumber && header.body_size == sizeof(CtrlMsgType) && msg_type == CtrlMsgType::kHeartBeat;
}

static void ConfigureFailClient(HixlClient &client, int32_t ctrl_fd) {
  client.client_handler_ = MakeUnique<FailClientHandler>();
  client.is_connected_ = true;
  client.connection_ = CtrlMsgPluginTestAccess::Own(ctrl_fd);
}

TEST_F(HixlClientUTest, ConnectFailureChecksLinkAlive) {
  int32_t fds[2] = {-1, -1};
  ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
  ClientConfig config{};
  config.remote_engine = "127.0.0.1:16001";
  HixlClient client("127.0.0.1", kServerPort, config);
  ConfigureFailClient(client, fds[0]);

  EXPECT_NE(client.Connect(kDefaultTimeoutMs), SUCCESS);
  EXPECT_TRUE(ReadHeartbeatFromPeer(fds[1]));
  EXPECT_NE(client.connection_, nullptr);

  EXPECT_EQ(client.Finalize(), SUCCESS);
  close(fds[1]);
}

TEST_F(HixlClientUTest, TransferSyncFailureChecksLinkAlive) {
  int32_t fds[2] = {-1, -1};
  ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
  ClientConfig config{};
  config.remote_engine = "127.0.0.1:16001";
  HixlClient client("127.0.0.1", kServerPort, config);
  ConfigureFailClient(client, fds[0]);
  uint32_t local_mem = 1;
  uint32_t remote_mem = 2;
  TransferOpDesc desc{reinterpret_cast<uintptr_t>(&local_mem), reinterpret_cast<uintptr_t>(&remote_mem),
                      sizeof(uint32_t)};

  EXPECT_NE(client.TransferSync({desc}, READ, kDefaultTimeoutMs), SUCCESS);
  EXPECT_TRUE(ReadHeartbeatFromPeer(fds[1]));
  EXPECT_NE(client.connection_, nullptr);

  EXPECT_EQ(client.Finalize(), SUCCESS);
  close(fds[1]);
}

TEST_F(HixlClientUTest, TransferAsyncFailureChecksLinkAlive) {
  llm::AclProfStampEnabled acl_prof_stamp;
  int32_t fds[2] = {-1, -1};
  ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
  ClientConfig config{};
  config.remote_engine = "127.0.0.1:16001";
  HixlClient client("127.0.0.1", kServerPort, config);
  ConfigureFailClient(client, fds[0]);
  uint32_t local_mem = 1;
  uint32_t remote_mem = 2;
  TransferOpDesc desc{reinterpret_cast<uintptr_t>(&local_mem), reinterpret_cast<uintptr_t>(&remote_mem),
                      sizeof(uint32_t)};
  TransferReq req = nullptr;
  const uint64_t create_count = llm::GetAclProfStampCreateCount();
  const uint64_t destroy_count = llm::GetAclProfStampDestroyCount();

  EXPECT_NE(client.TransferAsync({desc}, READ, {}, req), SUCCESS);
  EXPECT_EQ(llm::GetAclProfStampCreateCount(), create_count + 1U);
  EXPECT_EQ(llm::GetAclProfStampDestroyCount(), destroy_count + 1U);
  EXPECT_TRUE(ReadHeartbeatFromPeer(fds[1]));
  EXPECT_NE(client.connection_, nullptr);

  EXPECT_EQ(client.Finalize(), SUCCESS);
  close(fds[1]);
}

TEST_F(HixlClientUTest, ConnectFailureDeadLinkLogsErrorAndClosesCtrlSocket) {
  auto log_capture = std::make_shared<llm::LogCaptureStub>();
  const std::string pattern = "HixlClient link alive check after connect failure, ctrl link is dead";
  log_capture->AddCapturePattern(pattern);
  log_capture->SetLevelInfo();
  llm::SlogStub::SetInstance(log_capture);

  int32_t fds[2] = {-1, -1};
  ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, fds), 0);
  ClientConfig config{};
  config.remote_engine = "127.0.0.1:16001";
  HixlClient client("127.0.0.1", kServerPort, config);
  ConfigureFailClient(client, fds[0]);
  close(fds[1]);

  EXPECT_NE(client.Connect(kDefaultTimeoutMs), SUCCESS);
  EXPECT_EQ(client.connection_, nullptr);
  EXPECT_TRUE(log_capture->WaitForAllPatternsCaptured(kCaptureLogTimeoutMs));
  EXPECT_TRUE(log_capture->IsPatternCaptured(pattern));
  llm::SlogStub::SetInstance(nullptr);
}

TEST_F(HixlClientUTest, LazyConnectSkipsInConnect) {
  SetupLazyTransferTest(true);

  auto *ub_handler = dynamic_cast<UbClientHandler *>(client_->client_handler_.get());
  ASSERT_NE(ub_handler, nullptr);
  EXPECT_TRUE(ub_handler->lazy_mode_);
  EXPECT_EQ(ub_handler->connected_types_.size(), 0U);
}

TEST_F(HixlClientUTest, LazyConnectOnTransferSync) {
  SetupLazyTransferTest(true);

  auto *ub_handler = dynamic_cast<UbClientHandler *>(client_->client_handler_.get());
  ASSERT_NE(ub_handler, nullptr);

  // 传输 D2D 数据（本端 device → 对端 device）
  auto op_descs = CreateTransferOps(1, &kLocalMems[0], &kRemoteMems[2]);
  Status st = client_->TransferSync(op_descs, WRITE, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);
  EXPECT_EQ(ub_handler->connected_types_.size(), 1U);
  EXPECT_TRUE((ub_handler->connected_types_.count(CommType::COMM_TYPE_UB_D2D) > 0U));
}

TEST_F(HixlClientUTest, LazyConnectIncremental) {
  SetupLazyTransferTest(true);

  auto *ub_handler = dynamic_cast<UbClientHandler *>(client_->client_handler_.get());
  ASSERT_NE(ub_handler, nullptr);

  // 首次：D2D 传输
  auto d2d_ops = CreateTransferOps(1, &kLocalMems[0], &kRemoteMems[2]);
  Status st = client_->TransferSync(d2d_ops, WRITE, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);
  EXPECT_EQ(ub_handler->connected_types_.size(), 1U);
  EXPECT_TRUE((ub_handler->connected_types_.count(CommType::COMM_TYPE_UB_D2D) > 0U));

  // 二次：H2D 传输（本端 host → 对端 device）
  auto h2d_ops = CreateTransferOps(1, &kLocalMems[4], &kRemoteMems[2]);
  st = client_->TransferSync(h2d_ops, WRITE, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);
  EXPECT_EQ(ub_handler->connected_types_.size(), 2U);
  EXPECT_TRUE((ub_handler->connected_types_.count(CommType::COMM_TYPE_UB_H2D) > 0U));
}

TEST_F(HixlClientUTest, LazyConnectSkipsAlreadyConnected) {
  SetupLazyTransferTest(true);

  auto *ub_handler = dynamic_cast<UbClientHandler *>(client_->client_handler_.get());
  ASSERT_NE(ub_handler, nullptr);

  // 首次 D2D 传输
  auto op_descs = CreateTransferOps(1, &kLocalMems[0], &kRemoteMems[2]);
  Status st = client_->TransferSync(op_descs, WRITE, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);
  EXPECT_EQ(ub_handler->connected_types_.size(), 1U);
  EXPECT_TRUE((ub_handler->connected_types_.count(CommType::COMM_TYPE_UB_D2D) > 0U));

  // 再次 D2D 传输，不应新增连接
  st = client_->TransferSync(op_descs, WRITE, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);
  EXPECT_EQ(ub_handler->connected_types_.size(), 1U);
}

TEST_F(HixlClientUTest, LazyConnectOnTransferAsync) {
  SetupLazyTransferTest(true);

  auto *ub_handler = dynamic_cast<UbClientHandler *>(client_->client_handler_.get());
  ASSERT_NE(ub_handler, nullptr);

  auto op_descs = CreateTransferOps(1, &kLocalMems[0], &kRemoteMems[2]);
  auto req = CreateAsyncTransfer(op_descs, WRITE);
  EXPECT_EQ(ub_handler->connected_types_.size(), 1U);
  EXPECT_TRUE((ub_handler->connected_types_.count(CommType::COMM_TYPE_UB_D2D) > 0U));
}

TEST_F(HixlClientUTest, LazyConnectNoRemoteMem) {
  // 使用 k2UbNormal 但不在 mock server 上注册内存
  server_->SetMode(MockHixlServerMode::k2UbNormal);
  auto st = server_->CreateServer(Make4UbRemoteEpList());
  ASSERT_EQ(st, SUCCESS);
  // 不调用 RegMem，registered_mem_ 为空
  server_->ListenServer();

  std::vector<EndpointConfig> local_list;
  local_list.push_back(MakeRoceHostLocalEp());
  local_list.push_back(MakeUbHostLocalEp1());
  local_list.push_back(MakeUbDeviceLocalEp3());

  st = client_->Initialize(local_list, kDefaultTimeoutMs, true);
  EXPECT_EQ(st, SUCCESS);

  auto *ub_handler = dynamic_cast<UbClientHandler *>(client_->client_handler_.get());
  ASSERT_NE(ub_handler, nullptr);
  // remote_segments_ 应为空（对端无注册内存）
  EXPECT_EQ(ub_handler->remote_segments_.size(), 0U);

  st = client_->RegisterMem(MakeMemInfoList());
  EXPECT_EQ(st, SUCCESS);
  st = client_->Connect(kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);

  // 传输应对端地址无法分类而失败
  auto op_descs = CreateTransferOps(1);
  st = client_->TransferSync(op_descs, WRITE, kDefaultTimeoutMs);
  EXPECT_EQ(st, PARAM_INVALID);
}

TEST_F(HixlClientUTest, LazyConnectNoMatchingEndpoint) {
  // server 端注册全部 4 种 UB remote endpoint，client 端仅提供 2 种 local endpoint
  StartServerReg4Ub(MockHixlServerMode::k4UbNormal);
  std::vector<EndpointConfig> local_ep_list = {MakeUbHostLocalEp1(), MakeUbDeviceLocalEp3()};
  Status st = client_->Initialize(local_ep_list, kDefaultTimeoutMs, true);  // is_lazy=true
  EXPECT_EQ(st, SUCCESS);
  st = client_->RegisterMem(MakeMemInfoList());
  EXPECT_EQ(st, SUCCESS);
  st = client_->Connect(kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);

  auto *ub_handler = dynamic_cast<UbClientHandler *>(client_->client_handler_.get());
  ASSERT_NE(ub_handler, nullptr);
  // handles_ 仅含匹配到的 2 种类型，H2D 自然缺失
  EXPECT_LT(ub_handler->handles_.size(), 4U);

  // 构造 H2D 传输（local=HOST, remote=DEVICE），因 H2D handle 缺失，TransferSync 应返回 FAILED
  TransferOpDesc op;
  op.local_addr = reinterpret_cast<uintptr_t>(&kLocalMems[2]);    // HOST
  op.remote_addr = reinterpret_cast<uintptr_t>(&kRemoteMems[2]);  // DEVICE
  op.len = sizeof(uint32_t);
  st = client_->TransferSync({op}, WRITE, kDefaultTimeoutMs);
  EXPECT_EQ(st, FAILED);
}

// auto_connect 模式：lazy 首次延迟建链 → transfer 按需触发 D2D → 再次 Connect 返回 ALREADY_CONNECTED
TEST_F(HixlClientUTest, ExplicitConnectAfterLazyConnect) {
  SetupLazyTransferTest(true);

  auto *ub_handler = dynamic_cast<UbClientHandler *>(client_->client_handler_.get());
  ASSERT_NE(ub_handler, nullptr);
  EXPECT_TRUE(ub_handler->lazy_mode_);
  // 首次 Connect（SetupLazyTransferTest 内部）延迟建链
  EXPECT_EQ(ub_handler->connected_types_.size(), 0U);
  // 懒建链触发位内聚于 connector_（Auto-connect 模式语义由 Connect/传输行为覆盖）

  // 首次 transfer：按需触发 D2D 建链
  auto d2d_ops = CreateTransferOps(1, &kLocalMems[0], &kRemoteMems[2]);
  Status st = client_->TransferSync(d2d_ops, WRITE, kDefaultTimeoutMs);
  EXPECT_EQ(st, SUCCESS);
  EXPECT_TRUE((ub_handler->connected_types_.count(CommType::COMM_TYPE_UB_D2D) > 0U));
  EXPECT_EQ(ub_handler->connected_types_.size(), 1U);

  // 再次调 Connect：不补齐剩余链路
  st = client_->Connect(kDefaultTimeoutMs);
  EXPECT_EQ(st, ALREADY_CONNECTED);
  EXPECT_EQ(ub_handler->connected_types_.size(), 1U);
}

// DirectHandler 已建链后再次 Connect 返回 ALREADY_CONNECTED
TEST_F(HixlClientUTest, DirectHandlerDoubleConnectReturnsAlreadyConnected) {
  SetupTransferTest(false);

  // 首次 Connect 成功
  auto *direct_handler = dynamic_cast<DirectClientHandler *>(client_->client_handler_.get());
  ASSERT_NE(direct_handler, nullptr);
  EXPECT_TRUE(client_->is_connected_);

  // 二次 Connect：DirectClientHandler 不支持重复建链，返回 ALREADY_CONNECTED
  Status st = client_->Connect(kDefaultTimeoutMs);
  EXPECT_EQ(st, ALREADY_CONNECTED);
}

// 非 lazy UB handler 已建链后再次 Connect 正常返回 ALREADY_CONNECTED
TEST_F(HixlClientUTest, UbNonLazyHandlerDoubleConnect) {
  SetupTransferTest(true, false);

  auto *ub_handler = dynamic_cast<UbClientHandler *>(client_->client_handler_.get());
  ASSERT_NE(ub_handler, nullptr);
  EXPECT_FALSE(ub_handler->lazy_mode_);
  // 首次 Connect 已全量建链
  EXPECT_EQ(ub_handler->connected_types_.size(), 4U);

  // 二次 Connect：返回 ALREADY_CONNECTED
  Status st = client_->Connect(kDefaultTimeoutMs);
  EXPECT_EQ(st, ALREADY_CONNECTED);
  EXPECT_EQ(ub_handler->connected_types_.size(), 4U);
}

TEST_F(HixlClientUTest, EndpointMatcherSameSuperPodPrefersUbmemOverHccs) {
  EndpointConfig local_ubmem = MakeDirectEp(kProtocolUbmem, "5");
  EndpointConfig remote_ubmem = MakeDirectEp(kProtocolUbmem, "5");
  EndpointConfig local_hccs = MakeDirectEp(kProtocolHccs, "5");
  EndpointConfig remote_hccs = MakeDirectEp(kProtocolHccs, "5");
  std::vector<HandlerCreateArgs::EndpointPair> pairs;
  HandlerCreateArgs::HandlerType type{};
  ASSERT_EQ(EndpointMatcher::MatchEndpoints({local_hccs, local_ubmem}, {remote_hccs, remote_ubmem}, pairs, type),
            SUCCESS);
  EXPECT_EQ(type, HandlerCreateArgs::HandlerType::DIRECT);
  ASSERT_EQ(pairs.size(), 1U);
  EXPECT_EQ(pairs[0].type, CommType::COMM_TYPE_UBMEM);
  EXPECT_EQ(pairs[0].local.protocol, kProtocolUbmem);
}

TEST_F(HixlClientUTest, EndpointMatcherSameSuperPodRejectsHostUbmem) {
  EndpointConfig local = MakeDirectEp(kProtocolUbmem, "5");
  local.placement = kPlacementHost;
  EndpointConfig remote = MakeDirectEp(kProtocolUbmem, "5");
  remote.placement = kPlacementHost;
  std::vector<HandlerCreateArgs::EndpointPair> pairs;
  HandlerCreateArgs::HandlerType type{};
  EXPECT_EQ(EndpointMatcher::MatchEndpoints({local}, {remote}, pairs, type), PARAM_INVALID);
  EXPECT_TRUE(pairs.empty());
}

TEST_F(HixlClientUTest, EndpointMatcherCrossSuperPodSkipsUbmemAndUsesRoceDevice) {
  EndpointConfig local_ubmem = MakeDirectEp(kProtocolUbmem, "5");
  EndpointConfig remote_ubmem = MakeDirectEp(kProtocolUbmem, "6");
  EndpointConfig local_roce = MakeDirectEp(kProtocolRoce, "5");
  EndpointConfig remote_roce = MakeDirectEp(kProtocolRoce, "6");
  std::vector<HandlerCreateArgs::EndpointPair> pairs;
  HandlerCreateArgs::HandlerType type{};
  EXPECT_EQ(EndpointMatcher::MatchEndpoints({local_ubmem}, {remote_ubmem}, pairs, type), PARAM_INVALID);
  pairs.clear();
  ASSERT_EQ(EndpointMatcher::MatchEndpoints({local_ubmem, local_roce}, {remote_ubmem, remote_roce}, pairs, type),
            SUCCESS);
  EXPECT_EQ(type, HandlerCreateArgs::HandlerType::DIRECT);
  ASSERT_EQ(pairs.size(), 1U);
  EXPECT_EQ(pairs[0].type, CommType::COMM_TYPE_ROCE);
}

TEST_F(HixlClientUTest, EndpointMatcherMixedProtocolUsesNetInstanceToSelectProtocol) {
  const auto local_ubmem = MakeDirectEp(kProtocolUbmem, "superpod-1");
  const auto remote_ubmem = MakeDirectEp(kProtocolUbmem, "superpod-1");
  const auto local_roce = MakeDirectEp(kProtocolRoce, "superpod-1");
  const auto remote_roce = MakeDirectEp(kProtocolRoce, "superpod-1");
  std::vector<HandlerCreateArgs::EndpointPair> pairs;
  HandlerCreateArgs::HandlerType type{};

  ASSERT_EQ(EndpointMatcher::MatchEndpoints({local_roce, local_ubmem}, {remote_roce, remote_ubmem}, pairs, type),
            SUCCESS);
  EXPECT_EQ(type, HandlerCreateArgs::HandlerType::DIRECT);
  ASSERT_EQ(pairs.size(), 1U);
  EXPECT_EQ(pairs[0].type, CommType::COMM_TYPE_UBMEM);

  pairs.clear();
  auto cross_local_ubmem = local_ubmem;
  auto cross_remote_ubmem = remote_ubmem;
  auto cross_local_roce = local_roce;
  auto cross_remote_roce = remote_roce;
  cross_local_ubmem.net_instance_id = "superpod-2";
  cross_remote_ubmem.net_instance_id = "superpod-3";
  cross_local_roce.net_instance_id = "superpod-2";
  cross_remote_roce.net_instance_id = "superpod-3";
  ASSERT_EQ(EndpointMatcher::MatchEndpoints({cross_local_roce, cross_local_ubmem},
                                            {cross_remote_roce, cross_remote_ubmem}, pairs, type),
            SUCCESS);
  EXPECT_EQ(type, HandlerCreateArgs::HandlerType::DIRECT);
  ASSERT_EQ(pairs.size(), 1U);
  EXPECT_EQ(pairs[0].type, CommType::COMM_TYPE_ROCE);
}

TEST_F(HixlClientUTest, EndpointMatcherUbMemRejectsEmptyEndpoints) {
  std::vector<HandlerCreateArgs::EndpointPair> pairs;
  HandlerCreateArgs::HandlerType type{};
  EXPECT_EQ(EndpointMatcher::MatchEndpoints({}, {}, pairs, type), PARAM_INVALID);
}

// ===================== UbMultiChannelHandler 用例 =====================

class UbMultiChannelHandlerUTest : public HixlClientUTest {};

static std::unique_ptr<UbMultiChannelHandler> MakeUbMultiHandler(
    const std::map<CommType, std::pair<HixlCSClient *, HixlCSClient *>> &clients) {
  auto handler = hixl::MakeUnique<UbMultiChannelHandler>("local_engine", "remote_engine",
                                                         std::map<CommType, HandlerCreateArgs::EndpointPair>{});
  for (const auto &[type, pair] : clients) {
    MultiChannelDispatcher &dispatcher = handler->dispatchers_[type];
    dispatcher.handles_ = {static_cast<HixlClientHandle>(pair.first), static_cast<HixlClientHandle>(pair.second)};
    EXPECT_EQ(dispatcher.InitPool(kDefaultSplitBatchSize), SUCCESS);
  }
  return handler;
}

TEST_F(UbMultiChannelHandlerUTest, RegisterMemTargetsAllWorkerHandles) {
  HixlCSClient d2d_client1, d2d_client2, h2h_client1, h2h_client2;
  ASSERT_EQ(CreateStatusHostClient(d2d_client1), SUCCESS);
  ASSERT_EQ(CreateStatusHostClient(d2d_client2), SUCCESS);
  ASSERT_EQ(CreateStatusHostClient(h2h_client1), SUCCESS);
  ASSERT_EQ(CreateStatusHostClient(h2h_client2), SUCCESS);
  auto handler = MakeUbMultiHandler({{CommType::COMM_TYPE_UB_D2D, {&d2d_client1, &d2d_client2}},
                                     {CommType::COMM_TYPE_UB_H2H, {&h2h_client1, &h2h_client2}}});
  int32_t buf = 0;
  const auto info = MakeHostMemInfo(&buf);
  ASSERT_EQ(handler->RegisterMem(info), SUCCESS);
  // 本用例只验证多 worker 视图定位：host 内存注册到 H2H 链路的全部 worker（2 个）
  // 幂等/精确注销/段清理与基类同路径，由基类套件及 RollsBackCleanly 用例覆盖
  EXPECT_EQ(handler->handle_to_mem_record_.at(info.mem_handle).handles.size(), 2U);
}

TEST_F(UbMultiChannelHandlerUTest, RegisterMemDeviceMemTargetsD2DAndD2H) {
  HixlCSClient d2d_a, d2d_b, d2h_a, d2h_b;
  ASSERT_EQ(CreateStatusHostClient(d2d_a), SUCCESS);
  ASSERT_EQ(CreateStatusHostClient(d2d_b), SUCCESS);
  ASSERT_EQ(CreateStatusHostClient(d2h_a), SUCCESS);
  ASSERT_EQ(CreateStatusHostClient(d2h_b), SUCCESS);
  auto handler = MakeUbMultiHandler(
      {{CommType::COMM_TYPE_UB_D2D, {&d2d_a, &d2d_b}}, {CommType::COMM_TYPE_UB_D2H, {&d2h_a, &d2h_b}}});
  int32_t buf = 0;
  const auto info = MakeDeviceMemInfo(&buf);
  ASSERT_EQ(handler->RegisterMem(info), SUCCESS);
  // device 内存注册到 D2H + D2D 两条链路各 2 个 worker
  EXPECT_EQ(handler->handle_to_mem_record_.at(info.mem_handle).handles.size(), 4U);
  EXPECT_EQ(handler->DeregisterMem(info.mem_handle), SUCCESS);
}

TEST_F(UbMultiChannelHandlerUTest, AsyncAllCompletedConvergesToCompleted) {
  HixlCSClient d2d_client, h2h_client;
  ASSERT_EQ(CreateStatusHostClient(d2d_client), SUCCESS);
  ASSERT_EQ(CreateStatusHostClient(h2h_client), SUCCESS);
  auto handler = MakeUbMultiHandler({{CommType::COMM_TYPE_UB_D2D, {&d2d_client, &d2d_client}},
                                     {CommType::COMM_TYPE_UB_H2H, {&h2h_client, &h2h_client}}});
  // 全部子请求终态为 COMPLETED → COMPLETED 并整笔淘汰
  TransferReq fake_req = reinterpret_cast<TransferReq>(0x5000);
  UbMultiChannelHandler::SubReqList sub_reqs;
  sub_reqs.push_back({CommType::COMM_TYPE_UB_D2D, fake_req, TransferStatus::COMPLETED});
  sub_reqs.push_back({CommType::COMM_TYPE_UB_H2H, fake_req + 1, TransferStatus::COMPLETED});
  handler->async_workers_[fake_req] = std::move(sub_reqs);

  TransferStatus status = TransferStatus::FAILED;
  EXPECT_EQ(handler->GetTransferStatus(fake_req, status), SUCCESS);
  EXPECT_EQ(status, TransferStatus::COMPLETED);
  EXPECT_EQ(handler->async_workers_.count(fake_req), 0U);
}

TEST_F(UbMultiChannelHandlerUTest, AsyncPartialWaitingReturnsWaiting) {
  HixlCSClient d2d_client, h2h_client;
  ASSERT_EQ(CreateStatusHostClient(d2d_client), SUCCESS);
  ASSERT_EQ(CreateStatusHostClient(h2h_client), SUCCESS);
  auto handler = MakeUbMultiHandler({{CommType::COMM_TYPE_UB_D2D, {&d2d_client, &d2d_client}},
                                     {CommType::COMM_TYPE_UB_H2H, {&h2h_client, &h2h_client}}});
  // 向 d2d dispatcher 注入已完成 WorkerEntry，向 h2h dispatcher 注入 PENDING WorkerEntry
  // （handler 对所有非 COMPLETED 子请求都会下查 dispatcher；WAITING 非终态，
  //   H2H 的 PENDING entry 经 HixlCSClientQueryCompleteStatus 查到 WAITING）
  TransferReq d2d_sub_req = reinterpret_cast<TransferReq>(0x6000);
  MultiChannelDispatcher::WorkerEntry done_entry{};
  done_entry.client_idx = 0U;
  done_entry.handle = reinterpret_cast<CompleteHandle>(d2d_sub_req);
  done_entry.state = MultiChannelDispatcher::WorkerState::COMPLETED;
  handler->dispatchers_[CommType::COMM_TYPE_UB_D2D].async_workers_[d2d_sub_req] = {done_entry};

  static uint64_t h2h_flag = 0U;
  TransferReq h2h_sub_req = reinterpret_cast<TransferReq>(0x6600);
  MultiChannelDispatcher::WorkerEntry pending_entry{};
  pending_entry.client_idx = 0U;
  pending_entry.handle = MakeHostCompleteHandle(&h2h_flag);
  pending_entry.state = MultiChannelDispatcher::WorkerState::PENDING;
  handler->dispatchers_[CommType::COMM_TYPE_UB_H2H].async_workers_[h2h_sub_req] = {pending_entry};

  TransferReq fake_req = reinterpret_cast<TransferReq>(0x6500);
  UbMultiChannelHandler::SubReqList sub_reqs;
  sub_reqs.push_back({CommType::COMM_TYPE_UB_D2D, d2d_sub_req, TransferStatus::WAITING});
  sub_reqs.push_back({CommType::COMM_TYPE_UB_H2H, h2h_sub_req, TransferStatus::WAITING});
  handler->async_workers_[fake_req] = std::move(sub_reqs);

  TransferStatus status = TransferStatus::FAILED;
  EXPECT_EQ(handler->GetTransferStatus(fake_req, status), SUCCESS);
  EXPECT_EQ(status, TransferStatus::WAITING);
  EXPECT_EQ(handler->async_workers_.count(fake_req), 1U);
  delete pending_entry.handle;
}

TEST_F(UbMultiChannelHandlerUTest, AsyncAnyFailureConvergesToFailed) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  auto handler = MakeUbMultiHandler({{CommType::COMM_TYPE_UB_D2D, {&client, &client}}});
  TransferReq fake_req = reinterpret_cast<TransferReq>(0x6000);
  // sub1 已终态缓存；sub2 走自然失败路径：dispatcher 级收敛返回 SUCCESS + FAILED
  UbMultiChannelHandler::SubReqList sub_reqs;
  sub_reqs.push_back({CommType::COMM_TYPE_UB_D2D, fake_req, TransferStatus::COMPLETED});
  sub_reqs.push_back({CommType::COMM_TYPE_UB_D2D, fake_req + 1, TransferStatus::WAITING});
  handler->async_workers_[fake_req] = std::move(sub_reqs);
  MultiChannelDispatcher::WorkerEntry failed_entry{};
  failed_entry.client_idx = 0U;
  failed_entry.state = MultiChannelDispatcher::WorkerState::FAILED;
  handler->dispatchers_[CommType::COMM_TYPE_UB_D2D].async_workers_[fake_req + 1] = {failed_entry};

  TransferStatus status = TransferStatus::WAITING;
  EXPECT_EQ(handler->GetTransferStatus(fake_req, status), SUCCESS);
  EXPECT_EQ(status, TransferStatus::FAILED);
  EXPECT_EQ(handler->async_workers_.count(fake_req), 0U);
}

TEST_F(UbMultiChannelHandlerUTest, FinalizeClearsAllState) {
  HixlCSClient client1, client2;
  ASSERT_EQ(CreateStatusHostClient(client1), SUCCESS);
  ASSERT_EQ(CreateStatusHostClient(client2), SUCCESS);
  auto handler = MakeUbMultiHandler({{CommType::COMM_TYPE_UB_D2D, {&client1, &client2}}});
  int32_t buf = 0;
  const auto info = MakeHostMemInfo(&buf);
  ASSERT_EQ(handler->RegisterMem(info), SUCCESS);
  EXPECT_EQ(handler->handle_to_mem_record_.size(), 1U);

  EXPECT_EQ(handler->Finalize(), SUCCESS);
  EXPECT_EQ(handler->handle_to_mem_record_.size(), 0U);
  EXPECT_EQ(handler->connected_types_.size(), 0U);
  EXPECT_EQ(handler->local_segments_.size(), 0U);
  EXPECT_EQ(handler->remote_segments_.size(), 0U);
}

TEST_F(UbMultiChannelHandlerUTest, CheckStatusEmptyReturnsFailed) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  auto handler = MakeUbMultiHandler({{CommType::COMM_TYPE_UB_D2D, {&client, &client}}});
  TransferStatus status = TransferStatus::COMPLETED;
  EXPECT_EQ(handler->GetTransferStatus(reinterpret_cast<TransferReq>(0x7777), status), FAILED);
  EXPECT_EQ(status, TransferStatus::FAILED);
}

TEST_F(UbMultiChannelHandlerUTest, CheckStatusInvalidReqReturnsParamInvalid) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  auto handler = MakeUbMultiHandler({{CommType::COMM_TYPE_UB_D2D, {&client, &client}}});
  // 先放一条非目标记录，使 async_workers_ 非空，才能走到 find 分支
  handler->async_workers_[reinterpret_cast<TransferReq>(0x1111)] = {};
  TransferStatus status = TransferStatus::COMPLETED;
  EXPECT_EQ(handler->GetTransferStatus(reinterpret_cast<TransferReq>(0x7777), status), PARAM_INVALID);
}

TEST_F(UbMultiChannelHandlerUTest, ConnectWithoutDispatchersReturnsFailed) {
  auto handler = MakeUbMultiHandler({});
  EXPECT_EQ(handler->Connect(kDefaultTimeoutMs), FAILED);
}

TEST_F(UbMultiChannelHandlerUTest, ConnectNonLazyAlreadyConnectedShortCircuits) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  auto handler = MakeUbMultiHandler({{CommType::COMM_TYPE_UB_D2D, {&client, &client}}});
  handler->connected_types_.insert(CommType::COMM_TYPE_UB_D2D);
  EXPECT_EQ(handler->Connect(kDefaultTimeoutMs), ALREADY_CONNECTED);
}

TEST_F(UbMultiChannelHandlerUTest, ConnectLazyDefersAndRejectsRepeat) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  auto handler = MakeUbMultiHandler({{CommType::COMM_TYPE_UB_H2H, {&client, &client}}});
  handler->lazy_mode_ = true;
  EXPECT_EQ(handler->Connect(kDefaultTimeoutMs), SUCCESS);
  EXPECT_EQ(handler->connect_triggered_, true);
  EXPECT_EQ(handler->Connect(kDefaultTimeoutMs), ALREADY_CONNECTED);
}

TEST_F(UbMultiChannelHandlerUTest, EnsureLinksConnectedUnknownTypeFails) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  auto handler = MakeUbMultiHandler({{CommType::COMM_TYPE_UB_H2H, {&client, &client}}});
  EXPECT_EQ(handler->EnsureLinksConnected({CommType::COMM_TYPE_UB_D2D}, kDefaultTimeoutMs), FAILED);
  EXPECT_TRUE(handler->connected_types_.empty());
}

TEST_F(UbMultiChannelHandlerUTest, EnsureLinksConnectedKnownTypeIsNoopWhenConnected) {
  HixlCSClient client;
  ASSERT_EQ(CreateStatusHostClient(client), SUCCESS);
  auto handler = MakeUbMultiHandler({{CommType::COMM_TYPE_UB_H2H, {&client, &client}}});
  handler->connected_types_.insert(CommType::COMM_TYPE_UB_H2H);
  EXPECT_EQ(handler->EnsureLinksConnected({CommType::COMM_TYPE_UB_H2H}, kDefaultTimeoutMs), SUCCESS);
  EXPECT_EQ(handler->connected_types_.size(), 1U);
}

TEST_F(UbMultiChannelHandlerUTest, RegisterMemPartialFailureRollsBackCleanly) {
  HixlCSClient ok_client;
  HixlCSClient fail_client;
  ASSERT_EQ(CreateStatusHostClient(ok_client), SUCCESS);
  ASSERT_EQ(CreateStatusHostClient(fail_client), SUCCESS);
  // 预注册重叠区间，使 fail_client 的 RegMem 因内存重叠返回 PARAM_INVALID
  MemHandle pre_handle = nullptr;
  CommMem pre_mem{};
  pre_mem.type = COMM_MEM_TYPE_HOST;
  pre_mem.addr = reinterpret_cast<void *>(0x5000U);
  pre_mem.size = sizeof(int32_t);
  ASSERT_EQ(fail_client.RegMem(nullptr, &pre_mem, &pre_handle), SUCCESS);

  auto handler = MakeUbMultiHandler({{CommType::COMM_TYPE_UB_H2H, {&ok_client, &fail_client}}});
  const auto info = MakeHostMemInfo(reinterpret_cast<int32_t *>(0x5000U));
  EXPECT_EQ(handler->RegisterMem(info), PARAM_INVALID);
  // P2-1：部分失败回滚后 mem_handles_ 无孤儿句柄
  EXPECT_TRUE(handler->mem_handles_[CommType::COMM_TYPE_UB_H2H].empty());
  // 不留半注册记录，本地段同步清理
  EXPECT_TRUE(handler->handle_to_mem_record_.empty());
  EXPECT_TRUE(handler->local_segments_.empty());
  // 回滚后 ok_client 已干净，与另一个干净 client 组成双 worker 重新注册成功
  HixlCSClient ok_client2;
  ASSERT_EQ(CreateStatusHostClient(ok_client2), SUCCESS);
  auto handler2 = MakeUbMultiHandler({{CommType::COMM_TYPE_UB_H2H, {&ok_client, &ok_client2}}});
  ASSERT_EQ(handler2->RegisterMem(info), SUCCESS);
  EXPECT_EQ(handler2->handle_to_mem_record_.at(info.mem_handle).handles.size(), 2U);
}

TEST_F(UbMultiChannelHandlerUTest, RecordAsyncWorkersAllNullRejected) {
  MultiChannelDispatcher dispatcher;
  dispatcher.handles_ = {reinterpret_cast<HixlClientHandle>(0x1000)};
  TransferReq req = reinterpret_cast<TransferReq>(0x7777);
  std::vector<MultiChannelDispatcher::WorkerEntry> entries(2U);
  entries[0].client_idx = 0U;
  entries[1].client_idx = 1U;
  EXPECT_EQ(dispatcher.RecordAsyncWorkers(req, entries), PARAM_INVALID);
  EXPECT_TRUE(dispatcher.async_workers_.empty());
}

TEST_F(UbMultiChannelHandlerUTest, FinalizeUnregistersMemBeforeDestroy) {
  HixlCSClient c1;
  HixlCSClient c2;
  ASSERT_EQ(CreateStatusHostClient(c1), SUCCESS);
  ASSERT_EQ(CreateStatusHostClient(c2), SUCCESS);
  // 若 Finalize 只清记账不 Unreg，c1/c2 上残留 0x5000 注册，第二次注册将因重叠失败
  auto handler = MakeUbMultiHandler({{CommType::COMM_TYPE_UB_H2H, {&c1, &c2}}});
  const auto info = MakeHostMemInfo(reinterpret_cast<int32_t *>(0x5000U));
  ASSERT_EQ(handler->RegisterMem(info), SUCCESS);
  EXPECT_EQ(handler->Finalize(), SUCCESS);

  auto handler2 = MakeUbMultiHandler({{CommType::COMM_TYPE_UB_H2H, {&c1, &c2}}});
  EXPECT_EQ(handler2->RegisterMem(info), SUCCESS);
}

}  // namespace hixl

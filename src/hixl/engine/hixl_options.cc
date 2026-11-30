/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "hixl_options.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <limits>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

#include "nlohmann/json.hpp"
#include "common/hixl_checker.h"
#include "common/hixl_inner_types.h"
#include "common/hixl_log.h"
#include "common/hixl_utils.h"
#include "engine/engine_md.h"
#include "common/json_utils.h"
#include "common/scope_guard.h"
#include "common/transfer_config.h"
#include "cs/ubmem/ubmem_types.h"

namespace hixl {
namespace {
constexpr uint32_t kMinListenPort = 1U;
constexpr uint32_t kMaxListenPort = 65535U;
constexpr uint32_t kMinActiveChannels = 1U;
constexpr uint32_t kMaxActiveChannels = 8192U;
constexpr int32_t kMinConnectPoolThreadNum = 1;
constexpr int32_t kMaxConnectPoolThreadNum = 64;
constexpr int32_t kMinConnectPoolTaskQueueCapacity = 1;
constexpr int32_t kMaxConnectPoolTaskQueueCapacity = 65535;
constexpr int32_t kMinChannelPoolMaxChannel = 1;
constexpr int32_t kMaxChannelPoolMaxChannel = 512;
constexpr int32_t kMinConnectTimeoutMs = 1;
constexpr int32_t kMaxConnectTimeoutMs = 3600000;
constexpr int32_t kMinRdmaTrafficClass = 0;
constexpr int32_t kMaxRdmaTrafficClass = 255;
constexpr int32_t kRdmaTrafficClassAlign = 4;
constexpr int32_t kMinRdmaServiceLevel = 0;
constexpr int32_t kMaxRdmaServiceLevel = 7;
constexpr size_t kMaxLocalCommResFileSizeBytes = 1024U * 1024U;
constexpr size_t kMaxTopoFileSizeBytes = 1024U * 1024U;

struct IntegerFieldRange {
  const char *name;
  int64_t min_value;
  int64_t max_value;
  const char *unit;
};

template <typename T>
Status ParseIntegerFieldInRange(const nlohmann::json &json, const IntegerFieldRange &range, std::optional<T> &target) {
  if (!json.contains(range.name)) {
    return SUCCESS;
  }

  int64_t val = JsonToNumber<int64_t>(json.at(range.name));
  HIXL_CHK_BOOL_RET_STATUS(val >= range.min_value && val <= range.max_value, PARAM_INVALID,
                           "%s must be in [%lld, %lld]%s, got %lld", range.name,
                           static_cast<long long>(range.min_value), static_cast<long long>(range.max_value), range.unit,
                           static_cast<long long>(val));
  target = static_cast<T>(val);
  return SUCCESS;
}

// Opens a regular file after realpath; on success the caller owns out_fd.
Status OpenValidatedRegularFile(const std::string &path, size_t max_size_bytes, const char *field_name, int &out_fd,
                                size_t &out_size) {
  out_fd = -1;
  out_size = 0U;
  char resolved_path[PATH_MAX] = {0};
  const char *realpath_ret = realpath(path.c_str(), resolved_path);
  const int32_t realpath_errno = errno;
  HIXL_CHK_BOOL_RET_STATUS(realpath_ret != nullptr, PARAM_INVALID, "Call api:realpath failed, %s:%s, errno:%d(%s)",
                           field_name, path.c_str(), realpath_errno, strerror(realpath_errno));

  constexpr int kOpenFlags = O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW;
  int fd = open(resolved_path, kOpenFlags);
  HIXL_CHK_BOOL_RET_STATUS(fd >= 0, PARAM_INVALID,
                           "Call api:open failed, path:%s, flags:%d, ret:%d, errno:%d, error:%s", resolved_path,
                           kOpenFlags, fd, errno, strerror(errno));
  HIXL_MAKE_GUARD(close_fd, ([&fd]() {
                    if (fd >= 0) {
                      (void)close(fd);
                    }
                  }));

  struct stat file_stat {};
  const int stat_ret = fstat(fd, &file_stat);
  HIXL_CHK_BOOL_RET_STATUS(stat_ret == 0, PARAM_INVALID, "Call api:fstat failed, path:%s, ret:%d, errno:%d, error:%s",
                           resolved_path, stat_ret, errno, strerror(errno));
  HIXL_CHK_BOOL_RET_STATUS(S_ISREG(file_stat.st_mode), PARAM_INVALID,
                           "%s must reference a regular file, path:%s, mode:%o", field_name, resolved_path,
                           static_cast<unsigned int>(file_stat.st_mode));
  HIXL_CHK_BOOL_RET_STATUS(file_stat.st_size > 0 && static_cast<uint64_t>(file_stat.st_size) <= max_size_bytes,
                           PARAM_INVALID,
                           "%s file size is invalid, path:%s, size:%lld bytes, valid range:[1, %zu] bytes", field_name,
                           resolved_path, static_cast<long long>(file_stat.st_size), max_size_bytes);
  out_fd = fd;
  out_size = static_cast<size_t>(file_stat.st_size);
  fd = -1;
  return SUCCESS;
}

Status ReadLocalCommResFile(const std::string &path, std::string &content) {
  int fd = -1;
  size_t file_size = 0U;
  HIXL_CHK_STATUS_RET(
      OpenValidatedRegularFile(path, kMaxLocalCommResFileSizeBytes, kGlobalResCfgLocalCommResPath, fd, file_size),
      "Failed to open local_comm_res_path file, path:%s", path.c_str());
  HIXL_MAKE_GUARD(close_fd, ([fd]() { (void)close(fd); }));

  content.resize(file_size);
  size_t read_size = 0U;
  while (read_size < file_size) {
    ssize_t read_ret = read(fd, content.data() + read_size, file_size - read_size);
    if (read_ret < 0) {
      int read_errno = errno;
      if (read_errno == EINTR) {
        continue;
      }
      HIXL_CHK_BOOL_RET_STATUS(false, PARAM_INVALID,
                               "Call api:read failed, path:%s, ret:%zd, read_size:%zu bytes, "
                               "expected_size:%zu bytes, errno:%d, error:%s",
                               path.c_str(), read_ret, read_size, file_size, read_errno, strerror(read_errno));
    }
    HIXL_CHK_BOOL_RET_STATUS(read_ret != 0, PARAM_INVALID,
                             "Call api:read reached unexpected EOF, path:%s, ret:%zd, read_size:%zu bytes, "
                             "expected_size:%zu bytes",
                             path.c_str(), read_ret, read_size, file_size);
    read_size += static_cast<size_t>(read_ret);
  }
  return SUCCESS;
}

Status ParseUbMemoryFields(const nlohmann::json &json, UbMemoryConfig &cfg) {
  IntegerFieldRange capacity_range = {"max_capacity", 1, static_cast<int64_t>(kMaxUbMemCapacityTB), " TB"};
  HIXL_CHK_STATUS_RET(ParseIntegerFieldInRange(json, capacity_range, cfg.max_capacity),
                      "Failed to parse fabric_memory.max_capacity");
  IntegerFieldRange start_addr_range = {"start_address", static_cast<int64_t>(kMinUbMemStartAddrTB),
                                        static_cast<int64_t>(kMaxUbMemStartAddrTB), " TB"};
  HIXL_CHK_STATUS_RET(ParseIntegerFieldInRange(json, start_addr_range, cfg.start_address),
                      "Failed to parse fabric_memory.start_address");
  IntegerFieldRange stream_num_range = {"task_stream_num", static_cast<int64_t>(kMinTaskStreamNum),
                                        static_cast<int64_t>(kMaxTaskStreamNum), ""};
  HIXL_CHK_STATUS_RET(ParseIntegerFieldInRange(json, stream_num_range, cfg.task_stream_num),
                      "Failed to parse fabric_memory.task_stream_num");
  if (json.contains("enable_aicpu_unfold")) {
    HIXL_CHK_BOOL_RET_STATUS(json.at("enable_aicpu_unfold").is_boolean(), PARAM_INVALID, "%s must be a boolean",
                             kGlobalResCfgEnableAicpuUnfold);
    cfg.enable_aicpu_unfold = json.at("enable_aicpu_unfold").get<bool>();
  }
  return SUCCESS;
}

Status ParseUbMemoryConfig(const nlohmann::json &json, UbMemoryConfig &cfg) {
  if (json.contains(kGlobalResCfgFabricMemory) && json.at(kGlobalResCfgFabricMemory).is_object()) {
    HIXL_CHK_STATUS_RET(ParseUbMemoryFields(json.at(kGlobalResCfgFabricMemory), cfg),
                        "Failed to parse nested UbMemoryConfig");
  }
  IntegerFieldRange capacity_range = {kGlobalResCfgMaxCapacity, 1, static_cast<int64_t>(kMaxUbMemCapacityTB), " TB"};
  HIXL_CHK_STATUS_RET(ParseIntegerFieldInRange(json, capacity_range, cfg.max_capacity),
                      "Failed to parse fabric_memory.max_capacity");
  IntegerFieldRange start_addr_range = {kGlobalResCfgStartAddress, static_cast<int64_t>(kMinUbMemStartAddrTB),
                                        static_cast<int64_t>(kMaxUbMemStartAddrTB), " TB"};
  HIXL_CHK_STATUS_RET(ParseIntegerFieldInRange(json, start_addr_range, cfg.start_address),
                      "Failed to parse fabric_memory.start_address");
  IntegerFieldRange stream_num_range = {kGlobalResCfgTaskStreamNum, static_cast<int64_t>(kMinTaskStreamNum),
                                        static_cast<int64_t>(kMaxTaskStreamNum), ""};
  HIXL_CHK_STATUS_RET(ParseIntegerFieldInRange(json, stream_num_range, cfg.task_stream_num),
                      "Failed to parse fabric_memory.task_stream_num");
  if (json.contains(kGlobalResCfgEnableAicpuUnfold)) {
    HIXL_CHK_BOOL_RET_STATUS(json.at(kGlobalResCfgEnableAicpuUnfold).is_boolean(), PARAM_INVALID,
                             "%s must be a boolean", kGlobalResCfgEnableAicpuUnfold);
    cfg.enable_aicpu_unfold = json.at(kGlobalResCfgEnableAicpuUnfold).get<bool>();
  }
  if (cfg.enable_aicpu_unfold.value_or(true) && cfg.task_stream_num.has_value()) {
    HIXL_CHK_BOOL_RET_STATUS(*cfg.task_stream_num == 1U, PARAM_INVALID,
                             "aicpu_unfold mode only supports fabric_memory.task_stream_num=1, got %zu",
                             *cfg.task_stream_num);
  }
  return SUCCESS;
}

Status ParseConnectPoolConfig(const nlohmann::json &json, ConnectPoolConfig &cfg) {
  IntegerFieldRange thread_num_range = {kGlobalResCfgConnectPoolThreadNum, kMinConnectPoolThreadNum,
                                        kMaxConnectPoolThreadNum, ""};
  HIXL_CHK_STATUS_RET(ParseIntegerFieldInRange(json, thread_num_range, cfg.thread_num),
                      "Failed to parse connect_pool.thread_num");
  IntegerFieldRange task_queue_capacity_range = {kGlobalResCfgConnectPoolTaskQueueCapacity,
                                                 kMinConnectPoolTaskQueueCapacity, kMaxConnectPoolTaskQueueCapacity,
                                                 ""};
  HIXL_CHK_STATUS_RET(ParseIntegerFieldInRange(json, task_queue_capacity_range, cfg.task_queue_capacity),
                      "Failed to parse connect_pool.task_queue_capacity");
  return SUCCESS;
}

Status ParseLinkPriority(const nlohmann::json &json, CommResourceConfigDesc &cfg) {
  if (!json.contains(kGlobalResCfgLinkPriority)) {
    return SUCCESS;
  }
  const auto &value = json.at(kGlobalResCfgLinkPriority);
  const auto raw_value = value.dump();
  HIXL_LOGI("Parse %s, raw:%s", kGlobalResCfgLinkPriority, raw_value.c_str());
  HIXL_CHK_BOOL_RET_STATUS(value.is_string() || value.is_array(), PARAM_INVALID,
                           "%s must be a string or a single-element string array, got type:%s",
                           kGlobalResCfgLinkPriority, value.type_name());
  HIXL_CHK_BOOL_RET_STATUS(!value.is_array() || value.size() == 1U, PARAM_INVALID,
                           "%s currently supports exactly one link type, got count:%zu", kGlobalResCfgLinkPriority,
                           value.size());
  const auto &entry = value.is_array() ? value.at(0) : value;
  HIXL_CHK_BOOL_RET_STATUS(entry.is_string(), PARAM_INVALID, "%s entry must be a string, got type:%s",
                           kGlobalResCfgLinkPriority, entry.type_name());
  const auto name = entry.get<std::string>();
  HIXL_CHK_BOOL_RET_STATUS(name == "PEER2NET" || name == "PEER2PEER", PARAM_INVALID,
                           "Invalid %s:%s, expected exactly PEER2NET or PEER2PEER (uppercase)",
                           kGlobalResCfgLinkPriority, name.c_str());
  cfg.link_priority = std::vector<LinkType>{name == "PEER2NET" ? LinkType::PEER2NET : LinkType::PEER2PEER};
  HIXL_LOGI("Parsed %s:%s", kGlobalResCfgLinkPriority, name.c_str());
  return SUCCESS;
}

Status ParseChannelPoolConfig(const nlohmann::json &json, ChannelPoolConfig &cfg) {
  IntegerFieldRange max_channel_range = {kGlobalResCfgChannelPoolMaxChannel, kMinChannelPoolMaxChannel,
                                         kMaxChannelPoolMaxChannel, ""};
  HIXL_CHK_STATUS_RET(ParseIntegerFieldInRange(json, max_channel_range, cfg.max_channel),
                      "Failed to parse channel_pool.max_channel");
  return SUCCESS;
}

Status ParseCommResourceConfig(const nlohmann::json &json, CommResourceConfigDesc &cfg) {
  if (json.contains(kGlobalResCfgRoceHixlBackend)) {
    HIXL_CHK_BOOL_RET_STATUS(json.at(kGlobalResCfgRoceHixlBackend).is_boolean(), PARAM_INVALID, "%s must be a boolean",
                             kGlobalResCfgRoceHixlBackend);
    cfg.roce_hixl_backend = json.at(kGlobalResCfgRoceHixlBackend).get<bool>();
  }
  HIXL_CHK_STATUS_RET(ParseLinkPriority(json, cfg), "Failed to parse link priority");
  if (json.contains(kGlobalResCfgProtocolDesc)) {
    const auto &protocol_desc = json.at(kGlobalResCfgProtocolDesc);
    cfg.protocol_desc = protocol_desc.is_string() ? std::vector<std::string>{protocol_desc.get<std::string>()}
                                                  : protocol_desc.get<std::vector<std::string>>();
  }
  IntegerFieldRange listen_port_range = {kGlobalResCfgListenPort, kMinListenPort, kMaxListenPort, ""};
  HIXL_CHK_STATUS_RET(ParseIntegerFieldInRange(json, listen_port_range, cfg.listen_port),
                      "Failed to parse comm_resource_config.listen_port");
  IntegerFieldRange qos_range = {kGlobalResCfgQos, kQosMin, kQosMax, ""};
  HIXL_CHK_STATUS_RET(ParseIntegerFieldInRange(json, qos_range, cfg.qos), "Failed to parse comm_resource_config.qos");
  IntegerFieldRange max_active_channels_range = {kGlobalResCfgMaxActiveChannels, kMinActiveChannels, kMaxActiveChannels,
                                                 ""};
  HIXL_CHK_STATUS_RET(ParseIntegerFieldInRange(json, max_active_channels_range, cfg.max_active_channels),
                      "Failed to parse comm_resource_config.max_active_channels");
  const IntegerFieldRange roce_retry_cnt_range = {kGlobalResCfgRoceRetryCnt, kRoceRetryCntMin, kRoceRetryCntMax, ""};
  HIXL_CHK_STATUS_RET(ParseIntegerFieldInRange(json, roce_retry_cnt_range, cfg.roce_retry_cnt),
                      "Failed to parse roce_config.retry_cnt");
  const IntegerFieldRange roce_timeout_range = {kGlobalResCfgRoceTimeout, kRoceTimeoutMin, kRoceTimeoutMax, ""};
  HIXL_CHK_STATUS_RET(ParseIntegerFieldInRange(json, roce_timeout_range, cfg.roce_timeout),
                      "Failed to parse roce_config.timeout");
  IntegerFieldRange multi_worker_num_range = {kGlobalResCfgNumWorkers, 1U, kMaxMultiWorkerNum, ""};
  HIXL_CHK_STATUS_RET(ParseIntegerFieldInRange(json, multi_worker_num_range, cfg.multi_worker_num),
                      "Failed to parse comm_resource_config.multi_channel.num_workers");
  IntegerFieldRange split_batch_range = {kGlobalResCfgSplitBatchSize, 1U, std::numeric_limits<uint32_t>::max(), ""};
  HIXL_CHK_STATUS_RET(ParseIntegerFieldInRange(json, split_batch_range, cfg.multi_channel_split_batch_size),
                      "Failed to parse comm_resource_config.multi_channel.split_batch_size");
  if (json.contains(kGlobalResCfgNicTopoPath)) {
    const auto &path_json = json.at(kGlobalResCfgNicTopoPath);
    HIXL_CHK_BOOL_RET_STATUS(path_json.is_string(), PARAM_INVALID, "%s must be a string", kGlobalResCfgNicTopoPath);
    const std::string path = path_json.get<std::string>();
    if (!path.empty()) {
      cfg.nic_topo_path = path;
    }
  }
  return SUCCESS;
}

Status ParseTransferConfig(const nlohmann::json &json, TransferConfig &cfg) {
  constexpr const char *kMaxTransferCountKey = kGlobalResCfgTransferCount;
  if (!json.contains(kMaxTransferCountKey)) {
    return SUCCESS;
  }
  const auto &value = json.at(kMaxTransferCountKey);
  HIXL_CHK_BOOL_RET_STATUS((value.is_number_integer() || value.is_number_unsigned()) || value.is_string(),
                           PARAM_INVALID, "%s must be an integer or decimal integer string", kMaxTransferCountKey);
  const int64_t count = JsonToNumber<int64_t>(value);
  HIXL_CHK_BOOL_RET_STATUS(count >= 1 && count <= static_cast<int64_t>(kMaxTransferCountPerBatch), PARAM_INVALID,
                           "%s must be in [1, %u], got %lld", kMaxTransferCountKey, kMaxTransferCountPerBatch,
                           static_cast<long long>(count));
  cfg.max_transfer_count_per_batch = static_cast<uint32_t>(count);
  cfg.max_transfer_count_per_batch_configured = true;
  return SUCCESS;
}

constexpr const char *kGlobalResCfgListenInfo = "connect_config.listen_info";
constexpr const char *kGlobalResCfgConnectTimeout = "connect_config.timeout";

Status ParseListenInfoOption(const nlohmann::json &json, GlobalResourceConfig &cfg) {
  if (!json.contains(kGlobalResCfgListenInfo)) {
    return SUCCESS;
  }
  const auto &listen_json = json.at(kGlobalResCfgListenInfo);
  HIXL_CHK_BOOL_RET_STATUS(listen_json.is_string(), PARAM_INVALID, "listen_info must be a string");
  std::string listen_ip;
  int32_t listen_port = -1;
  const std::string listen_info = listen_json.get<std::string>();
  // Port must be [1, 65535]; 0 not allowed in config
  HIXL_CHK_STATUS_RET(EngineMd::ParseListenInfoRequirePort(listen_info, listen_ip, listen_port),
                      "listen_info is invalid: %s, expect ${ip}:${port} with port in [1,65535].", listen_info.c_str());
  cfg.listen_info = listen_info;
  return SUCCESS;
}

Status ParseLocalCommResPath(const nlohmann::json &json, GlobalResourceConfig &cfg) {
  if (!json.contains(kGlobalResCfgLocalCommResPath)) {
    return SUCCESS;
  }
  const auto &path_json = json.at(kGlobalResCfgLocalCommResPath);
  HIXL_CHK_BOOL_RET_STATUS(path_json.is_string(), PARAM_INVALID, "local_comm_res_path must be a string");
  cfg.local_comm_res_path = path_json.get<std::string>();
  HIXL_CHK_BOOL_RET_STATUS(!cfg.local_comm_res_path->empty(), PARAM_INVALID,
                           "local_comm_res_path must be a non-empty file path");
  return SUCCESS;
}

Status ValidateRegularFileSizeLimit(const std::string &path, size_t max_size_bytes, const char *field_name) {
  int fd = -1;
  size_t file_size = 0U;
  HIXL_CHK_STATUS_RET(OpenValidatedRegularFile(path, max_size_bytes, field_name, fd, file_size),
                      "Failed to validate %s, path:%s", field_name, path.c_str());
  (void)file_size;
  HIXL_MAKE_GUARD(close_fd, ([fd]() {
                    if (fd >= 0) {
                      (void)close(fd);
                    }
                  }));
  return SUCCESS;
}

Status ParseTopoFilePath(const nlohmann::json &json, GlobalResourceConfig &cfg) {
  if (!json.contains(kGlobalResCfgTopoFilePath)) {
    return SUCCESS;
  }
  const auto &path_json = json.at(kGlobalResCfgTopoFilePath);
  HIXL_CHK_BOOL_RET_STATUS(path_json.is_string(), PARAM_INVALID, "topo_file_path must be a string");
  const std::string path = path_json.get<std::string>();
  if (path.empty()) {
    return SUCCESS;
  }
  cfg.topo_file_path = path;
  return SUCCESS;
}

bool HasManualEndpointList(const HixlOptions &opts) {
  const auto lcr = opts.LocalCommRes();
  if (!lcr.has_value() || lcr->empty()) {
    return false;
  }
  try {
    const nlohmann::json config = nlohmann::json::parse(*lcr);
    return config.contains("net_instance_id") && config["net_instance_id"].is_string() &&
           config.contains("endpoint_list") && config["endpoint_list"].is_array() && !config["endpoint_list"].empty();
  } catch (const nlohmann::json::exception &) {
    return false;
  }
}

Status MaybeValidateTopoFilePath(const HixlOptions &opts) {
  const auto path = opts.TopoFilePath();
  if (!path.has_value() || path->empty()) {
    return SUCCESS;
  }
  if (HasManualEndpointList(opts)) {
    HIXL_LOGI("Skip topo_file_path validation because endpoint_list is provided");
    return SUCCESS;
  }
  return ValidateRegularFileSizeLimit(*path, kMaxTopoFileSizeBytes, kGlobalResCfgTopoFilePath);
}

Status MaybeValidateNicTopoPath(const HixlOptions &opts) {
  const auto path = opts.NicTopoPath();
  if (!path.has_value() || path->empty()) {
    return SUCCESS;
  }
  if (HasManualEndpointList(opts)) {
    HIXL_LOGI("Skip nic_topo_path validation because endpoint_list is provided");
    return SUCCESS;
  }
  return ValidateRegularFileSizeLimit(*path, kMaxTopoFileSizeBytes, kGlobalResCfgNicTopoPath);
}

Status ParseGlobalResourceConfigJson(const nlohmann::json &json, GlobalResourceConfig &cfg) {
  HIXL_CHK_STATUS_RET(ParseUbMemoryConfig(json, cfg.fabric_memory), "Failed to parse UbMemoryConfig");
  HIXL_CHK_STATUS_RET(ParseConnectPoolConfig(json, cfg.connect_pool), "Failed to parse ConnectPoolConfig");
  HIXL_CHK_STATUS_RET(ParseChannelPoolConfig(json, cfg.channel_pool), "Failed to parse ChannelPoolConfig");
  HIXL_CHK_STATUS_RET(ParseCommResourceConfig(json, cfg.comm_resource_config), "Failed to parse CommResourceConfig");
  HIXL_CHK_STATUS_RET(ParseTransferConfig(json, cfg.transfer_config), "Failed to parse TransferConfig");
  HIXL_CHK_STATUS_RET(ParseLocalCommResPath(json, cfg), "Failed to parse local_comm_res_path");
  HIXL_CHK_STATUS_RET(ParseListenInfoOption(json, cfg), "Failed to parse connect_config.listen_info");
  const IntegerFieldRange connect_timeout_range = {kGlobalResCfgConnectTimeout, kMinConnectTimeoutMs,
                                                   kMaxConnectTimeoutMs, ""};
  HIXL_CHK_STATUS_RET(ParseIntegerFieldInRange(json, connect_timeout_range, cfg.connect_timeout_ms),
                      "Failed to parse connect_config.timeout");
  HIXL_CHK_STATUS_RET(ParseTopoFilePath(json, cfg), "Failed to parse topo_file_path");
  HIXL_CHK_STATUS_RET(ParseTlsConfig(json, cfg.tls_config), "Failed to parse tls_config");
  return SUCCESS;
}

void AppendFabricMemoryJson(nlohmann::json &json, const UbMemoryConfig &cfg) {
  if (cfg.max_capacity.has_value()) {
    json[kGlobalResCfgMaxCapacity] = cfg.max_capacity.value();
  }
  if (cfg.start_address.has_value()) {
    json[kGlobalResCfgStartAddress] = cfg.start_address.value();
  }
  if (cfg.task_stream_num.has_value()) {
    json[kGlobalResCfgTaskStreamNum] = cfg.task_stream_num.value();
  }
  if (cfg.enable_aicpu_unfold.has_value()) {
    json[kGlobalResCfgEnableAicpuUnfold] = cfg.enable_aicpu_unfold.value();
  }
}

std::string DumpGlobalResourceConfig(const nlohmann::json &json) {
  return json.empty() ? std::string() : json.dump();
}

std::string RedactOptionValue(const char *key, const char *value) {
  if (value == nullptr) {
    return std::string();
  }
  if (key == nullptr || std::strcmp(key, OPTION_GLOBAL_RESOURCE_CONFIG) != 0) {
    return std::string(value);
  }
  try {
    auto json = nlohmann::json::parse(value);
    if (json.contains("tls_config.key_pem")) {
      json["tls_config.key_pem"] = "<redacted>";
    }
    return json.dump();
  } catch (const nlohmann::json::exception &) {
    return "<redacted>";
  }
}
}  // namespace

HixlOptions::~HixlOptions() {
  WipeTlsKey();
}

Status HixlOptions::Parse(const std::map<AscendString, AscendString> &options, HixlOptions &result) {
  HIXL_LOGI("Start parsing options, total options count: %zu", options.size());
  for (const auto &pair : options) {
    const std::string redacted = RedactOptionValue(pair.first.GetString(), pair.second.GetString());
    HIXL_LOGI("  option key: \"%s\", value: \"%s\"", pair.first.GetString(), redacted.c_str());
  }
  result.raw_options_ = options;
  for (const auto &pair : options) {
    result.parsed_keys_.insert(pair.first.GetString());
  }
  HIXL_CHK_STATUS_RET(result.ParseRdmaOptions(options), "Failed to parse RDMA options.");
  HIXL_CHK_STATUS_RET(result.ParseEndpointOptions(options), "Failed to parse endpoint options.");
  HIXL_CHK_STATUS_RET(result.ParseUbMemOptions(options), "Failed to parse UbMem options.");
  HIXL_CHK_STATUS_RET(result.ParseAutoConnectOptions(options), "Failed to parse AutoConnect options.");
  HIXL_CHK_STATUS_RET(result.ParseGlobalResourceConfig(options), "Failed to parse GlobalResourceConfig.");
  HIXL_CHK_STATUS_RET(result.ApplyUbMemEquivalence(), "Failed to apply ubmem protocol equivalence.");
  HIXL_CHK_STATUS_RET(result.ResolveLocalCommResFromFile(), "Failed to resolve LocalCommRes from file.");
  HIXL_CHK_STATUS_RET(MaybeValidateTopoFilePath(result), "Failed to validate topo_file_path");
  HIXL_CHK_STATUS_RET(MaybeValidateNicTopoPath(result), "Failed to validate %s", kGlobalResCfgNicTopoPath);
  return SUCCESS;
}

Status HixlOptions::CheckSupportedOptions(const std::unordered_set<std::string> &supported_keys) const {
  for (const auto &key : parsed_keys_) {
    HIXL_CHK_BOOL_RET_STATUS(supported_keys.count(key) != 0, PARAM_INVALID, "Unsupported option '%s' for this engine",
                             key.c_str());
  }
  return SUCCESS;
}

std::vector<std::string> HixlOptions::GetProtocolDesc() const {
  if (!global_resource_config_.has_value() ||
      !global_resource_config_->comm_resource_config.protocol_desc.has_value()) {
    return {};
  }
  return *global_resource_config_->comm_resource_config.protocol_desc;
}

bool HixlOptions::HasProtocolDesc(const std::string &token) const {
  const auto protocol_desc = GetProtocolDesc();
  return std::find(protocol_desc.begin(), protocol_desc.end(), token) != protocol_desc.end();
}

std::optional<std::string> HixlOptions::TopoFilePath() const {
  if (!global_resource_config_.has_value() || !global_resource_config_->topo_file_path.has_value()) {
    return std::nullopt;
  }
  return global_resource_config_->topo_file_path;
}

std::optional<std::string> HixlOptions::NicTopoPath() const {
  if (!global_resource_config_.has_value() ||
      !global_resource_config_->comm_resource_config.nic_topo_path.has_value()) {
    return std::nullopt;
  }
  return global_resource_config_->comm_resource_config.nic_topo_path;
}

Status HixlOptions::ParseRdmaOptions(const std::map<AscendString, AscendString> &options) {
  std::string traffic_class_str;
  const auto &hixl_tc_it = options.find(hixl::OPTION_RDMA_TRAFFIC_CLASS);
  const auto &adxl_tc_it = options.find(adxl::OPTION_RDMA_TRAFFIC_CLASS);
  auto tc_it = (hixl_tc_it != options.cend()) ? hixl_tc_it : adxl_tc_it;
  if (tc_it != options.cend()) {
    traffic_class_str = tc_it->second.GetString();
  }
  if (traffic_class_str.empty()) {
    const char *env_ret = std::getenv("HCCL_RDMA_TC");
    if (env_ret != nullptr) {
      traffic_class_str = env_ret;
    }
  }
  if (!traffic_class_str.empty()) {
    int32_t traffic_class = 0;
    HIXL_CHK_STATUS_RET(ToNumber(traffic_class_str, traffic_class), "Traffic class is invalid, value = %s",
                        traffic_class_str.c_str());
    HIXL_CHK_BOOL_RET_STATUS(traffic_class >= kMinRdmaTrafficClass && traffic_class <= kMaxRdmaTrafficClass &&
                                 (traffic_class % kRdmaTrafficClassAlign == 0),
                             PARAM_INVALID,
                             "Traffic class is invalid, value = %d, must be between 0-255 and a multiple of 4",
                             traffic_class);
    rdma_traffic_class_ = static_cast<uint8_t>(traffic_class);
    HIXL_EVENT("Set rdma traffic class to %u", rdma_traffic_class_.value());
  }

  std::string service_level_str;
  const auto &hixl_sl_it = options.find(hixl::OPTION_RDMA_SERVICE_LEVEL);
  const auto &adxl_sl_it = options.find(adxl::OPTION_RDMA_SERVICE_LEVEL);
  auto sl_it = (hixl_sl_it != options.cend()) ? hixl_sl_it : adxl_sl_it;
  if (sl_it != options.cend()) {
    service_level_str = sl_it->second.GetString();
  }
  if (service_level_str.empty()) {
    const char *env_ret = std::getenv("HCCL_RDMA_SL");
    if (env_ret != nullptr) {
      service_level_str = env_ret;
    }
  }
  if (!service_level_str.empty()) {
    int32_t service_level = 0;
    HIXL_CHK_STATUS_RET(ToNumber(service_level_str, service_level), "Service level is invalid, value = %s",
                        service_level_str.c_str());
    HIXL_CHK_BOOL_RET_STATUS(service_level >= kMinRdmaServiceLevel && service_level <= kMaxRdmaServiceLevel,
                             PARAM_INVALID, "service_level must be in [0, 7], value = %d", service_level);
    rdma_service_level_ = static_cast<uint8_t>(service_level);
    HIXL_EVENT("Set rdma service level to %u", rdma_service_level_.value());
  }
  return SUCCESS;
}

Status HixlOptions::ParseEndpointOptions(const std::map<AscendString, AscendString> &options) {
  const auto &hixl_lcr_it = options.find(hixl::OPTION_LOCAL_COMM_RES);
  const auto &adxl_lcr_it = options.find(adxl::OPTION_LOCAL_COMM_RES);
  auto lcr_it = (hixl_lcr_it != options.cend()) ? hixl_lcr_it : adxl_lcr_it;
  if (lcr_it != options.cend()) {
    local_comm_res_ = std::string(lcr_it->second.GetString());
    HIXL_EVENT("ParseEndpointOptions success: local_comm_res=%s", local_comm_res_.value_or("").c_str());
  }
  return SUCCESS;
}

Status HixlOptions::ApplyUbMemEquivalence() {
  const bool enable = enable_ubmem_.value_or(false) || HasProtocolDesc(kProtocolUbmem);
  if (!enable) {
    return SUCCESS;
  }
  enable_ubmem_ = true;
  if (!global_resource_config_.has_value()) {
    global_resource_config_ = GlobalResourceConfig{};
  }
  auto &crc = global_resource_config_->comm_resource_config;
  if (enable_ubmem_.value_or(false) && !HasProtocolDesc(kProtocolUbmem)) {
    HIXL_EVENT(
        "EnableUseFabricMem overrides protocol_desc to ubmem only; use explicit ubmem plus other protocol_desc "
        "to enable both");
    crc.protocol_desc = std::vector<std::string>{kProtocolUbmem};
  } else if (!crc.protocol_desc.has_value()) {
    crc.protocol_desc = std::vector<std::string>{};
  }
  if (std::find(crc.protocol_desc->begin(), crc.protocol_desc->end(), kProtocolUbmem) == crc.protocol_desc->end()) {
    crc.protocol_desc->push_back(kProtocolUbmem);
  }
  auto &fm = global_resource_config_->fabric_memory;
  if (fm.task_stream_num.has_value() && crc.multi_worker_num.has_value()) {
    HIXL_CHK_BOOL_RET_STATUS(static_cast<uint32_t>(*fm.task_stream_num) == *crc.multi_worker_num, PARAM_INVALID,
                             "fabric_memory.task_stream_num and multi_channel.num_workers mismatch, stream_num:%zu, "
                             "num_workers:%u",
                             *fm.task_stream_num, *crc.multi_worker_num);
  } else if (fm.task_stream_num.has_value()) {
    crc.multi_worker_num = static_cast<uint32_t>(*fm.task_stream_num);
  } else if (crc.multi_worker_num.has_value()) {
    fm.task_stream_num = static_cast<size_t>(*crc.multi_worker_num);
  }
  if (fm.enable_aicpu_unfold.value_or(true) && crc.multi_worker_num.value_or(1U) > 1U) {
    HIXL_LOGE(PARAM_INVALID, "aicpu_unfold mode only supports multi_channel.num_workers=1, got %u",
              crc.multi_worker_num.value_or(1U));
    return PARAM_INVALID;
  }
  HIXL_EVENT("ApplyUbMemEquivalence success: protocol_desc has ubmem, task_stream_num maps to num_workers");
  return SUCCESS;
}

Status HixlOptions::ParseUbMemOptions(const std::map<AscendString, AscendString> &options) {
  const auto &efm_it = options.find(hixl::OPTION_ENABLE_USE_FABRIC_MEM);
  if (efm_it != options.end() && !std::string(efm_it->second.GetString()).empty()) {
    uint32_t enabled = 0U;
    HIXL_CHK_STATUS_RET(ToNumber(std::string(efm_it->second.GetString()), enabled), "%s is invalid, value = %s",
                        hixl::OPTION_ENABLE_USE_FABRIC_MEM, efm_it->second.GetString());
    HIXL_CHK_BOOL_RET_STATUS(enabled == 0U || enabled == 1U, PARAM_INVALID, "%s is invalid, should be zero or one.",
                             hixl::OPTION_ENABLE_USE_FABRIC_MEM);
    enable_ubmem_ = (enabled == 1U);
    HIXL_EVENT("ParseUbMemOptions success: enable_fabric_mem=%s", enable_ubmem_.value() ? "true" : "false");
  }
  return SUCCESS;
}

Status HixlOptions::ParseAutoConnectOptions(const std::map<AscendString, AscendString> &options) {
  const auto &ac_it = options.find(hixl::OPTION_AUTO_CONNECT);
  if (ac_it == options.end()) {
    return SUCCESS;
  }

  const std::string auto_connect_str = ac_it->second.GetString();
  HIXL_CHK_BOOL_RET_STATUS(!auto_connect_str.empty(), PARAM_INVALID, "%s value is empty, should be zero or one.",
                           hixl::OPTION_AUTO_CONNECT);
  uint32_t auto_connect = 0U;
  HIXL_CHK_STATUS_RET(ToNumber(auto_connect_str, auto_connect), "%s is invalid, value = %s", hixl::OPTION_AUTO_CONNECT,
                      auto_connect_str.c_str());
  HIXL_CHK_BOOL_RET_STATUS(auto_connect == 0U || auto_connect == 1U, PARAM_INVALID,
                           "%s is invalid, should be zero or one.", hixl::OPTION_AUTO_CONNECT);
  auto_connect_ = (auto_connect == 1U);
  HIXL_EVENT("ParseAutoConnectOptions success: auto_connect=%d", auto_connect_.value());
  return SUCCESS;
}

Status HixlOptions::ParseGlobalResourceConfig(const std::string &config_str) {
  try {
    auto json = nlohmann::json::parse(config_str);
    if (!json.is_object()) {
      HIXL_LOGE(PARAM_INVALID, "GlobalResourceConfig must be a JSON object.");
      return PARAM_INVALID;
    }
    GlobalResourceConfig cfg{};
    HIXL_CHK_STATUS_RET(ParseGlobalResourceConfigJson(json, cfg), "Parse GlobalResourceConfig failed.");
    global_resource_config_ = std::move(cfg);
    if (json.contains("tls_config.key_pem")) {
      json.erase("tls_config.key_pem");
    }
    const auto raw_it = raw_options_.find(hixl::OPTION_GLOBAL_RESOURCE_CONFIG);
    if (raw_it != raw_options_.end()) {
      const std::string sanitized = json.dump();
      raw_it->second = AscendString(sanitized.c_str());
    }
    return SUCCESS;
  } catch (const nlohmann::json::parse_error &e) {
    HIXL_LOGE(PARAM_INVALID, "Failed to parse GlobalResourceConfig json, parse_error_id:%d, byte:%zu", e.id, e.byte);
    return PARAM_INVALID;
  } catch (const nlohmann::json::exception &e) {
    HIXL_LOGE(PARAM_INVALID, "Failed to parse GlobalResourceConfig json, error_id:%d", e.id);
    return PARAM_INVALID;
  }
}

void HixlOptions::WipeTlsKey() {
  if (global_resource_config_.has_value()) {
    global_resource_config_->tls_config.WipeKey();
  }
  raw_options_.erase(hixl::OPTION_GLOBAL_RESOURCE_CONFIG);
}

Status HixlOptions::ParseGlobalResourceConfig(const std::map<AscendString, AscendString> &options) {
  const auto &config_it = options.find(hixl::OPTION_GLOBAL_RESOURCE_CONFIG);
  if (config_it == options.end()) {
    return SUCCESS;
  }
  const std::string config_str = config_it->second.GetString();
  if (config_str.empty()) {
    return SUCCESS;
  }
  return ParseGlobalResourceConfig(config_str);
}

Status HixlOptions::ResolveLocalCommResFromFile() {
  if (!global_resource_config_.has_value() || !global_resource_config_->local_comm_res_path.has_value()) {
    return SUCCESS;
  }
  if (local_comm_res_.has_value() && !local_comm_res_->empty()) {
    HIXL_EVENT("OPTION_LOCAL_COMM_RES is set, ignore local_comm_res_path file path: %s",
               global_resource_config_->local_comm_res_path->c_str());
    return SUCCESS;
  }

  const std::string &path = *global_resource_config_->local_comm_res_path;
  std::string content;
  HIXL_CHK_STATUS_RET(ReadLocalCommResFile(path, content), "Failed to read local_comm_res_path file, path:%s",
                      path.c_str());
  local_comm_res_ = std::move(content);
  HIXL_EVENT("Resolved local_comm_res from file successfully, path:%s, content_size:%zu bytes", path.c_str(),
             local_comm_res_->size());
  return SUCCESS;
}

const std::unordered_set<std::string> &GetSupportedOptionKeys() {
  static const std::unordered_set<std::string> kSupportedOptions = {
      OPTION_ENABLE_USE_FABRIC_MEM,    OPTION_RDMA_TRAFFIC_CLASS,
      adxl::OPTION_RDMA_TRAFFIC_CLASS, OPTION_RDMA_SERVICE_LEVEL,
      adxl::OPTION_RDMA_SERVICE_LEVEL, OPTION_LOCAL_COMM_RES,
      adxl::OPTION_LOCAL_COMM_RES,     OPTION_BUFFER_POOL,
      adxl::OPTION_BUFFER_POOL,        OPTION_AUTO_CONNECT,
      adxl::OPTION_AUTO_CONNECT,       OPTION_GLOBAL_RESOURCE_CONFIG};
  return kSupportedOptions;
}

std::string SerializeGlobalResourceConfigForServer(const GlobalResourceConfig &config) {
  nlohmann::json json;
  const auto &comm = config.comm_resource_config;
  if (comm.roce_hixl_backend) {
    json[kGlobalResCfgRoceHixlBackend] = true;
  }
  if (comm.listen_port.has_value()) {
    json[kGlobalResCfgListenPort] = comm.listen_port.value();
  }
  if (comm.max_active_channels.has_value()) {
    json[kGlobalResCfgMaxActiveChannels] = comm.max_active_channels.value();
  }
  if (comm.roce_retry_cnt.has_value()) {
    json[kGlobalResCfgRoceRetryCnt] = comm.roce_retry_cnt.value();
  }
  if (comm.roce_timeout.has_value()) {
    json[kGlobalResCfgRoceTimeout] = comm.roce_timeout.value();
  }
  AppendFabricMemoryJson(json, config.fabric_memory);
  return DumpGlobalResourceConfig(json);
}

std::string SerializeGlobalResourceConfigForClient(const GlobalResourceConfig &config, std::optional<uint8_t> rdma_tc,
                                                   std::optional<uint8_t> rdma_sl) {
  nlohmann::json json;
  const auto &comm = config.comm_resource_config;
  if (comm.roce_hixl_backend) {
    json[kGlobalResCfgRoceHixlBackend] = true;
  }
  if (comm.qos.has_value()) {
    json[kGlobalResCfgQos] = comm.qos.value();
  } else if (!rdma_tc.has_value() && !rdma_sl.has_value()) {
    json[kGlobalResCfgQos] = kQosDefault;
  }
  if (comm.max_active_channels.has_value()) {
    json[kGlobalResCfgMaxActiveChannels] = comm.max_active_channels.value();
  }
  if (comm.roce_retry_cnt.has_value()) {
    json[kGlobalResCfgRoceRetryCnt] = comm.roce_retry_cnt.value();
  }
  if (comm.roce_timeout.has_value()) {
    json[kGlobalResCfgRoceTimeout] = comm.roce_timeout.value();
  }
  AppendFabricMemoryJson(json, config.fabric_memory);
  if (config.transfer_config.max_transfer_count_per_batch_configured) {
    json[kGlobalResCfgTransferCount] = config.transfer_config.max_transfer_count_per_batch;
  }
  return DumpGlobalResourceConfig(json);
}

}  // namespace hixl

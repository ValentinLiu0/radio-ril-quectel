/*
 * Copyright (C) 2026 Valentin Liu
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 */

#include "common/Config.h"

#include <android-base/properties.h>

#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>

#include "common/Log.h"

namespace quectel {
namespace {

constexpr char kConfigPath[] = "/vendor/etc/radio-ril-quectel.conf";

std::map<std::string, std::string> readFile(const std::string& path) {
    std::map<std::string, std::string> values;
    std::ifstream in(path);
    if (!in) return values;
    std::string line;
    while (std::getline(in, line)) {
        auto hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string value = line.substr(eq + 1);
        auto trim = [](std::string* s) {
            const char* ws = " \t\r\n";
            auto begin = s->find_first_not_of(ws);
            if (begin == std::string::npos) {
                s->clear();
                return;
            }
            auto end = s->find_last_not_of(ws);
            *s = s->substr(begin, end - begin + 1);
        };
        trim(&key);
        trim(&value);
        if (!key.empty()) values[key] = value;
    }
    return values;
}

std::string get(const std::map<std::string, std::string>& values,
                const std::string& key, const std::string& prop,
                const std::string& fallback) {
    auto it = values.find(key);
    if (it != values.end() && !it->second.empty()) return it->second;
    std::string fromProp = android::base::GetProperty(prop, "");
    if (!fromProp.empty()) return fromProp;
    return fallback;
}

bool getBool(const std::map<std::string, std::string>& values,
             const std::string& key, const std::string& prop, bool fallback) {
    std::string v = get(values, key, prop, fallback ? "1" : "0");
    return v == "1" || v == "true" || v == "yes" || v == "on";
}

int getInt(const std::map<std::string, std::string>& values,
           const std::string& key, const std::string& prop, int fallback) {
    std::string v = get(values, key, prop, std::to_string(fallback));
    char* end = nullptr;
    long parsed = std::strtol(v.c_str(), &end, 10);
    if (end == v.c_str() || *end != '\0') return fallback;
    return static_cast<int>(parsed);
}

}  // namespace

Config loadConfig() {
    Config c;
    const auto values = readFile(kConfigPath);

    c.backend = get(values, "backend", "vendor.radio.quectel.backend", c.backend);

    c.atPort = get(values, "at_port", "vendor.radio.quectel.at_port", c.atPort);
    c.atBaud = getInt(values, "at_baud", "vendor.radio.quectel.at_baud", c.atBaud);
    c.dataMode = get(values, "data_mode", "vendor.radio.quectel.data_mode", c.dataMode);
    c.dataInterface =
            get(values, "data_interface", "vendor.radio.quectel.data_interface", "");
    c.provisionUsbnet =
            getBool(values, "provision_usbnet", "vendor.radio.quectel.provision_usbnet", false);
    c.simHotplug = getInt(values, "sim_hotplug", "vendor.radio.quectel.sim_hotplug", 0);
    c.dataCid = getInt(values, "data_cid", "vendor.radio.quectel.data_cid", c.dataCid);
    c.dataDhcp = getBool(values, "data_dhcp", "vendor.radio.quectel.data_dhcp", c.dataDhcp);
    c.staticIp = get(values, "data_static_ip", "vendor.radio.quectel.data_static_ip",
                     c.staticIp);
    c.staticGateway = get(values, "data_static_gateway",
                          "vendor.radio.quectel.data_static_gateway", c.staticGateway);
    c.staticDns = get(values, "data_static_dns", "vendor.radio.quectel.data_static_dns",
                      c.staticDns);
    c.simSlotCount = getInt(values, "sim_slot_count", "vendor.radio.quectel.sim_slot_count",
                            c.simSlotCount);
    c.openRetryMs = getInt(values, "open_retry_ms", "vendor.radio.quectel.open_retry_ms",
                           c.openRetryMs);

    QLOGI("config: at=%s@%d data=%s if=%s cid=%d dhcp=%d slots=%d", c.atPort.c_str(),
          c.atBaud, c.dataMode.c_str(), c.dataInterface.c_str(), c.dataCid, c.dataDhcp,
          c.simSlotCount);
    return c;
}

}  // namespace quectel

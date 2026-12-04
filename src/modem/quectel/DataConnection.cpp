/*
 * Copyright (C) 2026 Valentin Liu
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 */

#include "modem/quectel/DataConnection.h"

#include <android-base/properties.h>
#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netutils/ifc.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <thread>
#include <vector>

#include "common/Log.h"
#include "modem/quectel/AtUtil.h"

extern "C" int do_dhcp(char* ifname);

namespace quectel {
namespace modem {
namespace quectel {
namespace {

std::string ipv4ToString(in_addr_t addr) {
    char buf[INET_ADDRSTRLEN] = {};
    struct in_addr a {.s_addr = addr};
    if (!inet_ntop(AF_INET, &a, buf, sizeof(buf))) return {};
    return buf;
}

std::optional<std::pair<std::string, int>> parseCidr(const std::string& value) {
    auto slash = value.find('/');
    std::string ip = slash == std::string::npos ? value : value.substr(0, slash);
    int prefix = 24;
    if (slash != std::string::npos) {
        auto parsed = atutil::toInt(value.substr(slash + 1));
        if (!parsed || *parsed < 0 || *parsed > 32) return std::nullopt;
        prefix = *parsed;
    }
    struct in_addr addr {};
    if (inet_pton(AF_INET, ip.c_str(), &addr) != 1) return std::nullopt;
    return std::make_pair(ip, prefix);
}

}  // namespace

DataConnection::DataConnection(const Config& config) : mConfig(config) {}

DataConnection::~DataConnection() { deactivate(); }

std::optional<HostNetwork> DataConnection::activate() {
    const std::string ifname = detectInterface();
    if (ifname.empty()) {
        QLOGE("data: no ECM/RNDIS interface found");
        return std::nullopt;
    }
    mIfname = ifname;
    QLOGI("data: using interface %s", ifname.c_str());

    if (mConfig.dataDhcp) {
        auto network = runDhcp(ifname);
        if (network) return network;
        QLOGW("data: DHCP failed on %s, checking the interface address", ifname.c_str());
    }
    // The interface may already have an address from the module's internal
    // DHCP server (or from an earlier session).  Reporting it is essential:
    // netd installs the link address returned by RIL, and a mismatched
    // static fallback leaves the cellular network unreachable.
    if (auto network = existingConfig(ifname)) return network;
    return staticConfig(ifname);
}

std::string DataConnection::detectInterface() {
    if (!mConfig.dataInterface.empty()) return mConfig.dataInterface;

    static const char* const kCandidates[] = {"usb0", "eth1", "rndis0", "ecm0", "usb1"};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (std::chrono::steady_clock::now() < deadline) {
        for (const char* candidate : kCandidates) {
            if (if_nametoindex(candidate) != 0) return candidate;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    return {};
}

std::optional<HostNetwork> DataConnection::runDhcp(const std::string& ifname) {
    if (ifc_init() != 0) {
        QLOGE("data: ifc_init failed: %s", strerror(errno));
        return std::nullopt;
    }
    if (ifc_up(ifname.c_str()) != 0) {
        QLOGW("data: ifc_up(%s) failed: %s", ifname.c_str(), strerror(errno));
    }

    char name[IFNAMSIZ] = {};
    snprintf(name, sizeof(name), "%s", ifname.c_str());
    int rc = do_dhcp(name);
    if (rc != 0) {
        QLOGW("data: do_dhcp(%s) failed", ifname.c_str());
        ifc_close();
        return std::nullopt;
    }

    ifc_init();
    in_addr_t address = 0;
    int prefix = 0;
    unsigned flags = 0;
    if (ifc_get_info(ifname.c_str(), &address, &prefix, &flags) != 0 || address == 0) {
        QLOGW("data: ifc_get_info(%s) failed", ifname.c_str());
        ifc_close();
        return std::nullopt;
    }

    HostNetwork network;
    network.ifname = ifname;
    network.ipv4 = ipv4ToString(address);
    network.prefixLength = prefix;
    network.gateway = routeGateway(ifname);
    network.dns1 = android::base::GetProperty("net." + ifname + ".dns1", "");
    network.dns2 = android::base::GetProperty("net." + ifname + ".dns2", "");
    // In ECM/RNDIS mode the module is the DNS proxy at the peer address.
    if (network.dns1.empty()) network.dns1 = network.gateway;
    if (network.dns1.empty()) network.dns1 = mConfig.staticDns;

    // Routing in Android is owned by netd, which will install its own rules
    // and routes from the parameters we report.  Drop the legacy main-table
    // default route do_dhcp just installed so it cannot shadow netd.
    ifc_remove_default_route(ifname.c_str());
    ifc_close();

    QLOGI("data: DHCP %s/%d gw=%s dns=%s,%s", network.ipv4.c_str(), network.prefixLength,
          network.gateway.c_str(), network.dns1.c_str(), network.dns2.c_str());
    return network;
}

std::optional<HostNetwork> DataConnection::existingConfig(const std::string& ifname) {
    if (ifc_init() != 0) return std::nullopt;
    in_addr_t address = 0;
    int prefix = 0;
    unsigned flags = 0;
    if (ifc_get_info(ifname.c_str(), &address, &prefix, &flags) != 0 || address == 0) {
        ifc_close();
        return std::nullopt;
    }
    // Do not report an IPv4 link-local address as a usable PDP address.
    const uint32_t host = ntohl(address);
    if ((host & 0xFFFF0000U) == 0xA9FE0000U) {
        ifc_close();
        return std::nullopt;
    }
    HostNetwork network;
    network.ifname = ifname;
    network.ipv4 = ipv4ToString(address);
    network.prefixLength = prefix > 0 ? prefix : 24;
    network.gateway = routeGateway(ifname);
    if (network.gateway.empty()) network.gateway = mConfig.staticGateway;
    network.dns1 = android::base::GetProperty("net." + ifname + ".dns1", "");
    network.dns2 = android::base::GetProperty("net." + ifname + ".dns2", "");
    if (network.dns1.empty()) network.dns1 = network.gateway;
    ifc_close();
    QLOGI("data: using existing address %s/%d gw=%s dns=%s", network.ipv4.c_str(),
          network.prefixLength, network.gateway.c_str(), network.dns1.c_str());
    return network;
}

std::optional<HostNetwork> DataConnection::staticConfig(const std::string& ifname) {
    auto parsed = parseCidr(mConfig.staticIp);
    if (!parsed) {
        QLOGE("data: invalid static address %s", mConfig.staticIp.c_str());
        return std::nullopt;
    }
    HostNetwork network;
    network.ifname = ifname;
    network.ipv4 = parsed->first;
    network.prefixLength = parsed->second;
    network.gateway = mConfig.staticGateway;
    network.dns1 = mConfig.staticDns;
    QLOGI("data: static %s/%d gw=%s", network.ipv4.c_str(), network.prefixLength,
          network.gateway.c_str());
    return network;
}

std::string DataConnection::routeGateway(const std::string& ifname) {
    std::ifstream route("/proc/net/route");
    std::string line;
    std::getline(route, line);  // header
    while (std::getline(route, line)) {
        std::istringstream in(line);
        std::string iface, destination, gateway;
        if (!(in >> iface >> destination >> gateway)) continue;
        if (iface != ifname || destination != "00000000") continue;
        unsigned int value = 0;
        if (sscanf(gateway.c_str(), "%x", &value) != 1) continue;
        // /proc/net/route prints the address in host (little-endian) order.
        struct in_addr addr {};
        addr.s_addr = value;
        return ipv4ToString(addr.s_addr);
    }
    return {};
}

void DataConnection::deactivate() {
    if (mIfname.empty()) return;
    if (ifc_init() == 0) {
        ifc_remove_default_route(mIfname.c_str());
        ifc_down(mIfname.c_str());
        ifc_close();
    }
    QLOGI("data: interface %s down", mIfname.c_str());
    mIfname.clear();
}

}  // namespace quectel
}  // namespace modem
}  // namespace quectel

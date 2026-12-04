/*
 * Copyright (C) 2026 Valentin Liu
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 */

#pragma once

#include <optional>
#include <string>

#include "common/Config.h"
#include "modem/ModemTypes.h"

namespace quectel {
namespace modem {
namespace quectel {

struct HostNetwork {
    std::string ifname;
    std::string ipv4;
    int prefixLength = 24;
    std::string gateway;
    std::string dns1;
    std::string dns2;
};

// Owns the host side of an ECM/RNDIS data connection.  The modem side
// (AT+QICSGP / AT+QNETDEVCTL or ATD*99#) is driven by QuectelBackend; this
// class only brings the network interface up and discovers its IPv4
// parameters.
class DataConnection {
  public:
    explicit DataConnection(const Config& config);
    ~DataConnection();

    std::optional<HostNetwork> activate();
    void deactivate();

    bool isPpp() const { return mConfig.dataMode == "ppp"; }

  private:
    std::string detectInterface();
    std::optional<HostNetwork> runDhcp(const std::string& ifname);
    std::optional<HostNetwork> existingConfig(const std::string& ifname);
    std::optional<HostNetwork> staticConfig(const std::string& ifname);
    std::string routeGateway(const std::string& ifname);

    Config mConfig;
    std::string mIfname;
};

}  // namespace quectel
}  // namespace modem
}  // namespace quectel

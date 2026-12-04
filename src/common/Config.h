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

#include <string>

namespace quectel {

struct Config {
    std::string backend = "quectel";
    // Serial port carrying AT commands.  On EC2x/EG2x/EM05 the interface
    // layout is documented in the USB descriptor note: interface 2 is the AT
    // port, interface 3 is the modem port (AT + PPP).
    std::string atPort = "/dev/ttyUSB2";
    int atBaud = 115200;

    // "ecm" (default) or "ppp".  ECM uses the module's USB network interface
    // (interface 4) and an internal DHCP server; PPP uses ATD*99# on the
    // modem port and requires an external pppd.
    std::string dataMode = "ecm";
    std::string dataInterface;  // empty: autodetect
    bool provisionUsbnet = false;  // one-time AT+QCFG="usbnet",1 + reset
    // 0 = off, 1 = USIM_PRESENCE active low, 2 = active high.  Enable only
    // when the board wires USIM_PRESENCE to the SIM connector.
    int simHotplug = 2;
    int dataCid = 1;
    bool dataDhcp = true;
    std::string staticIp = "192.168.225.2/24";
    std::string staticGateway = "192.168.225.1";
    std::string staticDns = "192.168.225.1";

    // Number of physical SIM slots exposed by the module.  EC20-CN has one.
    int simSlotCount = 1;

    // Wait this long for a module that is still enumerating on USB.
    int openRetryMs = 2000;
};

// Reads /vendor/etc/radio-ril-quectel.conf, then falls back to
// vendor.radio.quectel.* properties, then to built-in defaults.
Config loadConfig();

}  // namespace quectel

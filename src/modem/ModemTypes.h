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

#include <climits>
#include <cstdint>
#include <string>
#include <vector>

namespace quectel {
namespace modem {

// Vendor-neutral model types.  HAL code never sees AT syntax; adding another
// module family means implementing ModemBackend, not touching the HAL.

enum class Rat {
    UNKNOWN = 0,
    GSM,
    GPRS,
    EDGE,
    UMTS,
    HSDPA,
    HSUPA,
    HSPA,
    LTE,
    NR,
};

enum class SimCardState { ABSENT = 0, PRESENT = 1, ERROR = 2, RESTRICTED = 3 };
enum class SimAppType { UNKNOWN = 0, SIM = 1, USIM = 2, RUIM = 3, CSIM = 4, ISIM = 5 };
enum class SimAppState {
    UNKNOWN = 0,
    DETECTED = 1,
    PIN = 2,
    PUK = 3,
    SUBSCRIPTION_PERSO = 4,
    READY = 5,
};

struct SimApp {
    SimAppType type = SimAppType::UNKNOWN;
    SimAppState state = SimAppState::UNKNOWN;
    std::string aid;
    std::string label;
};

struct SimStatus {
    SimCardState cardState = SimCardState::ABSENT;
    bool ready = false;
    int pinState = 0;  // 0 unknown, 1 required, 2 disabled
    std::string iccid;
    std::string imsi;
    std::string atr;
    std::string eid;
    std::vector<SimApp> apps;
    // Raw AT+QSIMCFG="slot_status" values: 0 unknown, 1 absent, 2 present.
    std::vector<int> slotCardStatus;
    std::vector<bool> slotActive;
};

struct IccIoRequest {
    int command = 0;
    int fileId = 0;
    int p1 = 0;
    int p2 = 0;
    int p3 = 0;
    std::string path;
    std::string data;
    std::string pin2;
    std::string aid;
};

struct IccIoResult {
    int sw1 = 0;
    int sw2 = 0;
    std::string response;
};

struct Registration {
    enum class State { NOT_REGISTERED, HOME, SEARCHING, DENIED, UNKNOWN, ROAMING };
    State state = State::UNKNOWN;
    Rat rat = Rat::UNKNOWN;
    std::string lac;
    std::string cid;
    std::string plmn;
    int rejectCause = 0;
};

struct SignalStrength {
    Rat rat = Rat::UNKNOWN;
    int rssi = 99;   // 0..31, 99 unknown
    int ber = 99;    // 0..7, 99 unknown
    int level = 0;   // 0..4, used by the framework for bars
    int rsrp = INT_MAX;  // positive dBm value (i.e. -rsrp), INT_MAX unknown
    int rsrq = INT_MAX;
    int sinr = INT_MAX;
};

struct Operator {
    std::string numeric;
    std::string longName;
    std::string shortName;
};

struct Cell {
    Rat rat = Rat::UNKNOWN;
    std::string mcc;
    std::string mnc;
    int lac = -1;
    int cid = -1;
    int pci = -1;
    int tac = -1;
    int arfcn = -1;
    int psc = -1;
    int cpid = -1;
    int rsrp = INT_MAX;
    int rsrq = INT_MAX;
    int rssi = INT_MAX;
    int sinr = INT_MAX;
    Operator op;
    bool registered = false;
};

struct Call {
    enum class State { ACTIVE = 0, HOLDING = 1, DIALING = 2, ALERTING = 3, INCOMING = 4, WAITING = 5 };
    int index = 0;
    State state = State::ACTIVE;
    bool mpty = false;
    bool mt = false;
    bool voice = true;
    int toa = 129;
    std::string number;
    std::string name;
};

struct DataProfile {
    int cid = 1;
    std::string apn;
    std::string user;
    std::string password;
    int protocol = 1;   // 1 IP, 2 IPV6, 3 IPV4V6
    int authType = 0;   // 0 none, 1 PAP, 2 CHAP, 3 PAP/CHAP
};

struct DataCall {
    int cid = 0;
    bool active = false;
    std::string ifname;
    std::string ipv4;
    int prefixLength = 24;
    std::string gateway;
    std::string dns1;
    std::string dns2;
    std::string type = "IP";
    int mtu = 1500;
};

struct SmsResult {
    int messageRef = -1;
    std::string ackPdu;
    int errorCode = -1;
};

struct NetworkScanResult {
    bool complete = false;
    std::vector<Operator> operators;
};

struct UssdMessage {
    enum class Mode { NOTIFY = 0, REQUEST = 1, NW_RELEASE = 2, LOCAL_CLIENT = 3, NOT_SUPPORTED = 4, NW_TIMEOUT = 5 };
    Mode mode = Mode::NOTIFY;
    std::string text;
};

inline const char* ratName(Rat rat) {
    switch (rat) {
        case Rat::GSM: return "GSM";
        case Rat::GPRS: return "GPRS";
        case Rat::EDGE: return "EDGE";
        case Rat::UMTS: return "UMTS";
        case Rat::HSDPA: return "HSDPA";
        case Rat::HSUPA: return "HSUPA";
        case Rat::HSPA: return "HSPA";
        case Rat::LTE: return "LTE";
        case Rat::NR: return "NR";
        default: return "UNKNOWN";
    }
}

}  // namespace modem
}  // namespace quectel

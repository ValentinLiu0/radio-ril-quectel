/*
 * Copyright (C) 2026 Valentin Liu
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 */

#include "modem/quectel/QuectelBackend.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <sstream>

#include "common/Log.h"
#include "modem/quectel/AtUtil.h"

namespace quectel {
namespace modem {
namespace quectel {
namespace {

using atutil::afterColon;
using atutil::split;
using atutil::toInt;
using atutil::trim;
using atutil::unquote;

constexpr int kDefaultTimeout = 2000;
constexpr int kNetworkTimeout = 8000;
constexpr int kScanTimeout = 180000;

std::string firstLine(const at::Result& result) {
    for (const auto& line : result.lines) {
        std::string value = trim(line);
        if (!value.empty()) return value;
    }
    return {};
}

std::string findLineWith(const at::Result& result, const std::string& prefix) {
    for (const auto& line : result.lines) {
        if (line.rfind(prefix, 0) == 0) return line;
    }
    return {};
}

Rat ratFromAct(int act) {
    switch (act) {
        case 0:
        case 1: return Rat::GSM;
        case 2: return Rat::UMTS;
        case 3: return Rat::EDGE;
        case 4: return Rat::HSDPA;
        case 5: return Rat::HSUPA;
        case 6: return Rat::HSPA;
        case 7:
        case 9: return Rat::LTE;
        case 11: return Rat::NR;
        default: return Rat::UNKNOWN;
    }
}

int actFromRat(Rat rat) {
    switch (rat) {
        case Rat::GSM: return 0;
        case Rat::UMTS: return 2;
        case Rat::EDGE: return 3;
        case Rat::HSDPA: return 4;
        case Rat::HSUPA: return 5;
        case Rat::HSPA: return 6;
        case Rat::LTE: return 7;
        case Rat::NR: return 11;
        default: return -1;
    }
}

std::string stripQuotes(std::string value) {
    value = trim(value);
    if (!value.empty() && value.front() == '"') value.erase(value.begin());
    if (!value.empty() && value.back() == '"') value.pop_back();
    return value;
}

bool isVoiceClcc(const std::string& line) {
    if (line.rfind("+CLCC:", 0) != 0) return false;
    auto fields = split(afterColon(line));
    // <idx>,<dir>,<stat>,<mode>,<mpty>; mode 0 is voice, 1 data, 2 fax.
    return fields.size() >= 4 && toInt(fields[3]).value_or(-1) == 0;
}


// Android's IccFileHandler parses the legacy TS 51.011 file descriptor (15
// bytes).  +CRSM GET RESPONSE on a USIM returns the TS 102.221 FCP template
// (starts with 0x62), which the framework does not understand.  Convert the
// fields Android needs: total size, EF id, EF type, structure, record size.
std::string fcpToSimDescriptor(const std::string& responseHex) {
    auto fcp = atutil::fromHex(responseHex);
    if (fcp.size() < 4 || fcp[0] != 0x62) return responseHex;

    int fileSize = -1;
    int fileId = -1;
    int structure = 0;
    int recordSize = 0;
    size_t pos = 2;  // skip the 0x62 template tag and its length
    while (pos + 2 <= fcp.size()) {
        const uint8_t tag = fcp[pos++];
        const uint8_t len = fcp[pos++];
        if (pos + len > fcp.size()) break;
        const uint8_t* value = &fcp[pos];
        if (tag == 0x80 && len >= 2) {
            fileSize = (value[0] << 8) | value[1];
        } else if (tag == 0x81 && len >= 2) {
            fileSize = (value[0] << 8) | value[1];
        } else if (tag == 0x82 && len >= 5) {
            // 0x41 transparent, 0x42 linear fixed, 0x43 cyclic.
            structure = value[0] == 0x42 ? 1 : 0;
            recordSize = (value[2] << 8) | value[3];
        } else if (tag == 0x83 && len >= 2) {
            fileId = (value[0] << 8) | value[1];
        }
        pos += len;
    }
    if (fileSize < 0 || fileId < 0) return responseHex;

    std::vector<uint8_t> descriptor(15, 0);
    descriptor[2] = (fileSize >> 8) & 0xFF;
    descriptor[3] = fileSize & 0xFF;
    descriptor[4] = (fileId >> 8) & 0xFF;
    descriptor[5] = fileId & 0xFF;
    descriptor[6] = 4;  // TYPE_EF
    descriptor[13] = static_cast<uint8_t>(structure);
    descriptor[14] = static_cast<uint8_t>(recordSize & 0xFF);
    return atutil::toHex(descriptor);
}

int signalLevel(int rsrp) {
    if (rsrp == INT_MAX) return 0;
    if (rsrp >= 85) return 4;
    if (rsrp >= 95) return 3;
    if (rsrp >= 105) return 2;
    if (rsrp >= 115) return 1;
    return 0;
}

}  // namespace

QuectelBackend::QuectelBackend(Config config) : mConfig(std::move(config)) {
    mAt.setUrcHandler([this](const std::string& line) { handleUrc(line); });
}

QuectelBackend::~QuectelBackend() { stop(); }

bool QuectelBackend::start() {
    if (mInitThread.joinable()) return true;
    mStop.store(false);
    mData = std::make_unique<DataConnection>(mConfig);
    mInitThread = std::thread(&QuectelBackend::initLoop, this);
    return true;
}

void QuectelBackend::stop() {
    mStop.store(true);
    mReady.store(false);
    mAt.close();
    if (mInitThread.joinable()) mInitThread.join();
    mData.reset();
}

at::Result QuectelBackend::exec(const std::string& cmd, int timeoutMs,
                                const std::vector<std::string>& expected) {
    return mAt.command(cmd, timeoutMs, expected);
}

bool QuectelBackend::execOk(const std::string& cmd, int timeoutMs) {
    return mAt.command(cmd, timeoutMs).ok;
}

bool QuectelBackend::openChannel() {
    std::vector<std::string> candidates;
    auto add = [&candidates](const std::string& port) {
        if (port.empty()) return;
        if (std::find(candidates.begin(), candidates.end(), port) == candidates.end()) {
            candidates.push_back(port);
        }
    };
    add(mConfig.atPort);
    add("/dev/ttyUSB2");
    add("/dev/ttyUSB3");
    for (int i = 0; i < 8; ++i) add("/dev/ttyUSB" + std::to_string(i));

    for (const auto& port : candidates) {
        if (!mAt.open(port, mConfig.atBaud)) continue;
        auto result = mAt.command("AT", 2000);
        if (result.ok) {
            QLOGI("Quectel AT port: %s", port.c_str());
            return true;
        }
        QLOGW("no AT response on %s", port.c_str());
        mAt.close();
    }
    return false;
}

bool QuectelBackend::initialize() {
    if (!execOk("AT", 3000)) return false;
    exec("ATE0", 1000);
    exec("AT+CMEE=1", 1000);

    auto fw = mAt.command("AT+CGMR", 3000);
    if (fw.ok) {
        mFirmwareVersion = firstLine(fw);
        QLOGI("module firmware: %s", mFirmwareVersion.c_str());
    }

    if (execOk("AT+CFUN=1", 15000)) mRadioOn.store(true);

    // If the module was already powered on when the SIM was inserted, some
    // EC2x firmwares do not re-initialize the card until the modem is
    // power-cycled.  Only cycle when CPIN is not READY, so a live call is
    // never disturbed.
    auto cpin = mAt.command("AT+CPIN?", 3000, {"+CPIN:"});
    std::string cpinValue =
            unquote(afterColon(findLineWith(cpin, "+CPIN:")));
    const bool pinRequired = cpinValue.find("SIM PIN") != std::string::npos ||
                             cpinValue.find("SIM PUK") != std::string::npos;
    if (!pinRequired && (!cpin.ok || cpinValue != "READY")) {
        QLOGI("SIM not ready at init (CPIN=%s); power-cycling the modem",
              cpinValue.empty() ? cpin.errorText.c_str() : cpinValue.c_str());
        mAt.command("AT+CFUN=0", 10000);
        std::this_thread::sleep_for(std::chrono::seconds(2));
        if (mAt.command("AT+CFUN=1", 15000).ok) mRadioOn.store(true);
        for (int i = 0; i < 10; ++i) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            auto retry = mAt.command("AT+CPIN?", 3000, {"+CPIN:"});
            if (retry.ok &&
                unquote(afterColon(findLineWith(retry, "+CPIN:"))) == "READY") {
                break;
            }
        }
    }

    // URC configuration.  Registration URCs carry location/CID/AcT.
    exec("AT+CREG=2", 2000);
    exec("AT+CGREG=2", 2000);
    exec("AT+CEREG=2", 2000);
    // Report ESM/EMM/CP/GMM/MM/SM rejection causes.  Without this the
    // framework only sees "denied" and cannot display the network reason.
    exec("AT+QCFG=\"urc_cause_support\",63", 2000);

    // R09A03+ can route SMS URCs to UART2 only.  This HAL uses the USB AT
    // port, so keep the default output port; otherwise +CMT/+CDS disappear.
    auto smsUrc = mAt.command("AT+QCFG=\"urcport/sms\"", 2000, {"+QCFG:"});
    if (smsUrc.ok) {
        auto fields = split(afterColon(findLineWith(smsUrc, "+QCFG:")));
        if (fields.size() >= 2 && toInt(fields[1]).value_or(0) == 1) {
            QLOGI("SMS URC routed to UART2; restoring the default USB AT port");
            mAt.command("AT+QCFG=\"urcport/sms\",0", 2000);
        }
    }

    // SMS: PDU mode, direct delivery so the PDU is available immediately.
    exec("AT+CMGF=0", 2000);
    exec("AT+CSMS=0", 2000);
    // <mt>=1 stores +CMTI; <ds>=1 delivers +CDS directly.  <ds>=2 would
    // produce +CDSI (memory index), which this HAL does not consume.
    if (!execOk("AT+CNMI=2,1,0,1,0", 2000)) {
        exec("AT+CNMI=2,1,0,2,0", 2000);
    }
    // Keep SMS storage on the SIM so +CMTI indexes and AT+CMGW agree.
    exec("AT+CPMS=\"SM\",\"SM\",\"SM\"", 2000);
    exec("AT+CLIP=1", 2000);
    exec("AT+CRC=0", 1000);
    // Data-call change URCs (+CGEV).
    exec("AT+CGEREP=1,0", 2000);

    if (mConfig.simHotplug == 1 || mConfig.simHotplug == 2) {
        const int level = mConfig.simHotplug == 1 ? 0 : 1;
        exec("AT+QSIMDET=1," + std::to_string(level), 2000);
        exec("AT+QSIMSTAT=1", 2000);
        QLOGI("SIM hot-plug enabled (level=%d)", level);
    }

    auto usbnet = mAt.command("AT+QCFG=\"usbnet\"", 2000, {"+QCFG:"});
    if (usbnet.ok) {
        std::string line = findLineWith(usbnet, "+QCFG:");
        QLOGI("usbnet mode: %s", line.c_str());
        auto fields = split(afterColon(line));
        if (fields.size() >= 2) {
            auto mode = toInt(fields[1]);
            if (mode && *mode != 1 && *mode != 3) {
                if (mConfig.provisionUsbnet && !mUsbnetProvisionAttempted) {
                    mUsbnetProvisionAttempted = true;
                    QLOGI("provisioning USB net mode 1 (ECM) and resetting the module");
                    if (mAt.command("AT+QCFG=\"usbnet\",1", 5000).ok) {
                        mAt.command("AT+CFUN=1,1", 5000);
                        return false;
                    }
                    QLOGW("AT+QCFG=\"usbnet\",1 failed; leaving the module unchanged");
                }
                QLOGW("USB net mode %d is neither ECM(1) nor RNDIS(3); data may not work. "
                      "Set AT+QCFG=\"usbnet\",1 and reboot the module.",
                      *mode);
            }
        }
    }

    auto ims = mAt.command("AT+QCFG=\"ims\"", 2000, {"+QCFG:"});
    if (ims.ok) QLOGI("IMS config: %s", findLineWith(ims, "+QCFG:").c_str());

    auto cfun = mAt.command("AT+CFUN?", 2000, {"+CFUN:"});
    if (cfun.ok) {
        std::string line = findLineWith(cfun, "+CFUN:");
        auto fields = split(afterColon(line));
        if (!fields.empty()) {
            auto value = toInt(fields[0]);
            if (value) mRadioOn.store(*value != 0);
        }
    }

    return true;
}

void QuectelBackend::initLoop() {
    QLOGI("Quectel backend starting");
    while (!mStop.load()) {
        if (!mAt.isOpen()) {
            mAt.close();
            if (!openChannel()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(mConfig.openRetryMs));
                continue;
            }
        }

        if (!initialize()) {
            QLOGW("modem initialization failed; retrying");
            mAt.close();
            std::this_thread::sleep_for(std::chrono::milliseconds(mConfig.openRetryMs));
            continue;
        }

        mReady.store(true);
        if (mRadioOn.load()) {
            if (mEvents) mEvents->onRadioStateChanged(true);
        }
        if (mEvents) {
            mEvents->onSimStatusChanged();
            mEvents->onRegistrationChanged(false);
            mEvents->onRegistrationChanged(true);
        }

        // Some EC2x firmwares do not emit call-state or SIM hot-plug URCs
        // for every transition, so poll the two cheap, idempotent queries.
        auto lastSimPoll = std::chrono::steady_clock::now();
        auto lastCallPoll = std::chrono::steady_clock::now();
        auto lastSignalPoll = std::chrono::steady_clock::now();
        while (!mStop.load() && mAt.isOpen()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            const auto now = std::chrono::steady_clock::now();

            if (now - lastSignalPoll >= std::chrono::seconds(5)) {
                lastSignalPoll = now;
                auto signal = getSignalStrength();
                if (signal) {
                    const bool changed =
                            !mHasLastSignal || signal->rat != mLastSignal.rat ||
                            signal->rssi != mLastSignal.rssi ||
                            signal->ber != mLastSignal.ber ||
                            signal->rsrp != mLastSignal.rsrp ||
                            signal->rsrq != mLastSignal.rsrq ||
                            signal->sinr != mLastSignal.sinr;
                    if (changed) {
                        QLOGD("signal: rat=%s rssi=%d rsrp=%d rsrq=%d sinr=%d",
                              ratName(signal->rat), signal->rssi, signal->rsrp,
                              signal->rsrq, signal->sinr);
                        mLastSignal = *signal;
                        mHasLastSignal = true;
                        if (mEvents) mEvents->onSignalStrengthChanged(*signal);
                    }
                }
            }

            if (now - lastCallPoll >= std::chrono::seconds(2)) {
                lastCallPoll = now;
                auto clcc = mAt.command("AT+CLCC", 5000, {"+CLCC:"});
                if (clcc.ok) {
                    std::string signature;
                    for (const auto& line : clcc.lines) {
                        if (isVoiceClcc(line)) signature += line + "\n";
                    }
                    if (signature != mLastCallSignature) {
                        mLastCallSignature = std::move(signature);
                        if (mEvents) mEvents->onCallStateChanged();
                    }
                }
            }

            if (now - lastSimPoll < std::chrono::seconds(5)) continue;
            lastSimPoll = now;

            auto pin = mAt.command("AT+CPIN?", 3000, {"+CPIN:"});
            if (!pin.ok && pin.error != 10 && pin.error != 13) continue;
            bool present = false;
            bool ready = false;
            if (pin.ok) {
                std::string value = unquote(afterColon(findLineWith(pin, "+CPIN:")));
                std::transform(value.begin(), value.end(), value.begin(),
                               [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
                present = value != "NOT INSERTED";
                ready = value == "READY";
            }
            if (present != mLastSimPresent || ready != mLastSimReady) {
                mLastSimPresent = present;
                mLastSimReady = ready;
                if (mEvents) mEvents->onSimStatusChanged();
            }
        }

        const bool wasReady = mReady.exchange(false);
        if (wasReady && mEvents) mEvents->onRadioStateChanged(false);
        {
            std::lock_guard<std::mutex> lock(mStateMutex);
            mDataCalls.clear();
        }
        mLastCallSignature.clear();
        mLastSimPresent = false;
        mLastSimReady = false;
        mHasLastSignal = false;
        mAt.close();
        if (!mStop.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(mConfig.openRetryMs));
        }
    }
    QLOGI("Quectel backend stopped");
}

std::string QuectelBackend::quote(const std::string& value) const {
    std::string escaped;
    escaped.reserve(value.size() + 2);
    escaped.push_back('"');
    for (char c : value) escaped.push_back(c == '"' ? '\'' : c);
    escaped.push_back('"');
    return escaped;
}

// ---------------------------------------------------------------------------
// Modem
// ---------------------------------------------------------------------------

std::optional<std::string> QuectelBackend::getBasebandVersion() {
    auto result = exec("AT+CGMR", 3000);
    if (!result.ok) return std::nullopt;
    std::string version = firstLine(result);
    return version.empty() ? std::nullopt : std::make_optional(version);
}

std::optional<std::string> QuectelBackend::getImei() {
    auto result = exec("AT+CGSN", 3000);
    if (!result.ok) return std::nullopt;
    for (const auto& line : result.lines) {
        std::string value = trim(line);
        if (value.size() >= 14 && value.find_first_not_of("0123456789") == std::string::npos) {
            return value;
        }
    }
    std::string value = trim(firstLine(result));
    return value.empty() ? std::nullopt : std::make_optional(value);
}

std::optional<std::string> QuectelBackend::getImeisv() {
    auto imei = getImei();
    if (!imei) return std::nullopt;
    return *imei + "00";
}

bool QuectelBackend::setRadioPower(bool on) {
    bool ok = execOk(on ? "AT+CFUN=1" : "AT+CFUN=0", 15000);
    if (ok) {
        mRadioOn.store(on);
        if (mEvents) mEvents->onRadioStateChanged(on);
    }
    return ok;
}

bool QuectelBackend::isRadioOn() { return mRadioOn.load(); }

bool QuectelBackend::requestShutdown() { return mAt.command("AT+QPOWD=1", 5000).ok; }

// ---------------------------------------------------------------------------
// SIM
// ---------------------------------------------------------------------------

SimStatus QuectelBackend::querySimStatus() {
    SimStatus status;

    auto slots = mAt.command("AT+QSIMCFG=\"slot_status\",1", 2000, {"+QSIMCFG:"});
    if (slots.ok) {
        std::string line = findLineWith(slots, "+QSIMCFG:");
        auto fields = split(afterColon(line));
        // "slot_status",<s1_state>,<s1_card>,<s2_state>,<s2_card>
        if (fields.size() >= 5) {
            for (size_t i = 1; i + 1 < fields.size(); i += 2) {
                auto state = toInt(fields[i]);
                auto card = toInt(fields[i + 1]);
                status.slotActive.push_back(state && *state == 1);
                status.slotCardStatus.push_back(card.value_or(0));
            }
        }
    }

    auto pin = mAt.command("AT+CPIN?", 3000, {"+CPIN:"});
    if (pin.ok) {
        std::string value = unquote(afterColon(findLineWith(pin, "+CPIN:")));
        std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        if (value == "READY") {
            status.cardState = SimCardState::PRESENT;
            status.ready = true;
            status.pinState = 2;
        } else if (value.find("SIM PIN") != std::string::npos ||
                   value.find("SIM PUK") != std::string::npos) {
            status.cardState = SimCardState::RESTRICTED;
            status.ready = false;
            status.pinState = 1;
        } else if (value == "NOT INSERTED" || value == "NOT READY") {
            status.cardState = SimCardState::ABSENT;
        }
    } else if (pin.error == 10 || pin.error == 13) {
        status.cardState = SimCardState::ABSENT;
    }

    if (status.cardState == SimCardState::ABSENT && !status.slotCardStatus.empty() &&
        status.slotCardStatus[0] == 2) {
        // The slot reports a card even though CPIN is not READY yet.
        status.cardState = SimCardState::PRESENT;
    }

    if (status.cardState != SimCardState::PRESENT) {
        return status;
    }

    auto iccid = mAt.command("AT+QCCID", 2000, {"+QCCID:"});
    if (!iccid.ok) iccid = mAt.command("AT+CCID", 2000, {"+CCID:"});
    if (iccid.ok) {
        status.iccid = unquote(afterColon(iccid.lines.empty() ? "" : iccid.lines.front()));
        if (status.iccid.empty()) status.iccid = trim(firstLine(iccid));
    }

    auto imsi = mAt.command("AT+CIMI", 2000);
    if (imsi.ok) status.imsi = trim(firstLine(imsi));

    auto atr = mAt.command("AT+QSIMCFG=\"atr\"", 2000, {"+QSIMCFG:"});
    if (atr.ok) {
        auto fields = split(afterColon(findLineWith(atr, "+QSIMCFG:")));
        if (fields.size() >= 2) status.atr = stripQuotes(fields[1]);
    }

    SimApp app;
    auto appType = mAt.command("AT+QSIMCFG=\"app_type\"", 2000, {"+QSIMCFG:"});
    if (appType.ok) {
        auto fields = split(afterColon(findLineWith(appType, "+QSIMCFG:")));
        if (fields.size() >= 2) {
            auto type = toInt(fields[1]);
            switch (type.value_or(0)) {
                case 1: app.type = SimAppType::SIM; break;
                case 2: app.type = SimAppType::RUIM; break;
                case 3: app.type = SimAppType::USIM; break;
                case 4: app.type = SimAppType::CSIM; break;
                default: app.type = SimAppType::UNKNOWN; break;
            }
        }
    }
    if (app.type == SimAppType::UNKNOWN) app.type = SimAppType::USIM;
    app.state = status.ready ? SimAppState::READY
                             : (status.pinState == 1 ? SimAppState::PIN : SimAppState::DETECTED);
    status.apps.push_back(app);
    return status;
}

SimStatus QuectelBackend::getSimStatus() {
    SimStatus status = querySimStatus();
    return status;
}

std::optional<std::string> QuectelBackend::getImsi() {
    auto result = mAt.command("AT+CIMI", 3000);
    if (!result.ok) return std::nullopt;
    std::string imsi = trim(firstLine(result));
    if (imsi.empty()) return std::nullopt;
    return imsi;
}

bool QuectelBackend::supplyPin(const std::string& pin) {
    return mAt.command("AT+CPIN=" + quote(pin), 10000).ok;
}

bool QuectelBackend::supplyPuk(const std::string& puk, const std::string& newPin) {
    return mAt.command("AT+CPIN=" + quote(puk) + "," + quote(newPin), 20000).ok;
}

bool QuectelBackend::changePin(const std::string& oldPin, const std::string& newPin) {
    return mAt.command("AT+CPWD=\"SC\"," + quote(oldPin) + "," + quote(newPin), 10000).ok;
}

std::optional<IccIoResult> QuectelBackend::iccIo(const IccIoRequest& request) {
    // Android asks for 15 bytes of GET RESPONSE, but a USIM FCP is longer
    // (file size / descriptor tags can follow).  Read the whole template.
    const int p3 = request.command == 0xC0 ? 255 : request.p3;
    std::string cmd = "AT+CRSM=" + std::to_string(request.command) + "," +
                      std::to_string(request.fileId) + "," + std::to_string(request.p1) + "," +
                      std::to_string(request.p2) + "," + std::to_string(p3);
    if (!request.data.empty() || !request.path.empty()) {
        cmd += "," + quote(request.data);
    }
    if (!request.path.empty()) cmd += "," + quote(request.path);

    auto result = mAt.command(cmd, 8000, {"+CRSM:"});
    if (!result.ok) return std::nullopt;
    auto fields = split(afterColon(findLineWith(result, "+CRSM:")));
    if (fields.size() < 2) return std::nullopt;
    IccIoResult out;
    out.sw1 = toInt(fields[0]).value_or(0);
    out.sw2 = toInt(fields[1]).value_or(0);
    if (fields.size() >= 3) out.response = stripQuotes(fields[2]);
    if (request.command == 0xC0) {
        out.response = fcpToSimDescriptor(out.response);
        // Legacy SIM cards return the 15-byte descriptor directly; keep the
        // framework's expected length if a longer read was requested.
        if (!out.response.empty() && out.response.rfind("62", 0) != 0 &&
            out.response.size() > 30) {
            out.response.resize(30);
        }
    }
    return out;
}

std::optional<int> QuectelBackend::openLogicalChannel(const std::string& aid, int /*p2*/) {
    auto result = mAt.command("AT+CCHO=" + quote(aid), 5000, {"+CCHO:"});
    if (!result.ok) return std::nullopt;
    auto value = toInt(afterColon(findLineWith(result, "+CCHO:")));
    return value;
}

bool QuectelBackend::closeLogicalChannel(int channel) {
    return mAt.command("AT+CCHC=" + std::to_string(channel), 5000).ok;
}

std::optional<IccIoResult> QuectelBackend::transmitApdu(int channel,
                                                        const std::string& hexApdu) {
    std::string apdu = atutil::removeSpaces(hexApdu);
    const bool basic = channel <= 0;
    std::string cmd = basic ? "AT+CSIM=" + std::to_string(apdu.size() / 2) + "," + quote(apdu)
                            : "AT+CGLA=" + std::to_string(channel) + "," +
                                      std::to_string(apdu.size() / 2) + "," + quote(apdu);
    auto result = mAt.command(cmd, 10000, {basic ? "+CSIM:" : "+CGLA:"});
    if (!result.ok) return std::nullopt;
    auto fields = split(afterColon(findLineWith(result, basic ? "+CSIM:" : "+CGLA:")));
    if (fields.size() < 2) return std::nullopt;
    std::string response = stripQuotes(fields[1]);
    IccIoResult out;
    if (response.size() >= 4) {
        out.sw1 = toInt(response.substr(response.size() - 4, 2), 16).value_or(0);
        out.sw2 = toInt(response.substr(response.size() - 2, 2), 16).value_or(0);
        out.response = response.substr(0, response.size() - 4);
    } else {
        out.response = response;
    }
    return out;
}

std::optional<int> QuectelBackend::getFacilityLock(const std::string& facility,
                                                   const std::string& password,
                                                   int serviceClass) {
    std::string cmd = "AT+CLCK=" + quote(facility) + ",2," + quote(password) + "," +
                      std::to_string(serviceClass);
    auto result = mAt.command(cmd, 5000, {"+CLCK:"});
    if (!result.ok) return std::nullopt;
    auto fields = split(afterColon(findLineWith(result, "+CLCK:")));
    if (fields.empty()) return std::nullopt;
    return toInt(fields[0]);
}

bool QuectelBackend::setFacilityLock(const std::string& facility, bool lock,
                                     const std::string& password, int serviceClass) {
    std::string cmd = "AT+CLCK=" + quote(facility) + "," + (lock ? "1" : "0") + "," +
                      quote(password) + "," + std::to_string(serviceClass);
    return mAt.command(cmd, 8000).ok;
}

bool QuectelBackend::areUiccApplicationsEnabled() {
    auto result = mAt.command("AT+QSIMCFG=\"disable_physim\"", 2000, {"+QSIMCFG:"});
    if (!result.ok) return true;
    auto fields = split(afterColon(findLineWith(result, "+QSIMCFG:")));
    if (fields.size() < 2) return true;
    auto disabled = toInt(fields[1]);
    return !(disabled.value_or(0) == 1);
}

bool QuectelBackend::enableUiccApplications(bool enable) {
    // Some EC20 firmware does not implement QSIMCFG.  Do not fail the
    // framework request in that case; the physical slot is still usable.
    mAt.command("AT+QSIMCFG=\"disable_physim\"," + std::string(enable ? "0" : "1"), 5000);
    return true;
}

bool QuectelBackend::setSimCardPower(bool on) {
    return setRadioPower(on);
}

std::optional<IccIoResult> QuectelBackend::simAuthentication(
        int authContext, const std::string& authData, const std::string& /*aid*/) {
    std::string data = atutil::removeSpaces(authData);
    int length = static_cast<int>(data.size() / 2);
    char lenHex[8];
    snprintf(lenHex, sizeof(lenHex), "%02X", length & 0xFF);
    char p1Hex[8];
    snprintf(p1Hex, sizeof(p1Hex), "%02X", authContext & 0xFF);
    std::string apdu = std::string("008800") + p1Hex + lenHex + data;
    std::string cmd = "AT+CSIM=" + std::to_string(apdu.size() / 2) + "," + quote(apdu);
    auto result = mAt.command(cmd, 10000, {"+CSIM:"});
    if (!result.ok) return std::nullopt;
    auto fields = split(afterColon(findLineWith(result, "+CSIM:")));
    if (fields.size() < 2) return std::nullopt;
    std::string response = stripQuotes(fields[1]);
    IccIoResult out;
    if (response.size() >= 4) {
        out.sw1 = toInt(response.substr(response.size() - 4, 2), 16).value_or(0);
        out.sw2 = toInt(response.substr(response.size() - 2, 2), 16).value_or(0);
        auto bytes = atutil::fromHex(response.substr(0, response.size() - 4));
        out.response = atutil::base64(bytes);
    } else {
        out.response = response;
    }
    return out;
}

std::optional<std::pair<int, int>> QuectelBackend::getSimPhonebookCapacity() {
    exec("AT+CPBS=\"SM\"", 2000);
    auto result = mAt.command("AT+CPBS?", 2000, {"+CPBS:"});
    if (!result.ok) return std::nullopt;
    auto fields = split(afterColon(findLineWith(result, "+CPBS:")));
    if (fields.size() < 3) return std::nullopt;
    const int used = toInt(fields[1]).value_or(0);
    const int total = toInt(fields[2]).value_or(0);
    return std::make_pair(total, used);
}

bool QuectelBackend::readSimPhonebook(std::vector<std::vector<std::string>>* records) {
    if (!records) return false;
    records->clear();
    auto capacity = getSimPhonebookCapacity();
    int maxIndex = capacity ? capacity->first : 200;
    if (maxIndex <= 0) return true;
    if (maxIndex > 500) maxIndex = 500;
    auto result = mAt.command("AT+CPBR=1," + std::to_string(maxIndex), 15000, {"+CPBR:"});
    if (!result.ok) return false;
    for (const auto& line : result.lines) {
        if (line.rfind("+CPBR:", 0) != 0) continue;
        auto fields = split(afterColon(line));
        if (fields.size() < 2) continue;
        std::vector<std::string> record;
        record.push_back(trim(fields[0]));
        record.push_back(stripQuotes(fields[1]));
        record.push_back(fields.size() >= 4 ? stripQuotes(fields[3]) : std::string());
        records->push_back(std::move(record));
    }
    return true;
}

bool QuectelBackend::updateSimPhonebookRecord(int recordId, const std::string& name,
                                               const std::string& number,
                                               int* updatedRecordId) {
    if (!updatedRecordId || recordId < 0) return false;
    exec("AT+CPBS=\"SM\"", 2000);

    std::string cmd;
    if (name.empty() && number.empty()) {
        if (recordId == 0) return false;
        cmd = "AT+CPBW=" + std::to_string(recordId);
    } else {
        cmd = "AT+CPBW=";
        if (recordId > 0) cmd += std::to_string(recordId);
        const int toa = (!number.empty() && number.front() == '+') ? 145 : 129;
        cmd += "," + quote(number) + "," + std::to_string(toa) + "," + quote(name);
    }
    if (!mAt.command(cmd, 15000).ok) return false;
    *updatedRecordId = recordId;
    return true;
}

// ---------------------------------------------------------------------------
// Network
// ---------------------------------------------------------------------------

Registration QuectelBackend::queryRegistration(bool dataDomain) {
    Registration reg;
    at::Result result;
    std::string prefix;
    if (dataDomain) {
        result = mAt.command("AT+CEREG?", kNetworkTimeout, {"+CEREG:"});
        prefix = "+CEREG:";
        if (!result.ok || findLineWith(result, prefix).empty()) {
            result = mAt.command("AT+CGREG?", kNetworkTimeout, {"+CGREG:"});
            prefix = "+CGREG:";
        }
    } else {
        result = mAt.command("AT+CREG?", kNetworkTimeout, {"+CREG:"});
        prefix = "+CREG:";
    }
    std::string line = findLineWith(result, prefix);
    if (line.empty()) return reg;

    auto fields = split(afterColon(line));
    if (fields.size() < 2) return reg;
    int stat = toInt(fields[1]).value_or(4);
    switch (stat) {
        case 1: reg.state = Registration::State::HOME; break;
        case 2: reg.state = Registration::State::SEARCHING; break;
        case 3: reg.state = Registration::State::DENIED; break;
        case 5: reg.state = Registration::State::ROAMING; break;
        case 0: reg.state = Registration::State::NOT_REGISTERED; break;
        default: reg.state = Registration::State::UNKNOWN; break;
    }
    if (fields.size() >= 3) reg.lac = stripQuotes(fields[2]);
    if (fields.size() >= 4) reg.cid = stripQuotes(fields[3]);
    if (fields.size() >= 5) {
        auto act = toInt(fields[4]);
        if (act) reg.rat = ratFromAct(*act);
    } else if (dataDomain && (stat == 1 || stat == 5)) {
        reg.rat = Rat::LTE;
    }
    if (stat == 3) {
        reg.rejectCause = mLastRejectCause.load();
    } else {
        mLastRejectCause.store(0);
    }
    return reg;
}

Registration QuectelBackend::getRegistration(bool dataDomain) {
    return queryRegistration(dataDomain);
}

Rat QuectelBackend::getVoiceRat() {
    Registration reg = queryRegistration(false);
    return reg.rat;
}

std::optional<Operator> QuectelBackend::getOperator() {
    auto result = mAt.command("AT+COPS?", kNetworkTimeout, {"+COPS:"});
    if (!result.ok) return std::nullopt;
    std::string line = findLineWith(result, "+COPS:");
    if (line.empty()) return std::nullopt;
    auto fields = split(afterColon(line));
    if (fields.size() < 3) return std::nullopt;
    Operator op;
    int format = toInt(fields[1]).value_or(0);
    std::string name = stripQuotes(fields[2]);
    if (format == 2) {
        op.numeric = name;
    } else {
        op.longName = name;
        op.shortName = name;
    }

    if (op.numeric.empty()) {
        exec("AT+COPS=3,2", 2000);
        auto numericResult = mAt.command("AT+COPS?", kNetworkTimeout, {"+COPS:"});
        if (numericResult.ok) {
            auto nf = split(afterColon(findLineWith(numericResult, "+COPS:")));
            if (nf.size() >= 3) op.numeric = stripQuotes(nf[2]);
        }
        exec("AT+COPS=3," + std::to_string(format), 2000);
    }
    if (op.longName.empty()) op.longName = op.numeric;
    if (op.shortName.empty()) op.shortName = op.numeric;
    if (op.numeric.empty() && op.longName.empty()) return std::nullopt;
    return op;
}

std::optional<Cell> QuectelBackend::queryServingCell() {
    auto result = mAt.command("AT+QENG=\"servingcell\"", kNetworkTimeout, {"+QENG:"});
    if (!result.ok) return std::nullopt;
    std::string line = findLineWith(result, "+QENG:");
    if (line.empty()) return std::nullopt;
    auto f = split(afterColon(line));
    if (f.size() < 3) return std::nullopt;

    Cell cell;
    std::string rat = stripQuotes(f[2]);
    const std::string state = f.size() >= 2 ? stripQuotes(f[1]) : "";
    cell.registered = !state.empty() && state != "SEARCH" && state != "LIMSRV" &&
                      state != "NO SERVICE";
    if (rat == "LTE") {
        cell.rat = Rat::LTE;
        if (f.size() >= 13) {
            cell.mcc = f[4];
            cell.mnc = f[5];
            cell.cid = toInt(f[6], 16).value_or(-1);
            cell.pci = toInt(f[7]).value_or(-1);
            cell.arfcn = toInt(f[8]).value_or(-1);
            cell.tac = toInt(f[12], 16).value_or(-1);
        }
        if (f.size() >= 16) {
            auto rsrp = toInt(f[13]);
            auto rsrq = toInt(f[14]);
            auto rssi = toInt(f[15]);
            if (rsrp) cell.rsrp = -*rsrp;
            if (rsrq) cell.rsrq = -*rsrq;
            if (rssi) cell.rssi = -*rssi;
        }
        if (f.size() >= 17) cell.sinr = toInt(f[16]).value_or(INT_MAX);
    } else if (rat == "WCDMA") {
        cell.rat = Rat::UMTS;
        // +QENG: "servingcell",<state>,"WCDMA",<mcc>,<mnc>,<lac>,<cid>,
        //        <uarfcn>,<psc>,<rac>,<rscp>,<ecio>,...
        if (f.size() >= 10) {
            cell.mcc = f[4];
            cell.mnc = f[5];
            cell.lac = toInt(f[6], 16).value_or(-1);
            cell.cid = toInt(f[7], 16).value_or(-1);
            cell.arfcn = toInt(f[8]).value_or(-1);
            cell.psc = toInt(f[9]).value_or(-1);
        }
        if (f.size() >= 13) {
            auto rscp = toInt(f[11]);
            auto ecno = toInt(f[12]);
            if (rscp) cell.rsrp = -*rscp;
            if (ecno) cell.rsrq = *ecno;
        }
    } else if (rat == "GSM") {
        cell.rat = Rat::GSM;
        // +QENG: "servingcell",<state>,"GSM",<mcc>,<mnc>,<lac>,<cid>,
        //        <bsic>,<arfcn>,<band>,<rxlev>,...
        if (f.size() >= 10) {
            cell.mcc = f[4];
            cell.mnc = f[5];
            cell.lac = toInt(f[6], 16).value_or(-1);
            cell.cid = toInt(f[7], 16).value_or(-1);
            cell.arfcn = toInt(f[9]).value_or(-1);
        }
        if (f.size() >= 12) {
            cell.rssi = toInt(f[11]).value_or(INT_MAX);
            if (cell.rssi < 0) {
                cell.rssi = std::clamp((cell.rssi + 113) / 2, 0, 31);
            }
        }
    } else {
        return std::nullopt;
    }
    return cell;
}

std::vector<Cell> QuectelBackend::getCells() {
    std::vector<Cell> cells;
    auto serving = queryServingCell();
    if (serving) {
        cells.push_back(*serving);
        return cells;
    }

    Registration reg = queryRegistration(false);
    Cell cell;
    cell.rat = reg.rat;
    cell.lac = reg.lac.empty() ? -1 : toInt(reg.lac, 16).value_or(-1);
    cell.cid = reg.cid.empty() ? -1 : toInt(reg.cid, 16).value_or(-1);
    auto signal = getSignalStrength();
    if (signal) cell.rssi = signal->rssi;
    if (cell.rat != Rat::UNKNOWN) cells.push_back(cell);
    return cells;
}

std::optional<SignalStrength> QuectelBackend::getSignalStrength() {
    SignalStrength signal;
    auto csq = mAt.command("AT+CSQ", 3000, {"+CSQ:"});
    if (csq.ok) {
        auto fields = split(afterColon(findLineWith(csq, "+CSQ:")));
        if (!fields.empty()) signal.rssi = toInt(fields[0]).value_or(99);
        if (fields.size() >= 2) signal.ber = toInt(fields[1]).value_or(99);
    }

    auto serving = queryServingCell();
    if (serving) {
        signal.rat = serving->rat;
        if (serving->rsrp != INT_MAX) signal.rsrp = serving->rsrp;
        if (serving->rsrq != INT_MAX) signal.rsrq = serving->rsrq;
        if (serving->sinr != INT_MAX) signal.sinr = serving->sinr;
        signal.level = signalLevel(signal.rsrp);
    } else {
        int rssi = signal.rssi;
        if (rssi >= 0 && rssi <= 31) {
            signal.level = std::min(4, (rssi * 5) / 32);
        }
    }
    return signal;
}

std::vector<Operator> QuectelBackend::scanOperators(int timeoutMs) {
    auto result = mAt.command("AT+COPS=?", timeoutMs, {"+COPS:"});
    std::vector<Operator> operators;
    if (!result.ok) return operators;
    std::string line = findLineWith(result, "+COPS:");
    size_t pos = 0;
    while ((pos = line.find('(', pos)) != std::string::npos) {
        size_t end = line.find(')', pos);
        if (end == std::string::npos) break;
        auto fields = split(line.substr(pos + 1, end - pos - 1));
        // +COPS=? returns (<stat>,"<long>","<short>","<numeric>"[,<Act>]).
        if (fields.size() >= 4) {
            Operator op;
            op.longName = stripQuotes(fields[1]);
            op.shortName = stripQuotes(fields[2]);
            op.numeric = stripQuotes(fields[3]);
            if (!op.numeric.empty()) operators.push_back(std::move(op));
        }
        pos = end + 1;
    }
    return operators;
}

bool QuectelBackend::setAutomaticNetworkSelection() {
    mManualNetworkSelection = false;
    return mAt.command("AT+COPS=0", 60000).ok;
}

bool QuectelBackend::setNetworkSelection(const std::string& numeric) {
    bool ok = mAt.command("AT+COPS=1,2," + quote(numeric), 60000).ok;
    if (ok) mManualNetworkSelection = true;
    return ok;
}

bool QuectelBackend::isManualNetworkSelection() {
    auto result = mAt.command("AT+COPS?", kNetworkTimeout, {"+COPS:"});
    if (!result.ok) return mManualNetworkSelection;
    auto fields = split(afterColon(findLineWith(result, "+COPS:")));
    if (fields.empty()) return mManualNetworkSelection;
    mManualNetworkSelection = toInt(fields[0]).value_or(0) == 1;
    return mManualNetworkSelection;
}

int QuectelBackend::getPreferredNetworkBitmap() {
    auto result = mAt.command("AT+QCFG=\"nwscanmode\"", 3000, {"+QCFG:"});
    int mode = 0;
    if (result.ok) {
        auto fields = split(afterColon(findLineWith(result, "+QCFG:")));
        if (fields.size() >= 2) mode = toInt(fields[1]).value_or(0);
    }
    const int gsmBits = (1 << 1) | (1 << 2) | (1 << 16);
    const int umtsBits = (1 << 3) | (1 << 9) | (1 << 10) | (1 << 11);
    const int lteBits = 1 << 14;
    switch (mode) {
        case 1: return gsmBits;
        case 2: return umtsBits;
        case 3: return lteBits;
        default: return gsmBits | umtsBits | lteBits;
    }
}

bool QuectelBackend::setPreferredNetworkBitmap(int bitmap) {
    const int gsmBits = (1 << 1) | (1 << 2) | (1 << 16);
    const int umtsBits = (1 << 3) | (1 << 9) | (1 << 10) | (1 << 11);
    const int lteBits = 1 << 14;
    int mode = 0;
    if (bitmap == 0) {
        mode = 0;
    } else if ((bitmap & ~gsmBits) == 0) {
        mode = 1;
    } else if ((bitmap & ~umtsBits) == 0) {
        mode = 2;
    } else if ((bitmap & ~lteBits) == 0) {
        mode = 3;
    }
    return mAt.command("AT+QCFG=\"nwscanmode\"," + std::to_string(mode), 10000).ok;
}

bool QuectelBackend::setSuppServiceNotifications(bool enable) {
    return mAt.command(std::string("AT+CSSN=") + (enable ? "1,1" : "0,0"), 3000).ok;
}

bool QuectelBackend::setBarringPassword(const std::string& facility,
                                        const std::string& oldPassword,
                                        const std::string& newPassword) {
    return mAt.command("AT+CPWD=" + quote(facility) + "," + quote(oldPassword) + "," +
                               quote(newPassword),
                       8000)
            .ok;
}

bool QuectelBackend::supplyNetworkDepersonalization(const std::string& pin) {
    return mAt.command("AT+CLCK=\"PN\",0," + quote(pin), 10000).ok;
}

bool QuectelBackend::setUsageSetting(bool voiceCentric) {
    mUsageVoiceCentric = voiceCentric;
    // Best effort; not all EC2x firmware expose ue_usage_setting.
    mAt.command(std::string("AT+QCFG=\"ue_usage_setting\",") + (voiceCentric ? "1" : "0"),
                3000);
    return true;
}

bool QuectelBackend::getUsageSetting(bool* voiceCentric) {
    if (!voiceCentric) return false;
    *voiceCentric = mUsageVoiceCentric;
    return true;
}

// ---------------------------------------------------------------------------
// Voice
// ---------------------------------------------------------------------------

std::vector<Call> QuectelBackend::getCurrentCalls() {
    std::vector<Call> calls;
    auto result = mAt.command("AT+CLCC", 5000, {"+CLCC:"});
    if (!result.ok) return calls;
    for (const auto& line : result.lines) {
        if (!isVoiceClcc(line)) continue;
        auto f = split(afterColon(line));
        if (f.size() < 5) continue;
        Call call;
        call.index = toInt(f[0]).value_or(0);
        call.mt = toInt(f[1]).value_or(0) == 1;
        switch (toInt(f[2]).value_or(0)) {
            case 0: call.state = Call::State::ACTIVE; break;
            case 1: call.state = Call::State::HOLDING; break;
            case 2: call.state = Call::State::DIALING; break;
            case 3: call.state = Call::State::ALERTING; break;
            case 4: call.state = Call::State::INCOMING; break;
            case 5: call.state = Call::State::WAITING; break;
            default: call.state = Call::State::ACTIVE; break;
        }
        call.voice = true;
        call.mpty = toInt(f[4]).value_or(0) == 1;
        if (f.size() >= 6) call.number = stripQuotes(f[5]);
        if (f.size() >= 7) call.toa = toInt(f[6]).value_or(129);
        calls.push_back(std::move(call));
    }
    return calls;
}

bool QuectelBackend::dial(const std::string& number, int clir) {
    if (clir == 1 || clir == 2) exec("AT+CLIR=" + std::to_string(clir), 2000);
    std::string digits = number;
    if (!digits.empty() && digits.back() != ';') digits += ';';
    auto result = mAt.command("ATD" + digits, 30000);
    if (!result.ok) mLastFailCause = 0xffff;
    return result.ok;
}

bool QuectelBackend::answerCall() { return mAt.command("ATA", 30000).ok; }

bool QuectelBackend::hangupCall(int index) {
    if (index > 0) {
        return mAt.command("AT+CHLD=1" + std::to_string(index), 30000).ok;
    }
    return mAt.command("ATH", 30000).ok;
}

bool QuectelBackend::rejectCall() { return mAt.command("ATH", 30000).ok; }

bool QuectelBackend::sendDtmf(const std::string& digit) {
    return mAt.command("AT+VTS=" + quote(digit), 5000).ok;
}

bool QuectelBackend::setMute(bool mute) {
    return mAt.command(std::string("AT+CMUT=") + (mute ? "1" : "0"), 3000).ok;
}

std::optional<bool> QuectelBackend::getMute() {
    auto result = mAt.command("AT+CMUT?", 3000, {"+CMUT:"});
    if (!result.ok) return std::nullopt;
    auto fields = split(afterColon(findLineWith(result, "+CMUT:")));
    if (fields.empty()) return std::nullopt;
    return toInt(fields[0]).value_or(0) == 1;
}

bool QuectelBackend::setCallWaiting(bool enable, int serviceClass) {
    return mAt.command("AT+CCWA=1," + std::string(enable ? "1" : "0") + "," +
                               std::to_string(serviceClass),
                       10000)
            .ok;
}

std::optional<bool> QuectelBackend::getCallWaiting(int serviceClass) {
    auto result = mAt.command("AT+CCWA=1,2," + std::to_string(serviceClass), 10000,
                              {"+CCWA:"});
    if (!result.ok) return std::nullopt;
    std::string line = findLineWith(result, "+CCWA:");
    if (line.empty()) return std::nullopt;
    auto fields = split(afterColon(line));
    if (fields.empty()) return std::nullopt;
    return toInt(fields[0]).value_or(0) == 1;
}

bool QuectelBackend::setCallForward(int status, int reason, const std::string& number,
                                    int toa, int serviceClass, int timeSeconds) {
    std::string cmd = "AT+CCFC=" + std::to_string(reason) + "," + std::to_string(status);
    if (status == 1 || status == 3) {
        cmd += "," + quote(number) + "," + std::to_string(toa) + "," +
               std::to_string(serviceClass);
        if (status == 3) cmd += "," + std::to_string(timeSeconds);
    } else {
        cmd += ",,," + std::to_string(serviceClass);
    }
    return mAt.command(cmd, 15000).ok;
}

bool QuectelBackend::getCallForward(int reason, int serviceClass,
                                    std::vector<std::string>* resultLines) {
    auto result = mAt.command("AT+CCFC=" + std::to_string(reason) + ",2,,," +
                                      std::to_string(serviceClass),
                              15000, {"+CCFC:"});
    if (!result.ok) return false;
    if (resultLines) *resultLines = result.lines;
    return true;
}

std::optional<std::pair<int, int>> QuectelBackend::getClir() {
    auto result = mAt.command("AT+CLIR?", 3000, {"+CLIR:"});
    if (!result.ok) return std::nullopt;
    auto fields = split(afterColon(findLineWith(result, "+CLIR:")));
    if (fields.size() < 2) return std::nullopt;
    return std::make_pair(toInt(fields[0]).value_or(0), toInt(fields[1]).value_or(0));
}

bool QuectelBackend::setClir(int status) {
    return mAt.command("AT+CLIR=" + std::to_string(status), 3000).ok;
}

std::optional<int> QuectelBackend::getClip() {
    auto result = mAt.command("AT+CLIP?", 3000, {"+CLIP:"});
    if (!result.ok) return std::nullopt;
    auto fields = split(afterColon(findLineWith(result, "+CLIP:")));
    if (fields.empty()) return std::nullopt;
    return toInt(fields[0]);
}

bool QuectelBackend::sendUssd(const std::string& ussd) {
    return mAt.command("AT+CUSD=1," + quote(ussd) + ",15", 30000).ok;
}

bool QuectelBackend::cancelUssd() { return mAt.command("AT+CUSD=2", 5000).ok; }

bool QuectelBackend::switchWaitingOrHolding() {
    return mAt.command("AT+CHLD=2", 30000).ok;
}

bool QuectelBackend::conference() { return mAt.command("AT+CHLD=3", 30000).ok; }

bool QuectelBackend::hangupForegroundResumeBackground() {
    return mAt.command("AT+CHLD=1", 30000).ok;
}

bool QuectelBackend::hangupWaitingOrBackground() {
    return mAt.command("AT+CHLD=0", 30000).ok;
}

bool QuectelBackend::separateConnection(int index) {
    return mAt.command("AT+CHLD=1" + std::to_string(index), 30000).ok;
}

bool QuectelBackend::explicitCallTransfer() {
    return mAt.command("AT+CHLD=4", 30000).ok;
}

bool QuectelBackend::setTtyMode(int mode) {
    mTtyMode = mode;
    return true;
}

std::optional<int> QuectelBackend::getTtyMode() { return mTtyMode; }

std::optional<int> QuectelBackend::getLastCallFailCause() {
    auto result = mAt.command("AT+CEER", 3000, {"+CEER:"});
    if (result.ok) {
        auto fields = split(afterColon(findLineWith(result, "+CEER:")));
        // +CEER: <locationID>,<causeID>; causeID is the 3GPP TS 24.008 cause.
        if (fields.size() >= 2) {
            auto cause = toInt(fields[1]);
            if (cause && *cause > 0) mLastFailCause = *cause;
        }
    }
    return mLastFailCause;
}

bool QuectelBackend::setVoNrEnabled(bool enable) {
    mVoNrEnabled = enable;
    return true;
}

bool QuectelBackend::isVoNrEnabled() { return mVoNrEnabled; }

// ---------------------------------------------------------------------------
// Messaging
// ---------------------------------------------------------------------------

std::optional<SmsResult> QuectelBackend::sendSms(const std::string& pduHex,
                                                 const std::string& smscHex,
                                                 bool /*expectMore*/) {
    std::string tpdu = atutil::removeSpaces(pduHex);
    if (tpdu.empty()) return std::nullopt;
    int tpduLength = static_cast<int>(tpdu.size() / 2);

    std::string smsc = atutil::removeSpaces(smscHex);
    if (smsc.empty()) {
        auto smscInfo = getSmsc();
        if (smscInfo) smsc = atutil::smscToHex(smscInfo->first);
    }
    std::string full = smsc + tpdu;

    auto result = mAt.commandWithBody("AT+CMGS=" + std::to_string(tpduLength), full,
                                      60000, {"+CMGS:"});
    if (!result.ok) {
        QLOGW("AT+CMGS failed: %s", result.errorText.c_str());
        return std::nullopt;
    }
    SmsResult out;
    std::string line = findLineWith(result, "+CMGS:");
    if (!line.empty()) {
        auto fields = split(afterColon(line));
        if (!fields.empty()) out.messageRef = toInt(fields[0]).value_or(-1);
    }
    return out;
}

std::optional<int> QuectelBackend::writeSmsToSim(const std::string& pduHex,
                                                 const std::string& smscHex, int status) {
    std::string tpdu = atutil::removeSpaces(pduHex);
    if (tpdu.empty()) return std::nullopt;
    int tpduLength = static_cast<int>(tpdu.size() / 2);
    std::string smsc = atutil::removeSpaces(smscHex);
    if (smsc.empty()) {
        auto smscInfo = getSmsc();
        if (smscInfo) smsc = atutil::smscToHex(smscInfo->first);
    }
    auto result = mAt.commandWithBody("AT+CMGW=" + std::to_string(tpduLength) + "," +
                                              std::to_string(status),
                                      smsc + tpdu, 30000, {"+CMGW:"});
    if (!result.ok) return std::nullopt;
    auto fields = split(afterColon(findLineWith(result, "+CMGW:")));
    if (fields.empty()) return std::nullopt;
    return toInt(fields[0]);
}

bool QuectelBackend::deleteSmsOnSim(int index) {
    return mAt.command("AT+CMGD=" + std::to_string(index), 5000).ok;
}

std::optional<std::pair<std::string, int>> QuectelBackend::getSmsc() {
    auto result = mAt.command("AT+CSCA?", 3000, {"+CSCA:"});
    if (!result.ok) return std::nullopt;
    auto fields = split(afterColon(findLineWith(result, "+CSCA:")));
    if (fields.empty()) return std::nullopt;
    std::string number = stripQuotes(fields[0]);
    int type = fields.size() >= 2 ? toInt(fields[1]).value_or(145) : 145;
    if (number.empty()) return std::nullopt;
    return std::make_pair(number, type);
}

bool QuectelBackend::setSmsc(const std::string& number, int type) {
    return mAt.command("AT+CSCA=" + quote(number) + "," + std::to_string(type), 5000).ok;
}

bool QuectelBackend::setGsmBroadcastConfig(const std::vector<std::vector<int>>& /*configs*/) {
    return true;
}

bool QuectelBackend::setGsmBroadcastActivation(bool activate) {
    return mAt.command(std::string("AT+CSCB=") + (activate ? "0" : "1"), 3000).ok;
}

bool QuectelBackend::reportSmsMemoryStatus(bool /*available*/) { return true; }

// ---------------------------------------------------------------------------
// Data
// ---------------------------------------------------------------------------

bool QuectelBackend::isPdpActive(int cid) {
    auto result = mAt.command("AT+CGACT?", 5000, {"+CGACT:"});
    if (!result.ok) return false;
    for (const auto& line : result.lines) {
        if (line.rfind("+CGACT:", 0) != 0) continue;
        auto fields = split(afterColon(line));
        if (fields.size() < 2) continue;
        if (toInt(fields[0]).value_or(-1) == cid && toInt(fields[1]).value_or(0) == 1) {
            return true;
        }
    }
    return false;
}

std::optional<DataCall> QuectelBackend::setupDataCall(const DataProfile& profile) {
    if (!mReady.load()) return std::nullopt;
    DataProfile p = profile;
    if (p.cid <= 0) p.cid = mConfig.dataCid;
    if (p.apn.empty()) {
        std::lock_guard<std::mutex> lock(mStateMutex);
        p.apn = mInitialAttachApn.apn;
        if (p.user.empty()) p.user = mInitialAttachApn.user;
        if (p.password.empty()) p.password = mInitialAttachApn.password;
        if (p.authType == 0) p.authType = mInitialAttachApn.authType;
    }
    if (p.apn.empty()) {
        QLOGE("data: no APN supplied");
        return std::nullopt;
    }

    std::string protocol = std::to_string(p.protocol);
    std::string cmd = "AT+QICSGP=" + std::to_string(p.cid) + "," + protocol + "," +
                      quote(p.apn) + "," + quote(p.user) + "," + quote(p.password) + "," +
                      std::to_string(p.authType);
    if (!mAt.command(cmd, 10000).ok) {
        QLOGW("data: AT+QICSGP failed, falling back to AT+CGDCONT");
        std::string pdp = p.protocol == 2 ? "IPV6" : (p.protocol == 3 ? "IPV4V6" : "IP");
        if (!mAt.command("AT+CGDCONT=" + std::to_string(p.cid) + ",\"" + pdp + "\"," +
                                 quote(p.apn),
                         10000)
                     .ok) {
            QLOGE("data: AT+CGDCONT failed");
            return std::nullopt;
        }
        if (!p.user.empty() || !p.password.empty()) {
            mAt.command("AT+CGAUTH=" + std::to_string(p.cid) + "," +
                                std::to_string(p.authType) + "," + quote(p.user) + "," +
                                quote(p.password),
                        10000);
        }
    }

    bool activated = mAt.command("AT+QNETDEVCTL=1," + std::to_string(p.cid) + ",1",
                                 60000)
                             .ok;
    if (!activated) {
        QLOGW("data: AT+QNETDEVCTL failed, trying AT+QIACT");
        activated = mAt.command("AT+QIACT=" + std::to_string(p.cid), 60000).ok;
    }
    if (!activated) {
        QLOGW("data: AT+QIACT failed, trying AT+CGACT");
        activated = mAt.command("AT+CGACT=1," + std::to_string(p.cid), 60000).ok;
    }
    if (!activated) {
        // AT+QIACT/AT+CGACT return ERROR when the context is already active
        // on some firmware.  Treat an active context as success instead of
        // tearing down a usable connection.
        activated = isPdpActive(p.cid);
        if (activated) QLOGI("data: PDP context %d is already active", p.cid);
    }
    if (!activated) {
        QLOGE("data: PDP activation failed");
        return std::nullopt;
    }

    std::optional<HostNetwork> host;
    if (mData) host = mData->activate();
    if (!host) {
        mAt.command("AT+QNETDEVCTL=0," + std::to_string(p.cid) + ",1", 10000);
        mAt.command("AT+QIDEACT=" + std::to_string(p.cid), 10000);
        return std::nullopt;
    }

    DataCall call;
    call.cid = p.cid;
    call.active = true;
    call.ifname = host->ifname;
    call.ipv4 = host->ipv4;
    call.prefixLength = host->prefixLength;
    call.gateway = host->gateway;
    call.dns1 = host->dns1;
    call.dns2 = host->dns2;
    call.type = p.protocol == 2 ? "IPV6" : (p.protocol == 3 ? "IPV4V6" : "IP");
    call.mtu = 1500;

    {
        std::lock_guard<std::mutex> lock(mStateMutex);
        // Replace any call for this cid.
        mDataCalls.erase(std::remove_if(mDataCalls.begin(), mDataCalls.end(),
                                        [&p](const DataCall& c) { return c.cid == p.cid; }),
                         mDataCalls.end());
        mDataCalls.push_back(call);
    }
    notifyDataCalls();
    QLOGI("data: active cid=%d if=%s %s/%d", call.cid, call.ifname.c_str(),
          call.ipv4.c_str(), call.prefixLength);
    return call;
}

bool QuectelBackend::deactivateDataCall(int cid) {
    bool ok = mAt.command("AT+QNETDEVCTL=0," + std::to_string(cid) + ",1", 20000).ok;
    if (!ok) ok = mAt.command("AT+QIDEACT=" + std::to_string(cid), 20000).ok;
    if (!ok) ok = mAt.command("AT+CGACT=0," + std::to_string(cid), 20000).ok;
    if (mData) mData->deactivate();
    {
        std::lock_guard<std::mutex> lock(mStateMutex);
        mDataCalls.erase(std::remove_if(mDataCalls.begin(), mDataCalls.end(),
                                        [cid](const DataCall& c) { return c.cid == cid; }),
                         mDataCalls.end());
    }
    notifyDataCalls();
    return ok;
}

std::vector<DataCall> QuectelBackend::getDataCalls() {
    std::lock_guard<std::mutex> lock(mStateMutex);
    return mDataCalls;
}

void QuectelBackend::setInitialAttachApn(const DataProfile& profile) {
    {
        std::lock_guard<std::mutex> lock(mStateMutex);
        mInitialAttachApn = profile;
    }
    if (!profile.apn.empty()) {
        std::string cmd = "AT+CGDCONT=1,\"IP\"," + quote(profile.apn);
        mAt.command(cmd, 5000);
    }
}

void QuectelBackend::setDataProfile(const std::vector<DataProfile>& profiles) {
    if (profiles.empty()) return;
    std::lock_guard<std::mutex> lock(mStateMutex);
    mInitialAttachApn = profiles.front();
}

void QuectelBackend::setDataAllowed(bool /*allowed*/) {}
void QuectelBackend::setUserDataEnabled(bool /*enabled*/) {}
void QuectelBackend::setUserDataRoamingEnabled(bool /*enabled*/) {}

void QuectelBackend::notifyDataCalls() {
    if (!mEvents) return;
    std::vector<DataCall> calls;
    {
        std::lock_guard<std::mutex> lock(mStateMutex);
        calls = mDataCalls;
    }
    mEvents->onDataCallsChanged(calls);
}

// ---------------------------------------------------------------------------
// URCs
// ---------------------------------------------------------------------------

void QuectelBackend::readSmsAt(int index) {
    auto result = mAt.command("AT+CMGR=" + std::to_string(index), 8000, {"+CMGR:"});
    if (!result.ok) return;
    std::string pdu;
    for (const auto& line : result.lines) {
        std::string candidate = trim(line);
        if (candidate.size() > 10 && candidate.find_first_not_of("0123456789ABCDEFabcdef") ==
                                             std::string::npos) {
            pdu = candidate;
        }
    }
    mAt.command("AT+CMGD=" + std::to_string(index), 5000);
    if (!pdu.empty() && mEvents) mEvents->onNewSms(pdu);
}

void QuectelBackend::recoverSim() {
    mSimRecoveryPending.store(false);
    if (!mAt.isOpen()) return;
    auto cpin = mAt.command("AT+CPIN?", 3000, {"+CPIN:"});
    if (cpin.ok && unquote(afterColon(findLineWith(cpin, "+CPIN:"))) == "READY") {
        if (mEvents) mEvents->onSimStatusChanged();
        return;
    }
    QLOGI("SIM insertion detected; power-cycling the modem to initialize the card");
    mAt.command("AT+CFUN=0", 10000);
    std::this_thread::sleep_for(std::chrono::seconds(2));
    if (mAt.command("AT+CFUN=1", 15000).ok) mRadioOn.store(true);
    for (int i = 0; i < 10; ++i) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        auto retry = mAt.command("AT+CPIN?", 3000, {"+CPIN:"});
        if (retry.ok && unquote(afterColon(findLineWith(retry, "+CPIN:"))) == "READY") break;
    }
    if (mEvents) mEvents->onSimStatusChanged();
}

void QuectelBackend::handleUrc(const std::string& line) {
    if (line.rfind("+CMT:", 0) == 0) {
        mSmsPduPending = true;
        return;
    }
    if (line.rfind("+CDS:", 0) == 0) {
        mStatusPduPending = true;
        return;
    }
    if (mSmsPduPending) {
        mSmsPduPending = false;
        if (mEvents) mEvents->onNewSms(trim(line));
        return;
    }
    if (mStatusPduPending) {
        mStatusPduPending = false;
        if (mEvents) mEvents->onSmsStatusReport(trim(line));
        return;
    }
    if (line.rfind("+CMTI:", 0) == 0) {
        auto fields = split(afterColon(line));
        int index = -1;
        if (fields.size() >= 2) index = toInt(fields[1]).value_or(-1);
        auto poster = mPoster;
        if (index >= 0 && poster) {
            // Read the PDU in the worker and deliver it through newSms().
            poster([this, index] { readSmsAt(index); });
        } else if (index >= 0 && mEvents) {
            mEvents->onNewSmsOnSim(index);
        }
        return;
    }
    if (line.rfind("+CREG:", 0) == 0) {
        if (mEvents) mEvents->onRegistrationChanged(false);
        return;
    }
    if (line.rfind("+CGREG:", 0) == 0 || line.rfind("+CEREG:", 0) == 0) {
        if (mEvents) mEvents->onRegistrationChanged(true);
        return;
    }
    if (line == "RING" || line == "+CRING: VOICE") {
        if (mEvents) mEvents->onIncomingCall();
        return;
    }
    if (line == "NO CARRIER" || line == "BUSY" || line == "NO ANSWER") {
        if (mEvents) mEvents->onCallStateChanged();
        return;
    }
    if (line.rfind("+CUSD:", 0) == 0) {
        auto fields = split(afterColon(line));
        UssdMessage message;
        if (!fields.empty()) {
            message.mode = static_cast<UssdMessage::Mode>(
                    std::clamp(toInt(fields[0]).value_or(0), 0, 5));
        }
        if (fields.size() >= 2) message.text = stripQuotes(fields[1]);
        if (mEvents) mEvents->onUssd(message);
        return;
    }
    if (line.rfind("+ESM ERROR:", 0) == 0 ||
        line.rfind("+EMM ERROR:", 0) == 0 ||
        line.rfind("+CP ERROR:", 0) == 0 ||
        line.rfind("+GMM ERROR:", 0) == 0 ||
        line.rfind("+MM ERROR:", 0) == 0 ||
        line.rfind("+SM ERROR:", 0) == 0) {
        auto fields = split(afterColon(line));
        if (!fields.empty()) {
            // +ESM ERROR carries <cid>,<cause>; the others carry <cause>.
            const int index = fields.size() >= 2 ? 1 : 0;
            mLastRejectCause.store(toInt(fields[index]).value_or(0));
        }
        if (mEvents) mEvents->onRegistrationChanged(true);
        return;
    }
    if (line.rfind("+CGEV:", 0) == 0) {
        if (line.find("DEACT") != std::string::npos ||
            line.find("DETACH") != std::string::npos) {
            {
                std::lock_guard<std::mutex> lock(mStateMutex);
                for (auto& call : mDataCalls) call.active = false;
            }
        }
        notifyDataCalls();
        return;
    }
    if (line.rfind("+QNETDEVSTATUS:", 0) == 0) {
        notifyDataCalls();
        return;
    }
    if (line.rfind("+QSIMSTAT:", 0) == 0) {
        auto fields = split(afterColon(line));
        const int inserted = fields.size() >= 2 ? toInt(fields[1]).value_or(-1) : -1;
        if (inserted == 0) {
            mLastSimPresent = false;
            mLastSimReady = false;
            if (mEvents) mEvents->onSimStatusChanged();
        } else if (inserted == 1 && !mSimRecoveryPending.exchange(true)) {
            auto poster = mPoster;
            if (poster) {
                poster([this] { recoverSim(); });
            } else {
                mSimRecoveryPending.store(false);
            }
        }
        return;
    }
    if (line.rfind("+QUSIM:", 0) == 0 || line.rfind("+CPIN:", 0) == 0) {
        if (mEvents) mEvents->onSimStatusChanged();
        return;
    }
    if (line == "RDY") {
        if (mEvents) mEvents->onSimStatusChanged();
        return;
    }
}

}  // namespace quectel
}  // namespace modem
}  // namespace quectel

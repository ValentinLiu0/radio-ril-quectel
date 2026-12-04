/*
 * Copyright (C) 2026 Valentin Liu
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 */

#include "hal/RadioHals.h"

#include <cstdio>

#include "common/Log.h"
#include "modem/quectel/AtUtil.h"

namespace quectel {
namespace radio {
namespace {

using ::ndk::ScopedAStatus;

aidlsim::CardStatus toCardStatus(const modem::SimStatus& sim) {
    aidlsim::CardStatus status;
    status.cardState = static_cast<int>(sim.cardState);
    status.universalPinState = sim.pinState == 1 ? aidlsim::PinState::ENABLED_NOT_VERIFIED
                                                  : aidlsim::PinState::UNKNOWN;
    status.gsmUmtsSubscriptionAppIndex = -1;
    status.cdmaSubscriptionAppIndex = -1;
    status.imsSubscriptionAppIndex = -1;

    for (const auto& app : sim.apps) {
        aidlsim::AppStatus appStatus;
        appStatus.appType = static_cast<int>(app.type);
        switch (app.state) {
            case modem::SimAppState::READY: appStatus.appState = aidlsim::AppStatus::APP_STATE_READY; break;
            case modem::SimAppState::PIN: appStatus.appState = aidlsim::AppStatus::APP_STATE_PIN; break;
            case modem::SimAppState::PUK: appStatus.appState = aidlsim::AppStatus::APP_STATE_PUK; break;
            case modem::SimAppState::DETECTED:
                appStatus.appState = aidlsim::AppStatus::APP_STATE_DETECTED;
                break;
            default: appStatus.appState = aidlsim::AppStatus::APP_STATE_UNKNOWN; break;
        }
        appStatus.persoSubstate = aidlsim::PersoSubstate::UNKNOWN;
        appStatus.aidPtr = app.aid;
        appStatus.appLabelPtr = app.label;
        appStatus.pin1Replaced = false;
        appStatus.pin1 = appStatus.appState == aidlsim::AppStatus::APP_STATE_PIN
                                 ? aidlsim::PinState::ENABLED_NOT_VERIFIED
                                 : aidlsim::PinState::UNKNOWN;
        appStatus.pin2 = appStatus.pin1;
        if (status.gsmUmtsSubscriptionAppIndex < 0 &&
            (app.type == modem::SimAppType::SIM || app.type == modem::SimAppType::USIM)) {
            status.gsmUmtsSubscriptionAppIndex = static_cast<int>(status.applications.size());
        }
        status.applications.push_back(std::move(appStatus));
    }

    status.atr = sim.atr;
    status.iccid = sim.iccid;
    status.slotMap.physicalSlotId = -1;
    status.slotMap.portId = 0;
    status.supportedMepMode = aidlconfig::MultipleEnabledProfilesMode::NONE;
    return status;
}

aidlsim::IccIoResult toIccIoResult(const modem::IccIoResult& result) {
    aidlsim::IccIoResult out;
    out.sw1 = result.sw1;
    out.sw2 = result.sw2;
    out.simResponse = result.response;
    return out;
}

std::string simApduToHex(const aidlsim::SimApdu& apdu) {
    char header[16];
    snprintf(header, sizeof(header), "%02X%02X%02X%02X", apdu.cla & 0xFF,
             apdu.instruction & 0xFF, apdu.p1 & 0xFF, apdu.p2 & 0xFF);
    std::string out = header;
    if (apdu.p3 >= 0) {
        char p3[8];
        snprintf(p3, sizeof(p3), "%02X", apdu.p3 & 0xFF);
        out += p3;
        out += apdu.data;
    } else {
        out += apdu.data;
    }
    return out;
}

}  // namespace

RadioSim::RadioSim(std::shared_ptr<RadioContext> context) : mCtx(std::move(context)) {}

void RadioSim::onResponseFunctionsChanged() { notifySimStatusChanged(); }

void RadioSim::notifySimStatusChanged() {
    auto ind = indication();
    if (!ind) return;
    ind->simStatusChanged(aidlradio::RadioIndicationType::UNSOLICITED);
}

ScopedAStatus RadioSim::getIccCardStatus(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->getIccCardStatusResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE), {});
            return;
        }
        auto sim = mCtx->backend()->getSimStatus();
        r->getIccCardStatusResponse(makeResponseInfo(serial), toCardStatus(sim));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::getImsiForApp(int32_t serial, const std::string& /*aid*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->getImsiForAppResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE), "");
            return;
        }
        auto imsi = mCtx->backend()->getImsi();
        if (!imsi) {
            r->getImsiForAppResponse(makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR), "");
            return;
        }
        r->getImsiForAppResponse(makeResponseInfo(serial), *imsi);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::iccIoForApp(int32_t serial, const aidlsim::IccIo& iccIo) {
    mCtx->post([this, serial, iccIo] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->iccIoForAppResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE), {});
            return;
        }
        modem::IccIoRequest request;
        request.command = iccIo.command;
        request.fileId = iccIo.fileId;
        request.p1 = iccIo.p1;
        request.p2 = iccIo.p2;
        request.p3 = iccIo.p3;
        request.path = iccIo.path;
        request.data = iccIo.data;
        request.pin2 = iccIo.pin2;
        request.aid = iccIo.aid;
        auto result = mCtx->backend()->iccIo(request);
        if (!result) {
            r->iccIoForAppResponse(makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR), {});
            return;
        }
        r->iccIoForAppResponse(makeResponseInfo(serial), toIccIoResult(*result));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::iccOpenLogicalChannel(int32_t serial, const std::string& aid,
                                              int32_t p2) {
    mCtx->post([this, serial, aid, p2] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->iccOpenLogicalChannelResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE), -1, {});
            return;
        }
        auto channel = mCtx->backend()->openLogicalChannel(aid, p2);
        if (!channel) {
            r->iccOpenLogicalChannelResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR), -1, {});
            return;
        }
        r->iccOpenLogicalChannelResponse(makeResponseInfo(serial), *channel,
                                         std::vector<uint8_t>{});
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::iccCloseLogicalChannel(int32_t serial, int32_t channelId) {
    mCtx->post([this, serial, channelId] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready() || !mCtx->backend()->closeLogicalChannel(channelId)) {
            r->iccCloseLogicalChannelResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR));
            return;
        }
        r->iccCloseLogicalChannelResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::iccCloseLogicalChannelWithSessionInfo(
        int32_t serial, const aidlsim::SessionInfo& sessionInfo) {
    return iccCloseLogicalChannel(serial, sessionInfo.sessionId);
}

ScopedAStatus RadioSim::iccTransmitApduLogicalChannel(int32_t serial,
                                                      const aidlsim::SimApdu& message) {
    mCtx->post([this, serial, message] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->iccTransmitApduLogicalChannelResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE), {});
            return;
        }
        auto result = mCtx->backend()->transmitApdu(message.sessionId, simApduToHex(message));
        if (!result) {
            r->iccTransmitApduLogicalChannelResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR), {});
            return;
        }
        r->iccTransmitApduLogicalChannelResponse(makeResponseInfo(serial),
                                                 toIccIoResult(*result));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::iccTransmitApduBasicChannel(int32_t serial,
                                                     const aidlsim::SimApdu& message) {
    mCtx->post([this, serial, message] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->iccTransmitApduBasicChannelResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE), {});
            return;
        }
        auto result = mCtx->backend()->transmitApdu(0, simApduToHex(message));
        if (!result) {
            r->iccTransmitApduBasicChannelResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR), {});
            return;
        }
        r->iccTransmitApduBasicChannelResponse(makeResponseInfo(serial), toIccIoResult(*result));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::supplyIccPinForApp(int32_t serial, const std::string& pin,
                                           const std::string& /*aid*/) {
    mCtx->post([this, serial, pin] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready() || !mCtx->backend()->supplyPin(pin)) {
            r->supplyIccPinForAppResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR), 0);
            return;
        }
        r->supplyIccPinForAppResponse(makeResponseInfo(serial), 3);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::supplyIccPukForApp(int32_t serial, const std::string& puk,
                                           const std::string& pin,
                                           const std::string& /*aid*/) {
    mCtx->post([this, serial, puk, pin] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready() || !mCtx->backend()->supplyPuk(puk, pin)) {
            r->supplyIccPukForAppResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR), 0);
            return;
        }
        r->supplyIccPukForAppResponse(makeResponseInfo(serial), 3);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::supplyIccPin2ForApp(int32_t serial, const std::string& pin2,
                                            const std::string& /*aid*/) {
    mCtx->post([this, serial, pin2] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready() || !mCtx->backend()->supplyPin(pin2)) {
            r->supplyIccPin2ForAppResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR), 0);
            return;
        }
        r->supplyIccPin2ForAppResponse(makeResponseInfo(serial), 3);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::supplyIccPuk2ForApp(int32_t serial, const std::string& puk2,
                                            const std::string& pin2,
                                            const std::string& /*aid*/) {
    mCtx->post([this, serial, puk2, pin2] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready() || !mCtx->backend()->supplyPuk(puk2, pin2)) {
            r->supplyIccPuk2ForAppResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR), 0);
            return;
        }
        r->supplyIccPuk2ForAppResponse(makeResponseInfo(serial), 3);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::changeIccPinForApp(int32_t serial, const std::string& oldPin,
                                           const std::string& newPin,
                                           const std::string& /*aid*/) {
    mCtx->post([this, serial, oldPin, newPin] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready() || !mCtx->backend()->changePin(oldPin, newPin)) {
            r->changeIccPinForAppResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR), 0);
            return;
        }
        r->changeIccPinForAppResponse(makeResponseInfo(serial), 3);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::changeIccPin2ForApp(int32_t serial, const std::string& oldPin2,
                                            const std::string& newPin2,
                                            const std::string& /*aid*/) {
    mCtx->post([this, serial, oldPin2, newPin2] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready() || !mCtx->backend()->changePin(oldPin2, newPin2)) {
            r->changeIccPin2ForAppResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR), 0);
            return;
        }
        r->changeIccPin2ForAppResponse(makeResponseInfo(serial), 3);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::getFacilityLockForApp(int32_t serial, const std::string& facility,
                                              const std::string& password,
                                              int32_t serviceClass,
                                              const std::string& /*appId*/) {
    mCtx->post([this, serial, facility, password, serviceClass] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->getFacilityLockForAppResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE), 0);
            return;
        }
        auto result = mCtx->backend()->getFacilityLock(facility, password, serviceClass);
        if (!result) {
            r->getFacilityLockForAppResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR), 0);
            return;
        }
        r->getFacilityLockForAppResponse(makeResponseInfo(serial), *result);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::setFacilityLockForApp(int32_t serial, const std::string& facility,
                                              bool lockState, const std::string& password,
                                              int32_t serviceClass,
                                              const std::string& /*appId*/) {
    mCtx->post([this, serial, facility, lockState, password, serviceClass] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready() ||
            !mCtx->backend()->setFacilityLock(facility, lockState, password, serviceClass)) {
            r->setFacilityLockForAppResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR), 0);
            return;
        }
        r->setFacilityLockForAppResponse(makeResponseInfo(serial), 3);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::areUiccApplicationsEnabled(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        bool enabled = mCtx->ready() ? mCtx->backend()->areUiccApplicationsEnabled() : false;
        r->areUiccApplicationsEnabledResponse(makeResponseInfo(serial), enabled);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::enableUiccApplications(int32_t serial, bool enable) {
    mCtx->post([this, serial, enable] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready() || !mCtx->backend()->enableUiccApplications(enable)) {
            r->enableUiccApplicationsResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR));
            return;
        }
        r->enableUiccApplicationsResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::setSimCardPower(int32_t serial, aidlsim::CardPowerState powerUp) {
    mCtx->post([this, serial, powerUp] {
        auto r = response();
        if (!r) return;
        bool on = powerUp != aidlsim::CardPowerState::POWER_DOWN;
        if (!mCtx->ready() || !mCtx->backend()->setSimCardPower(on)) {
            r->setSimCardPowerResponse(makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR));
            return;
        }
        r->setSimCardPowerResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::requestIccSimAuthentication(int32_t serial, int32_t authContext,
                                                     const std::string& authData,
                                                     const std::string& aid) {
    mCtx->post([this, serial, authContext, authData, aid] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->requestIccSimAuthenticationResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE), {});
            return;
        }
        auto result = mCtx->backend()->simAuthentication(authContext, authData, aid);
        if (!result) {
            r->requestIccSimAuthenticationResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR), {});
            return;
        }
        r->requestIccSimAuthenticationResponse(makeResponseInfo(serial), toIccIoResult(*result));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::getSimPhonebookCapacity(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->getSimPhonebookCapacityResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE), {});
            return;
        }
        auto capacity = mCtx->backend()->getSimPhonebookCapacity();
        aidlsim::PhonebookCapacity out;
        out.maxAdnRecords = capacity ? capacity->first : 0;
        out.usedAdnRecords = capacity ? capacity->second : 0;
        r->getSimPhonebookCapacityResponse(makeResponseInfo(serial), out);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::getSimPhonebookRecords(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->getSimPhonebookRecordsResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE));
            return;
        }
        std::vector<std::vector<std::string>> records;
        mCtx->backend()->readSimPhonebook(&records);
        std::vector<aidlsim::PhonebookRecordInfo> out;
        for (const auto& record : records) {
            if (record.size() < 3) continue;
            aidlsim::PhonebookRecordInfo info;
            info.recordId = modem::atutil::toInt(record[0]).value_or(0);
            info.number = record[1];
            info.name = record[2];
            out.push_back(std::move(info));
        }
        r->getSimPhonebookRecordsResponse(makeResponseInfo(serial));
        auto ind = indication();
        if (ind) {
            ind->simPhonebookRecordsReceived(aidlradio::RadioIndicationType::UNSOLICITED,
                                             aidlsim::PbReceivedStatus::PB_RECEIVED_FINAL, out);
        }
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::updateSimPhonebookRecords(
        int32_t serial, const aidlsim::PhonebookRecordInfo& recordInfo) {
    mCtx->post([this, serial, recordInfo] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->updateSimPhonebookRecordsResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE), 0);
            return;
        }
        int updatedIndex = 0;
        if (!mCtx->backend()->updateSimPhonebookRecord(
                    recordInfo.recordId, recordInfo.name, recordInfo.number, &updatedIndex)) {
            r->updateSimPhonebookRecordsResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR), 0);
            return;
        }
        r->updateSimPhonebookRecordsResponse(makeResponseInfo(serial), updatedIndex);
        auto ind = indication();
        if (ind) ind->simPhonebookChanged(aidlradio::RadioIndicationType::UNSOLICITED);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::reportStkServiceIsRunning(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->reportStkServiceIsRunningResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::sendEnvelope(int32_t serial, const std::string& /*contents*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->sendEnvelopeResponse(makeResponseInfo(serial), "");
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::sendTerminalResponseToSim(int32_t serial,
                                                   const std::string& /*contents*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->sendTerminalResponseToSimResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::setCarrierInfoForImsiEncryption(
        int32_t serial, const aidlsim::ImsiEncryptionInfo& /*imsiEncryptionInfo*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->setCarrierInfoForImsiEncryptionResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioSim::setUiccSubscription(int32_t serial,
                                            const aidlsim::SelectUiccSub& /*uiccSub*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->setUiccSubscriptionResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

}  // namespace radio
}  // namespace quectel

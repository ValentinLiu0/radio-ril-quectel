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

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "common/Config.h"
#include "modem/ModemTypes.h"

namespace quectel {
namespace modem {

// Callbacks from the modem to the HAL.  They are invoked from the AT reader
// thread with no AT command in flight, so implementations must be quick and
// must not call back into the backend.
class ModemEvents {
  public:
    virtual ~ModemEvents() = default;
    virtual void onRadioStateChanged(bool on) {}
    virtual void onSimStatusChanged() {}
    virtual void onRegistrationChanged(bool dataDomain) {}
    virtual void onSignalStrengthChanged(const SignalStrength& signal) {}
    virtual void onCallStateChanged() {}
    virtual void onIncomingCall() {}
    virtual void onDataCallsChanged(const std::vector<DataCall>& calls) {}
    virtual void onNewSms(const std::string& pduHex) {}
    virtual void onNewSmsOnSim(int index) {}
    virtual void onSmsStatusReport(const std::string& pduHex) {}
    virtual void onUssd(const UssdMessage& message) {}
    virtual void onModemReset() {}
};

// One instance per modem.  Every method is blocking and may only be called
// from the HAL worker thread; the backend serializes access to the AT channel.
class ModemBackend {
  public:
    virtual ~ModemBackend() = default;

    virtual void setEvents(ModemEvents* events) = 0;
    // Allows URC handlers to defer work (e.g. reading an SMS) to the HAL
    // worker thread.
    virtual void setWorkPoster(std::function<void(std::function<void()>)> poster) = 0;

    virtual bool start() = 0;
    virtual void stop() = 0;
    virtual bool isReady() const = 0;

    // Modem
    virtual std::optional<std::string> getBasebandVersion() = 0;
    virtual std::optional<std::string> getImei() = 0;
    virtual std::optional<std::string> getImeisv() = 0;
    virtual bool setRadioPower(bool on) = 0;
    virtual bool isRadioOn() = 0;
    virtual bool requestShutdown() = 0;

    // SIM
    virtual SimStatus getSimStatus() = 0;
    virtual std::optional<std::string> getImsi() = 0;
    virtual bool supplyPin(const std::string& pin) = 0;
    virtual bool supplyPuk(const std::string& puk, const std::string& newPin) = 0;
    virtual bool changePin(const std::string& oldPin, const std::string& newPin) = 0;
    virtual std::optional<IccIoResult> iccIo(const IccIoRequest& request) = 0;
    virtual std::optional<int> openLogicalChannel(const std::string& aid, int p2) = 0;
    virtual bool closeLogicalChannel(int channel) = 0;
    virtual std::optional<IccIoResult> transmitApdu(int channel, const std::string& hexApdu) = 0;
    virtual std::optional<int> getFacilityLock(const std::string& facility,
                                               const std::string& password, int serviceClass) = 0;
    virtual bool setFacilityLock(const std::string& facility, bool lock,
                                 const std::string& password, int serviceClass) = 0;
    virtual bool areUiccApplicationsEnabled() = 0;
    virtual bool enableUiccApplications(bool enable) = 0;
    virtual bool setSimCardPower(bool on) = 0;
    virtual std::optional<IccIoResult> simAuthentication(int authContext,
                                                         const std::string& authData,
                                                         const std::string& aid) = 0;
    // first = maximum records, second = used records.
    virtual std::optional<std::pair<int, int>> getSimPhonebookCapacity() = 0;
    virtual bool readSimPhonebook(std::vector<std::vector<std::string>>* records) = 0;
    virtual bool updateSimPhonebookRecord(int recordId, const std::string& name,
                                          const std::string& number, int* updatedRecordId) = 0;

    // Network
    virtual Registration getRegistration(bool dataDomain) = 0;
    virtual std::optional<Operator> getOperator() = 0;
    virtual std::optional<SignalStrength> getSignalStrength() = 0;
    virtual std::vector<Cell> getCells() = 0;
    virtual std::vector<Operator> scanOperators(int timeoutMs) = 0;
    virtual bool setAutomaticNetworkSelection() = 0;
    virtual bool setNetworkSelection(const std::string& numeric) = 0;
    virtual bool isManualNetworkSelection() = 0;
    virtual Rat getVoiceRat() = 0;
    virtual bool setPreferredNetworkBitmap(int bitmap) = 0;
    virtual int getPreferredNetworkBitmap() = 0;
    virtual bool setSuppServiceNotifications(bool enable) = 0;
    virtual bool setBarringPassword(const std::string& facility, const std::string& oldPassword,
                                    const std::string& newPassword) = 0;
    virtual bool supplyNetworkDepersonalization(const std::string& pin) = 0;
    virtual bool setUsageSetting(bool voiceCentric) = 0;
    virtual bool getUsageSetting(bool* voiceCentric) = 0;

    // Voice
    virtual std::vector<Call> getCurrentCalls() = 0;
    virtual bool dial(const std::string& number, int clir) = 0;
    virtual bool answerCall() = 0;
    virtual bool hangupCall(int index) = 0;
    virtual bool rejectCall() = 0;
    virtual bool sendDtmf(const std::string& digit) = 0;
    virtual bool setMute(bool mute) = 0;
    virtual std::optional<bool> getMute() = 0;
    virtual bool setCallWaiting(bool enable, int serviceClass) = 0;
    virtual std::optional<bool> getCallWaiting(int serviceClass) = 0;
    virtual bool setCallForward(int status, int reason, const std::string& number, int toa,
                                int serviceClass, int timeSeconds) = 0;
    virtual bool getCallForward(int reason, int serviceClass,
                                std::vector<std::string>* resultLines) = 0;
    virtual std::optional<std::pair<int, int>> getClir() = 0;
    virtual bool setClir(int status) = 0;
    virtual std::optional<int> getClip() = 0;
    virtual bool sendUssd(const std::string& ussd) = 0;
    virtual bool cancelUssd() = 0;
    virtual bool switchWaitingOrHolding() = 0;
    virtual bool conference() = 0;
    virtual bool hangupForegroundResumeBackground() = 0;
    virtual bool hangupWaitingOrBackground() = 0;
    virtual bool separateConnection(int index) = 0;
    virtual bool explicitCallTransfer() = 0;
    virtual bool setTtyMode(int mode) = 0;
    virtual std::optional<int> getTtyMode() = 0;
    virtual std::optional<int> getLastCallFailCause() = 0;
    virtual bool setVoNrEnabled(bool enable) = 0;
    virtual bool isVoNrEnabled() = 0;

    // Messaging
    virtual std::optional<SmsResult> sendSms(const std::string& pduHex,
                                             const std::string& smscHex, bool expectMore) = 0;
    virtual std::optional<int> writeSmsToSim(const std::string& pduHex,
                                              const std::string& smscHex, int status) = 0;
    virtual bool deleteSmsOnSim(int index) = 0;
    virtual std::optional<std::pair<std::string, int>> getSmsc() = 0;
    virtual bool setSmsc(const std::string& number, int type) = 0;
    virtual bool setGsmBroadcastConfig(const std::vector<std::vector<int>>& configs) = 0;
    virtual bool setGsmBroadcastActivation(bool activate) = 0;
    virtual bool reportSmsMemoryStatus(bool available) = 0;

    // Data
    virtual std::optional<DataCall> setupDataCall(const DataProfile& profile) = 0;
    virtual bool deactivateDataCall(int cid) = 0;
    virtual std::vector<DataCall> getDataCalls() = 0;
    virtual void setInitialAttachApn(const DataProfile& profile) = 0;
    virtual void setDataProfile(const std::vector<DataProfile>& profiles) = 0;
    virtual void setDataAllowed(bool allowed) = 0;
    virtual void setUserDataEnabled(bool enabled) = 0;
    virtual void setUserDataRoamingEnabled(bool enabled) = 0;
};

std::unique_ptr<ModemBackend> createModemBackend(const ::quectel::Config& config);

}  // namespace modem
}  // namespace quectel

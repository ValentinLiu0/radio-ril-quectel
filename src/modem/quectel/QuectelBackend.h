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

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "at/AtChannel.h"
#include "common/Config.h"
#include "modem/ModemBackend.h"
#include "modem/quectel/DataConnection.h"

namespace quectel {
namespace modem {
namespace quectel {

// AT-command backend for the Quectel EC2x/EG2x/EG9x/EM05 family.
//
// Document references:
//  - EC2x&EG2x&EG9x&EM05 Series USB Descriptor Introduction V1.2
//    (interface 2 = AT, interface 3 = modem/PPP, interface 4 = USB net)
//  - EC2x&EG2x&EG9x&EM05 Series PPP Application Note V1.2
//    (AT+CGDCONT + ATD*99# PPP flow, DTR/+++ escape)
//  - EC2x&EG2x&EG9x&EM05 Series QSIMCFG AT Command Manual V1.0
//    (slot_status, app_type, atr)
//  - EC2x&EG2x&EG9x&EM05 Series Network Application Note V1.0
//    (network selection / RAT configuration)
class QuectelBackend : public ModemBackend {
  public:
    explicit QuectelBackend(Config config);
    ~QuectelBackend() override;

    void setEvents(ModemEvents* events) override { mEvents = events; }
    void setWorkPoster(std::function<void(std::function<void()>)> poster) override {
        mPoster = std::move(poster);
    }

    bool start() override;
    void stop() override;
    bool isReady() const override { return mReady.load(); }

    std::optional<std::string> getBasebandVersion() override;
    std::optional<std::string> getImei() override;
    std::optional<std::string> getImeisv() override;
    bool setRadioPower(bool on) override;
    bool isRadioOn() override;
    bool requestShutdown() override;

    SimStatus getSimStatus() override;
    std::optional<std::string> getImsi() override;
    bool supplyPin(const std::string& pin) override;
    bool supplyPuk(const std::string& puk, const std::string& newPin) override;
    bool changePin(const std::string& oldPin, const std::string& newPin) override;
    std::optional<IccIoResult> iccIo(const IccIoRequest& request) override;
    std::optional<int> openLogicalChannel(const std::string& aid, int p2) override;
    bool closeLogicalChannel(int channel) override;
    std::optional<IccIoResult> transmitApdu(int channel, const std::string& hexApdu) override;
    std::optional<int> getFacilityLock(const std::string& facility,
                                       const std::string& password, int serviceClass) override;
    bool setFacilityLock(const std::string& facility, bool lock,
                         const std::string& password, int serviceClass) override;
    bool areUiccApplicationsEnabled() override;
    bool enableUiccApplications(bool enable) override;
    bool setSimCardPower(bool on) override;
    std::optional<IccIoResult> simAuthentication(int authContext,
                                                 const std::string& authData,
                                                 const std::string& aid) override;
    std::optional<std::pair<int, int>> getSimPhonebookCapacity() override;
    bool readSimPhonebook(std::vector<std::vector<std::string>>* records) override;
    bool updateSimPhonebookRecord(int recordId, const std::string& name,
                                  const std::string& number, int* updatedRecordId) override;

    Registration getRegistration(bool dataDomain) override;
    std::optional<Operator> getOperator() override;
    std::optional<SignalStrength> getSignalStrength() override;
    std::vector<Cell> getCells() override;
    std::vector<Operator> scanOperators(int timeoutMs) override;
    bool setAutomaticNetworkSelection() override;
    bool setNetworkSelection(const std::string& numeric) override;
    bool isManualNetworkSelection() override;
    Rat getVoiceRat() override;
    bool setPreferredNetworkBitmap(int bitmap) override;
    int getPreferredNetworkBitmap() override;
    bool setSuppServiceNotifications(bool enable) override;
    bool setBarringPassword(const std::string& facility, const std::string& oldPassword,
                            const std::string& newPassword) override;
    bool supplyNetworkDepersonalization(const std::string& pin) override;
    bool setUsageSetting(bool voiceCentric) override;
    bool getUsageSetting(bool* voiceCentric) override;

    std::vector<Call> getCurrentCalls() override;
    bool dial(const std::string& number, int clir) override;
    bool answerCall() override;
    bool hangupCall(int index) override;
    bool rejectCall() override;
    bool sendDtmf(const std::string& digit) override;
    bool setMute(bool mute) override;
    std::optional<bool> getMute() override;
    bool setCallWaiting(bool enable, int serviceClass) override;
    std::optional<bool> getCallWaiting(int serviceClass) override;
    bool setCallForward(int status, int reason, const std::string& number, int toa,
                        int serviceClass, int timeSeconds) override;
    bool getCallForward(int reason, int serviceClass,
                        std::vector<std::string>* resultLines) override;
    std::optional<std::pair<int, int>> getClir() override;
    bool setClir(int status) override;
    std::optional<int> getClip() override;
    bool sendUssd(const std::string& ussd) override;
    bool cancelUssd() override;
    bool switchWaitingOrHolding() override;
    bool conference() override;
    bool hangupForegroundResumeBackground() override;
    bool hangupWaitingOrBackground() override;
    bool separateConnection(int index) override;
    bool explicitCallTransfer() override;
    bool setTtyMode(int mode) override;
    std::optional<int> getTtyMode() override;
    std::optional<int> getLastCallFailCause() override;
    bool setVoNrEnabled(bool enable) override;
    bool isVoNrEnabled() override;

    std::optional<SmsResult> sendSms(const std::string& pduHex,
                                     const std::string& smscHex, bool expectMore) override;
    std::optional<int> writeSmsToSim(const std::string& pduHex,
                                      const std::string& smscHex, int status) override;
    bool deleteSmsOnSim(int index) override;
    std::optional<std::pair<std::string, int>> getSmsc() override;
    bool setSmsc(const std::string& number, int type) override;
    bool setGsmBroadcastConfig(const std::vector<std::vector<int>>& configs) override;
    bool setGsmBroadcastActivation(bool activate) override;
    bool reportSmsMemoryStatus(bool available) override;

    std::optional<DataCall> setupDataCall(const DataProfile& profile) override;
    bool deactivateDataCall(int cid) override;
    std::vector<DataCall> getDataCalls() override;
    void setInitialAttachApn(const DataProfile& profile) override;
    void setDataProfile(const std::vector<DataProfile>& profiles) override;
    void setDataAllowed(bool allowed) override;
    void setUserDataEnabled(bool enabled) override;
    void setUserDataRoamingEnabled(bool enabled) override;

  private:
    void initLoop();
    bool openChannel();
    bool initialize();
    at::Result exec(const std::string& cmd, int timeoutMs = 2000,
                    const std::vector<std::string>& expected = {});
    bool execOk(const std::string& cmd, int timeoutMs = 2000);
    void handleUrc(const std::string& line);
    void readSmsAt(int index);
    void recoverSim();
    void notifyDataCalls();
    SimStatus querySimStatus();
    bool isPdpActive(int cid);
    Registration queryRegistration(bool dataDomain);
    std::optional<Cell> queryServingCell();
    std::string quote(const std::string& value) const;

    Config mConfig;
    at::AtChannel mAt;
    std::unique_ptr<DataConnection> mData;
    ModemEvents* mEvents = nullptr;
    std::function<void(std::function<void()>)> mPoster;

    std::atomic<bool> mReady{false};
    std::atomic<bool> mStop{false};
    std::atomic<bool> mRadioOn{false};
    std::thread mInitThread;

    std::mutex mStateMutex;
    std::vector<DataCall> mDataCalls;
    DataProfile mInitialAttachApn;
    bool mManualNetworkSelection = false;
    bool mUsageVoiceCentric = false;
    int mTtyMode = 0;
    bool mVoNrEnabled = false;
    bool mSmsPduPending = false;
    bool mStatusPduPending = false;
    int mLastFailCause = 0xffff;  // ERROR_UNSPECIFIED
    bool mLastSimPresent = false;
    bool mLastSimReady = false;
    bool mUsbnetProvisionAttempted = false;
    std::atomic<bool> mSimRecoveryPending{false};
    SignalStrength mLastSignal;
    bool mHasLastSignal = false;
    std::string mLastCallSignature;
    std::string mFirmwareVersion;
    std::atomic<int> mLastRejectCause{0};
};

}  // namespace quectel
}  // namespace modem
}  // namespace quectel

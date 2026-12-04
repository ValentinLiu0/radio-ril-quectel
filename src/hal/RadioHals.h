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

#include <memory>
#include <string>
#include <vector>

#include "hal/RadioContext.h"
#include "hal/generated/RadioConfigDefaults.h"
#include "hal/generated/RadioDataDefaults.h"
#include "hal/generated/RadioMessagingDefaults.h"
#include "hal/generated/RadioModemDefaults.h"
#include "hal/generated/RadioNetworkDefaults.h"
#include "hal/generated/RadioSimDefaults.h"
#include "hal/generated/RadioVoiceDefaults.h"

namespace quectel {
namespace radio {

namespace aidlradio = ::aidl::android::hardware::radio;
namespace aidlmodem = aidlradio::modem;
namespace aidlnetwork = aidlradio::network;
namespace aidlsim = aidlradio::sim;
namespace aidlvoice = aidlradio::voice;
namespace aidldata = aidlradio::data;
namespace aidlmessaging = aidlradio::messaging;
namespace aidlconfig = aidlradio::config;

class RadioModem : public RadioModemDefaults {
  public:
    explicit RadioModem(std::shared_ptr<RadioContext> context);

    void notifyRadioState(bool on);

  protected:
    void onResponseFunctionsChanged() override;

    ::ndk::ScopedAStatus enableModem(int32_t serial, bool on) override;
    ::ndk::ScopedAStatus getBasebandVersion(int32_t serial) override;
    ::ndk::ScopedAStatus getDeviceIdentity(int32_t serial) override;
    ::ndk::ScopedAStatus getImei(int32_t serial) override;
    ::ndk::ScopedAStatus getHardwareConfig(int32_t serial) override;
    ::ndk::ScopedAStatus getModemActivityInfo(int32_t serial) override;
    ::ndk::ScopedAStatus getModemStackStatus(int32_t serial) override;
    ::ndk::ScopedAStatus getRadioCapability(int32_t serial) override;
    ::ndk::ScopedAStatus setRadioCapability(
            int32_t serial, const aidlmodem::RadioCapability& capability) override;
    ::ndk::ScopedAStatus setRadioPower(int32_t serial, bool powerOn, bool forEmergencyCall,
                                        bool preferredForEmergencyCall) override;
    ::ndk::ScopedAStatus sendDeviceState(int32_t serial,
                                         aidlmodem::DeviceStateType stateType,
                                         bool state) override;
    ::ndk::ScopedAStatus requestShutdown(int32_t serial) override;

  private:
    std::shared_ptr<RadioContext> mCtx;
};

class RadioNetwork : public RadioNetworkDefaults {
  public:
    explicit RadioNetwork(std::shared_ptr<RadioContext> context);

    void notifyRegistrationChanged(bool dataDomain);
    void notifySignalStrength(const modem::SignalStrength& signal);

  protected:
    void onResponseFunctionsChanged() override;

    ::ndk::ScopedAStatus getVoiceRegistrationState(int32_t serial) override;
    ::ndk::ScopedAStatus getDataRegistrationState(int32_t serial) override;
    ::ndk::ScopedAStatus getOperator(int32_t serial) override;
    ::ndk::ScopedAStatus getSignalStrength(int32_t serial) override;
    ::ndk::ScopedAStatus getCellInfoList(int32_t serial) override;
    ::ndk::ScopedAStatus getAvailableNetworks(int32_t serial) override;
    ::ndk::ScopedAStatus getNetworkSelectionMode(int32_t serial) override;
    ::ndk::ScopedAStatus setNetworkSelectionModeAutomatic(int32_t serial) override;
    ::ndk::ScopedAStatus setNetworkSelectionModeManual(int32_t serial,
                                                       const std::string& operatorNumeric,
                                                       aidlradio::AccessNetwork ran) override;
    ::ndk::ScopedAStatus getVoiceRadioTechnology(int32_t serial) override;
    ::ndk::ScopedAStatus getImsRegistrationState(int32_t serial) override;
    ::ndk::ScopedAStatus setSuppServiceNotifications(int32_t serial, bool enable) override;
    ::ndk::ScopedAStatus getAvailableBandModes(int32_t serial) override;
    ::ndk::ScopedAStatus setBandMode(int32_t serial, aidlnetwork::RadioBandMode mode) override;
    ::ndk::ScopedAStatus getAllowedNetworkTypesBitmap(int32_t serial) override;
    ::ndk::ScopedAStatus setAllowedNetworkTypesBitmap(int32_t serial,
                                                      int32_t networkTypeBitmap) override;
    ::ndk::ScopedAStatus setUsageSetting(int32_t serial,
                                         aidlnetwork::UsageSetting usageSetting) override;
    ::ndk::ScopedAStatus getUsageSetting(int32_t serial) override;
    ::ndk::ScopedAStatus setCellInfoListRate(int32_t serial, int32_t rate) override;
    ::ndk::ScopedAStatus setIndicationFilter(int32_t serial, int32_t indicationFilter) override;
    ::ndk::ScopedAStatus setSignalStrengthReportingCriteria(
            int32_t serial,
            const std::vector<aidlnetwork::SignalThresholdInfo>& signalThresholdInfos) override;
    ::ndk::ScopedAStatus setLinkCapacityReportingCriteria(
            int32_t serial, int32_t hysteresisMs, int32_t hysteresisDlKbps,
            int32_t hysteresisUlKbps, const std::vector<int32_t>& thresholdsDownlinkKbps,
            const std::vector<int32_t>& thresholdsUplinkKbps,
            aidlradio::AccessNetwork accessNetwork) override;
    ::ndk::ScopedAStatus startNetworkScan(
            int32_t serial, const aidlnetwork::NetworkScanRequest& request) override;
    ::ndk::ScopedAStatus stopNetworkScan(int32_t serial) override;
    ::ndk::ScopedAStatus getSystemSelectionChannels(int32_t serial) override;
    ::ndk::ScopedAStatus setSystemSelectionChannels(
            int32_t serial, bool specifyChannels,
            const std::vector<aidlnetwork::RadioAccessSpecifier>& specifiers) override;
    ::ndk::ScopedAStatus supplyNetworkDepersonalization(int32_t serial,
                                                        const std::string& netPin) override;
    ::ndk::ScopedAStatus setBarringPassword(int32_t serial, const std::string& facility,
                                            const std::string& oldPassword,
                                            const std::string& newPassword) override;
    ::ndk::ScopedAStatus getBarringInfo(int32_t serial) override;
    ::ndk::ScopedAStatus isNrDualConnectivityEnabled(int32_t serial) override;
    ::ndk::ScopedAStatus setNrDualConnectivityState(
            int32_t serial, aidlnetwork::NrDualConnectivityState nrDualConnectivityState) override;
    ::ndk::ScopedAStatus setLocationUpdates(int32_t serial, bool enable) override;
    ::ndk::ScopedAStatus getCdmaRoamingPreference(int32_t serial) override;
    ::ndk::ScopedAStatus setCdmaRoamingPreference(int32_t serial,
                                                  aidlnetwork::CdmaRoamingType type) override;

  private:
    std::shared_ptr<RadioContext> mCtx;
};

class RadioSim : public RadioSimDefaults {
  public:
    explicit RadioSim(std::shared_ptr<RadioContext> context);

    void notifySimStatusChanged();

  protected:
    void onResponseFunctionsChanged() override;

    ::ndk::ScopedAStatus getIccCardStatus(int32_t serial) override;
    ::ndk::ScopedAStatus getImsiForApp(int32_t serial, const std::string& aid) override;
    ::ndk::ScopedAStatus iccIoForApp(int32_t serial, const aidlsim::IccIo& iccIo) override;
    ::ndk::ScopedAStatus iccOpenLogicalChannel(int32_t serial, const std::string& aid,
                                               int32_t p2) override;
    ::ndk::ScopedAStatus iccCloseLogicalChannel(int32_t serial, int32_t channelId) override;
    ::ndk::ScopedAStatus iccCloseLogicalChannelWithSessionInfo(
            int32_t serial, const aidlsim::SessionInfo& sessionInfo) override;
    ::ndk::ScopedAStatus iccTransmitApduLogicalChannel(
            int32_t serial, const aidlsim::SimApdu& message) override;
    ::ndk::ScopedAStatus iccTransmitApduBasicChannel(int32_t serial,
                                                     const aidlsim::SimApdu& message) override;
    ::ndk::ScopedAStatus supplyIccPinForApp(int32_t serial, const std::string& pin,
                                            const std::string& aid) override;
    ::ndk::ScopedAStatus supplyIccPukForApp(int32_t serial, const std::string& puk,
                                            const std::string& pin,
                                            const std::string& aid) override;
    ::ndk::ScopedAStatus supplyIccPin2ForApp(int32_t serial, const std::string& pin2,
                                             const std::string& aid) override;
    ::ndk::ScopedAStatus supplyIccPuk2ForApp(int32_t serial, const std::string& puk2,
                                             const std::string& pin2,
                                             const std::string& aid) override;
    ::ndk::ScopedAStatus changeIccPinForApp(int32_t serial, const std::string& oldPin,
                                            const std::string& newPin,
                                            const std::string& aid) override;
    ::ndk::ScopedAStatus changeIccPin2ForApp(int32_t serial, const std::string& oldPin2,
                                             const std::string& newPin2,
                                             const std::string& aid) override;
    ::ndk::ScopedAStatus getFacilityLockForApp(int32_t serial, const std::string& facility,
                                               const std::string& password,
                                               int32_t serviceClass,
                                               const std::string& appId) override;
    ::ndk::ScopedAStatus setFacilityLockForApp(int32_t serial, const std::string& facility,
                                               bool lockState, const std::string& password,
                                               int32_t serviceClass,
                                               const std::string& appId) override;
    ::ndk::ScopedAStatus areUiccApplicationsEnabled(int32_t serial) override;
    ::ndk::ScopedAStatus enableUiccApplications(int32_t serial, bool enable) override;
    ::ndk::ScopedAStatus setSimCardPower(int32_t serial,
                                         aidlsim::CardPowerState powerUp) override;
    ::ndk::ScopedAStatus requestIccSimAuthentication(int32_t serial, int32_t authContext,
                                                     const std::string& authData,
                                                     const std::string& aid) override;
    ::ndk::ScopedAStatus getSimPhonebookCapacity(int32_t serial) override;
    ::ndk::ScopedAStatus getSimPhonebookRecords(int32_t serial) override;
    ::ndk::ScopedAStatus updateSimPhonebookRecords(
            int32_t serial, const aidlsim::PhonebookRecordInfo& recordInfo) override;
    ::ndk::ScopedAStatus reportStkServiceIsRunning(int32_t serial) override;
    ::ndk::ScopedAStatus sendEnvelope(int32_t serial, const std::string& contents) override;
    ::ndk::ScopedAStatus sendTerminalResponseToSim(int32_t serial,
                                                   const std::string& contents) override;
    ::ndk::ScopedAStatus setCarrierInfoForImsiEncryption(
            int32_t serial, const aidlsim::ImsiEncryptionInfo& imsiEncryptionInfo) override;
    ::ndk::ScopedAStatus setUiccSubscription(
            int32_t serial, const aidlsim::SelectUiccSub& uiccSub) override;

  private:
    std::shared_ptr<RadioContext> mCtx;
};

class RadioVoice : public RadioVoiceDefaults {
  public:
    explicit RadioVoice(std::shared_ptr<RadioContext> context);

    void notifyCallStateChanged();
    void notifyIncomingCall();
    void notifyUssd(const modem::UssdMessage& message);

  protected:
    void onResponseFunctionsChanged() override;

    ::ndk::ScopedAStatus getCurrentCalls(int32_t serial) override;
    ::ndk::ScopedAStatus dial(int32_t serial, const aidlvoice::Dial& dialInfo) override;
    ::ndk::ScopedAStatus emergencyDial(int32_t serial, const aidlvoice::Dial& dialInfo,
                                       int32_t categories,
                                       const std::vector<std::string>& urns,
                                       aidlvoice::EmergencyCallRouting routing,
                                       bool hasKnownUserIntentEmergency,
                                       bool isTesting) override;
    ::ndk::ScopedAStatus acceptCall(int32_t serial) override;
    ::ndk::ScopedAStatus rejectCall(int32_t serial) override;
    ::ndk::ScopedAStatus hangup(int32_t serial, int32_t gsmIndex) override;
    ::ndk::ScopedAStatus hangupWaitingOrBackground(int32_t serial) override;
    ::ndk::ScopedAStatus hangupForegroundResumeBackground(int32_t serial) override;
    ::ndk::ScopedAStatus switchWaitingOrHoldingAndActive(int32_t serial) override;
    ::ndk::ScopedAStatus conference(int32_t serial) override;
    ::ndk::ScopedAStatus separateConnection(int32_t serial, int32_t gsmIndex) override;
    ::ndk::ScopedAStatus explicitCallTransfer(int32_t serial) override;
    ::ndk::ScopedAStatus sendDtmf(int32_t serial, const std::string& s) override;
    ::ndk::ScopedAStatus startDtmf(int32_t serial, const std::string& s) override;
    ::ndk::ScopedAStatus stopDtmf(int32_t serial) override;
    ::ndk::ScopedAStatus sendBurstDtmf(int32_t serial, const std::string& dtmf, int32_t on,
                                       int32_t off) override;
    ::ndk::ScopedAStatus setMute(int32_t serial, bool enable) override;
    ::ndk::ScopedAStatus getMute(int32_t serial) override;
    ::ndk::ScopedAStatus setCallWaiting(int32_t serial, bool enable,
                                        int32_t serviceClass) override;
    ::ndk::ScopedAStatus getCallWaiting(int32_t serial, int32_t serviceClass) override;
    ::ndk::ScopedAStatus setCallForward(int32_t serial,
                                        const aidlvoice::CallForwardInfo& callInfo) override;
    ::ndk::ScopedAStatus getCallForwardStatus(
            int32_t serial, const aidlvoice::CallForwardInfo& callInfo) override;
    ::ndk::ScopedAStatus getClir(int32_t serial) override;
    ::ndk::ScopedAStatus setClir(int32_t serial, int32_t status) override;
    ::ndk::ScopedAStatus getClip(int32_t serial) override;
    ::ndk::ScopedAStatus sendUssd(int32_t serial, const std::string& ussd) override;
    ::ndk::ScopedAStatus cancelPendingUssd(int32_t serial) override;
    ::ndk::ScopedAStatus getLastCallFailCause(int32_t serial) override;
    ::ndk::ScopedAStatus setTtyMode(int32_t serial, aidlvoice::TtyMode mode) override;
    ::ndk::ScopedAStatus getTtyMode(int32_t serial) override;
    ::ndk::ScopedAStatus isVoNrEnabled(int32_t serial) override;
    ::ndk::ScopedAStatus setVoNrEnabled(int32_t serial, bool enable) override;
    ::ndk::ScopedAStatus exitEmergencyCallbackMode(int32_t serial) override;
    ::ndk::ScopedAStatus setPreferredVoicePrivacy(int32_t serial, bool enable) override;
    ::ndk::ScopedAStatus getPreferredVoicePrivacy(int32_t serial) override;
    ::ndk::ScopedAStatus sendCdmaFeatureCode(int32_t serial,
                                             const std::string& featureCode) override;
    ::ndk::ScopedAStatus handleStkCallSetupRequestFromSim(int32_t serial, bool accept) override;

  private:
    std::shared_ptr<RadioContext> mCtx;
};

class RadioData : public RadioDataDefaults {
  public:
    explicit RadioData(std::shared_ptr<RadioContext> context);

    void notifyDataCallsChanged(const std::vector<modem::DataCall>& calls);

  protected:
    void onResponseFunctionsChanged() override;

    ::ndk::ScopedAStatus getDataCallList(int32_t serial) override;
    ::ndk::ScopedAStatus setupDataCall(
            int32_t serial, aidlradio::AccessNetwork accessNetwork,
            const aidldata::DataProfileInfo& dataProfileInfo, bool roamingAllowed,
            aidldata::DataRequestReason reason,
            const std::vector<aidldata::LinkAddress>& addresses,
            const std::vector<std::string>& dnses, int32_t pduSessionId,
            const std::optional<aidldata::SliceInfo>& sliceInfo,
            bool matchAllRuleAllowed) override;
    ::ndk::ScopedAStatus deactivateDataCall(int32_t serial, int32_t cid,
                                            aidldata::DataRequestReason reason) override;
    ::ndk::ScopedAStatus setInitialAttachApn(
            int32_t serial,
            const std::optional<aidldata::DataProfileInfo>& dataProfileInfo) override;
    ::ndk::ScopedAStatus setDataProfile(
            int32_t serial, const std::vector<aidldata::DataProfileInfo>& profiles) override;
    ::ndk::ScopedAStatus setDataAllowed(int32_t serial, bool allow) override;
    ::ndk::ScopedAStatus setUserDataEnabled(int32_t serial, bool enabled) override;
    ::ndk::ScopedAStatus setUserDataRoamingEnabled(int32_t serial, bool enabled) override;
    ::ndk::ScopedAStatus allocatePduSessionId(int32_t serial) override;
    ::ndk::ScopedAStatus releasePduSessionId(int32_t serial, int32_t id) override;
    ::ndk::ScopedAStatus setDataThrottling(
            int32_t serial, aidldata::DataThrottlingAction dataThrottlingAction,
            int64_t completionDurationMillis) override;
    ::ndk::ScopedAStatus notifyImsDataNetwork(
            int32_t serial, const aidldata::ImsDataNetworkInfo& info) override;
    ::ndk::ScopedAStatus startHandover(int32_t serial, int32_t callId) override;
    ::ndk::ScopedAStatus cancelHandover(int32_t serial, int32_t callId) override;
    ::ndk::ScopedAStatus getSlicingConfig(int32_t serial) override;
    ::ndk::ScopedAStatus startKeepalive(
            int32_t serial, const aidldata::KeepaliveRequest& keepalive) override;
    ::ndk::ScopedAStatus stopKeepalive(int32_t serial, int32_t sessionHandle) override;

  private:
    std::shared_ptr<RadioContext> mCtx;
};

class RadioMessaging : public RadioMessagingDefaults {
  public:
    explicit RadioMessaging(std::shared_ptr<RadioContext> context);

    void notifyNewSms(const std::string& pduHex);
    void notifyNewSmsOnSim(int index);
    void notifySmsStatusReport(const std::string& pduHex);

  protected:
    void onResponseFunctionsChanged() override;

    ::ndk::ScopedAStatus sendSms(int32_t serial,
                                 const aidlmessaging::GsmSmsMessage& message) override;
    ::ndk::ScopedAStatus sendSmsExpectMore(
            int32_t serial, const aidlmessaging::GsmSmsMessage& message) override;
    ::ndk::ScopedAStatus writeSmsToSim(int32_t serial,
                                       const aidlmessaging::SmsWriteArgs& smsWriteArgs) override;
    ::ndk::ScopedAStatus deleteSmsOnSim(int32_t serial, int32_t index) override;
    ::ndk::ScopedAStatus getSmscAddress(int32_t serial) override;
    ::ndk::ScopedAStatus setSmscAddress(int32_t serial, const std::string& smsc) override;
    ::ndk::ScopedAStatus setGsmBroadcastConfig(
            int32_t serial,
            const std::vector<aidlmessaging::GsmBroadcastSmsConfigInfo>& configInfo) override;
    ::ndk::ScopedAStatus getGsmBroadcastConfig(int32_t serial) override;
    ::ndk::ScopedAStatus setGsmBroadcastActivation(int32_t serial, bool activate) override;
    ::ndk::ScopedAStatus reportSmsMemoryStatus(int32_t serial, bool available) override;
    ::ndk::ScopedAStatus acknowledgeIncomingGsmSmsWithPdu(int32_t serial, bool success,
                                                          const std::string& ackPdu) override;
    ::ndk::ScopedAStatus acknowledgeLastIncomingGsmSms(
            int32_t serial, bool success,
            aidlmessaging::SmsAcknowledgeFailCause cause) override;

  private:
    std::shared_ptr<RadioContext> mCtx;
};

class RadioConfig : public RadioConfigDefaults {
  public:
    explicit RadioConfig(std::shared_ptr<RadioContext> context);

    void notifySimSlotsChanged();

  protected:
    void onResponseFunctionsChanged() override;

    ::ndk::ScopedAStatus getHalDeviceCapabilities(int32_t serial) override;
    ::ndk::ScopedAStatus getNumOfLiveModems(int32_t serial) override;
    ::ndk::ScopedAStatus getPhoneCapability(int32_t serial) override;
    ::ndk::ScopedAStatus getSimSlotsStatus(int32_t serial) override;
    ::ndk::ScopedAStatus setSimSlotsMapping(
            int32_t serial, const std::vector<aidlconfig::SlotPortMapping>& slotMap) override;
    ::ndk::ScopedAStatus setPreferredDataModem(int32_t serial, int8_t modemId) override;
    ::ndk::ScopedAStatus setNumOfLiveModems(int32_t serial, int8_t numOfLiveModems) override;
    ::ndk::ScopedAStatus getSimultaneousCallingSupport(int32_t serial) override;
    ::ndk::ScopedAStatus getSimTypeInfo(int32_t serial) override;
    ::ndk::ScopedAStatus setSimType(
            int32_t serial, const std::vector<aidlconfig::SimType>& simTypes) override;
    ::ndk::ScopedAStatus rebootModem(int32_t serial) override;

  private:
    std::shared_ptr<RadioContext> mCtx;
};

}  // namespace radio
}  // namespace quectel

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

#include "common/Config.h"
#include "common/Executor.h"
#include "modem/ModemBackend.h"

namespace quectel {
namespace radio {

class RadioModem;
class RadioNetwork;
class RadioSim;
class RadioVoice;
class RadioData;
class RadioMessaging;
class RadioConfig;

// Process-wide glue: owns the backend and the serialized AT worker, and fans
// modem URCs out to the matching AIDL indication interfaces.
class RadioContext : public modem::ModemEvents {
  public:
    explicit RadioContext(Config config);
    ~RadioContext() override;

    bool start();
    void stop();

    void post(std::function<void()> task);
    modem::ModemBackend* backend() { return mBackend.get(); }
    bool ready() const;
    const Config& config() const { return mConfig; }

    void setHals(RadioModem* modem, RadioNetwork* network, RadioSim* sim, RadioVoice* voice,
                 RadioData* data, RadioMessaging* messaging, RadioConfig* config);

    void onRadioStateChanged(bool on) override;
    void onSimStatusChanged() override;
    void onRegistrationChanged(bool dataDomain) override;
    void onSignalStrengthChanged(const modem::SignalStrength& signal) override;
    void onCallStateChanged() override;
    void onIncomingCall() override;
    void onDataCallsChanged(const std::vector<modem::DataCall>& calls) override;
    void onNewSms(const std::string& pduHex) override;
    void onNewSmsOnSim(int index) override;
    void onSmsStatusReport(const std::string& pduHex) override;
    void onUssd(const modem::UssdMessage& message) override;
    void onModemReset() override;

  private:
    Config mConfig;
    std::unique_ptr<modem::ModemBackend> mBackend;
    Executor mExecutor;

    RadioModem* mModem = nullptr;
    RadioNetwork* mNetwork = nullptr;
    RadioSim* mSim = nullptr;
    RadioVoice* mVoice = nullptr;
    RadioData* mData = nullptr;
    RadioMessaging* mMessaging = nullptr;
    RadioConfig* mConfigHal = nullptr;
};

}  // namespace radio
}  // namespace quectel

/*
 * Copyright (C) 2026 Valentin Liu
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 */

#include "hal/RadioContext.h"

#include "common/Log.h"
#include "hal/RadioHals.h"

namespace quectel {
namespace radio {

RadioContext::RadioContext(Config config)
        : mConfig(std::move(config)),
          mBackend(modem::createModemBackend(mConfig)) {
    mBackend->setEvents(this);
    mBackend->setWorkPoster([this](std::function<void()> task) { post(std::move(task)); });
}

RadioContext::~RadioContext() { stop(); }

bool RadioContext::start() { return mBackend->start(); }

void RadioContext::stop() {
    mExecutor.stop();
    mBackend->stop();
}

void RadioContext::post(std::function<void()> task) {
    mExecutor.post(std::move(task));
}

bool RadioContext::ready() const { return mBackend && mBackend->isReady(); }

void RadioContext::setHals(RadioModem* modem, RadioNetwork* network, RadioSim* sim,
                           RadioVoice* voice, RadioData* data, RadioMessaging* messaging,
                           RadioConfig* config) {
    mModem = modem;
    mNetwork = network;
    mSim = sim;
    mVoice = voice;
    mData = data;
    mMessaging = messaging;
    mConfigHal = config;
}

void RadioContext::onRadioStateChanged(bool on) {
    if (mModem) mModem->notifyRadioState(on);
}

void RadioContext::onSimStatusChanged() {
    if (mSim) mSim->notifySimStatusChanged();
    if (mConfigHal) mConfigHal->notifySimSlotsChanged();
}

void RadioContext::onRegistrationChanged(bool dataDomain) {
    if (mNetwork) mNetwork->notifyRegistrationChanged(dataDomain);
}

void RadioContext::onSignalStrengthChanged(const modem::SignalStrength& signal) {
    if (mNetwork) mNetwork->notifySignalStrength(signal);
}

void RadioContext::onCallStateChanged() {
    if (mVoice) mVoice->notifyCallStateChanged();
}

void RadioContext::onIncomingCall() {
    if (mVoice) mVoice->notifyIncomingCall();
}

void RadioContext::onDataCallsChanged(const std::vector<modem::DataCall>& calls) {
    if (mData) mData->notifyDataCallsChanged(calls);
}

void RadioContext::onNewSms(const std::string& pduHex) {
    if (mMessaging) mMessaging->notifyNewSms(pduHex);
}

void RadioContext::onNewSmsOnSim(int index) {
    if (mMessaging) mMessaging->notifyNewSmsOnSim(index);
}

void RadioContext::onSmsStatusReport(const std::string& pduHex) {
    if (mMessaging) mMessaging->notifySmsStatusReport(pduHex);
}

void RadioContext::onUssd(const modem::UssdMessage& message) {
    if (mVoice) mVoice->notifyUssd(message);
}

void RadioContext::onModemReset() {
    if (mModem) mModem->notifyRadioState(false);
}

}  // namespace radio
}  // namespace quectel

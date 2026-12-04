/*
 * Copyright (C) 2026 Valentin Liu
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 */

#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>

#include <memory>
#include <string>
#include <vector>

#include "common/Config.h"
#include "common/Log.h"
#include "hal/RadioContext.h"
#include "hal/RadioHals.h"

namespace {

using namespace quectel::radio;
using quectel::Config;
using quectel::loadConfig;

std::vector<std::shared_ptr<ndk::ICInterface>> gPublished;

template <typename T>
bool publish(const std::shared_ptr<T>& hal, const std::string& instance) {
    const std::string name = std::string(T::descriptor) + "/" + instance;
    const binder_status_t status = AServiceManager_addService(hal->asBinder().get(), name.c_str());
    if (status != STATUS_OK) {
        QLOGE("failed to register %s (status=%d)", name.c_str(), status);
        return false;
    }
    QLOGI("registered %s", name.c_str());
    gPublished.push_back(hal);
    return true;
}

}  // namespace

int main() {
    android::base::InitLogging(nullptr, android::base::LogdLogger(android::base::RADIO));
    android::base::SetDefaultTag("QuectelRadio");

    Config config = loadConfig();
    auto context = std::make_shared<RadioContext>(config);

    auto modem = ndk::SharedRefBase::make<RadioModem>(context);
    auto network = ndk::SharedRefBase::make<RadioNetwork>(context);
    auto sim = ndk::SharedRefBase::make<RadioSim>(context);
    auto voice = ndk::SharedRefBase::make<RadioVoice>(context);
    auto data = ndk::SharedRefBase::make<RadioData>(context);
    auto messaging = ndk::SharedRefBase::make<RadioMessaging>(context);
    auto radioConfig = ndk::SharedRefBase::make<RadioConfig>(context);

    context->setHals(modem.get(), network.get(), sim.get(), voice.get(), data.get(),
                     messaging.get(), radioConfig.get());

    ABinderProcess_setThreadPoolMaxThreadCount(4);
    ABinderProcess_startThreadPool();

    if (!publish(modem, "slot1") || !publish(network, "slot1") || !publish(sim, "slot1") ||
        !publish(voice, "slot1") || !publish(data, "slot1") ||
        !publish(messaging, "slot1") || !publish(radioConfig, "default")) {
        return 1;
    }

    if (!context->start()) {
        QLOGE("failed to start modem backend");
        context->stop();
        return 1;
    }

    QLOGI("Quectel radio HAL running");
    ABinderProcess_joinThreadPool();
    context->stop();
    return 0;
}

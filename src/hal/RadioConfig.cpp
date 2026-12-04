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

#include <algorithm>

#include "common/Log.h"

namespace quectel {
namespace radio {
namespace {

using ::ndk::ScopedAStatus;

std::vector<aidlconfig::SimSlotStatus> buildSlotStatuses(modem::ModemBackend* backend,
                                                       int configuredSlots) {
    auto sim = backend->getSimStatus();
    size_t count = sim.slotCardStatus.empty() ? static_cast<size_t>(std::max(1, configuredSlots))
                                             : sim.slotCardStatus.size();
    std::vector<aidlconfig::SimSlotStatus> slots;
    for (size_t i = 0; i < count; ++i) {
        aidlconfig::SimSlotStatus slot;
        int raw = i < sim.slotCardStatus.size() ? sim.slotCardStatus[i] : -1;
        if (raw < 0 && i == 0) {
            switch (sim.cardState) {
                case modem::SimCardState::PRESENT: raw = 2; break;
                case modem::SimCardState::ABSENT: raw = 1; break;
                default: raw = 0; break;
            }
        }
        if (raw == 2) {
            slot.cardState = aidlsim::CardStatus::STATE_PRESENT;
        } else if (raw == 1) {
            slot.cardState = aidlsim::CardStatus::STATE_ABSENT;
        } else {
            slot.cardState = aidlsim::CardStatus::STATE_ERROR;
        }
        if (i == 0) {
            slot.atr = sim.atr;
            slot.eid = sim.eid;
        }
        aidlconfig::SimPortInfo port;
        port.iccId = i == 0 ? sim.iccid : "";
        port.logicalSlotId = static_cast<int>(i);
        port.portActive = i < sim.slotActive.size() ? sim.slotActive[i] : true;
        slot.portInfo.push_back(std::move(port));
        slot.supportedMepMode = aidlconfig::MultipleEnabledProfilesMode::NONE;
        slots.push_back(std::move(slot));
    }
    return slots;
}

}  // namespace

RadioConfig::RadioConfig(std::shared_ptr<RadioContext> context) : mCtx(std::move(context)) {}

void RadioConfig::onResponseFunctionsChanged() {}

void RadioConfig::notifySimSlotsChanged() {
    mCtx->post([this] {
        auto ind = indication();
        if (!ind || !mCtx->ready()) return;
        auto slots = buildSlotStatuses(mCtx->backend(), mCtx->config().simSlotCount);
        ind->simSlotsStatusChanged(aidlradio::RadioIndicationType::UNSOLICITED, slots);
    });
}

ScopedAStatus RadioConfig::getHalDeviceCapabilities(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->getHalDeviceCapabilitiesResponse(makeResponseInfo(serial), false);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioConfig::getNumOfLiveModems(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->getNumOfLiveModemsResponse(makeResponseInfo(serial), 1);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioConfig::getPhoneCapability(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        aidlconfig::PhoneCapability capability;
        capability.maxActiveData = 1;
        capability.maxActiveInternetData = 1;
        capability.isInternetLingeringSupported = false;
        capability.logicalModemIds = {0};
        capability.maxActiveVoice = 1;
        r->getPhoneCapabilityResponse(makeResponseInfo(serial), capability);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioConfig::getSimSlotsStatus(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->getSimSlotsStatusResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE), {});
            return;
        }
        r->getSimSlotsStatusResponse(makeResponseInfo(serial),
                                     buildSlotStatuses(mCtx->backend(), mCtx->config().simSlotCount));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioConfig::setSimSlotsMapping(
        int32_t serial, const std::vector<aidlconfig::SlotPortMapping>& /*slotMap*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->setSimSlotsMappingResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioConfig::setPreferredDataModem(int32_t serial, int8_t /*modemId*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->setPreferredDataModemResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioConfig::setNumOfLiveModems(int32_t serial, int8_t /*numOfLiveModems*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->setNumOfLiveModemsResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioConfig::getSimultaneousCallingSupport(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->getSimultaneousCallingSupportResponse(makeResponseInfo(serial), {0});
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioConfig::getSimTypeInfo(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        std::vector<aidlconfig::SimTypeInfo> info;
        aidlconfig::SimTypeInfo physical;
        physical.currentSimType = aidlconfig::SimType::PHYSICAL;
        physical.supportedSimTypes = static_cast<int>(aidlconfig::SimType::PHYSICAL);
        info.push_back(physical);
        r->getSimTypeInfoResponse(makeResponseInfo(serial), info);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioConfig::setSimType(int32_t serial,
                                      const std::vector<aidlconfig::SimType>& /*simTypes*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->setSimTypeResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioConfig::rebootModem(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->rebootModemResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

}  // namespace radio
}  // namespace quectel

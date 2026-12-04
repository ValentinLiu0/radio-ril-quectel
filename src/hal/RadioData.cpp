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

#include <atomic>

#include "common/Log.h"

namespace quectel {
namespace radio {
namespace {

using ::ndk::ScopedAStatus;

int toModemProtocol(aidldata::PdpProtocolType type) {
    switch (type) {
        case aidldata::PdpProtocolType::IP: return 1;
        case aidldata::PdpProtocolType::IPV6: return 2;
        case aidldata::PdpProtocolType::IPV4V6: return 3;
        default: return 1;
    }
}

modem::DataProfile toDataProfile(const aidldata::DataProfileInfo& info) {
    modem::DataProfile profile;
    profile.cid = info.profileId > 0 ? info.profileId : 1;
    profile.apn = info.apn;
    profile.user = info.user;
    profile.password = info.password;
    profile.protocol = toModemProtocol(info.protocol);
    profile.authType = static_cast<int>(info.authType);
    return profile;
}

aidldata::SetupDataCallResult toSetupResult(const modem::DataCall& call) {
    aidldata::SetupDataCallResult result;
    result.cause = aidldata::DataCallFailCause::NONE;
    result.suggestedRetryTime = aidlradio::RadioConst::VALUE_UNAVAILABLE_LONG;
    result.cid = call.cid;
    result.active = call.active ? aidldata::SetupDataCallResult::DATA_CONNECTION_STATUS_ACTIVE
                                : aidldata::SetupDataCallResult::DATA_CONNECTION_STATUS_INACTIVE;
    result.type = call.type == "IPV6"
                          ? aidldata::PdpProtocolType::IPV6
                          : (call.type == "IPV4V6" ? aidldata::PdpProtocolType::IPV4V6
                                                   : aidldata::PdpProtocolType::IP);
    result.ifname = call.ifname;
    if (!call.ipv4.empty()) {
        aidldata::LinkAddress address;
        address.address = call.ipv4 + "/" + std::to_string(call.prefixLength);
        address.addressProperties = aidldata::LinkAddress::ADDRESS_PROPERTY_NONE;
        address.deprecationTime = aidlradio::RadioConst::VALUE_UNAVAILABLE_LONG;
        address.expirationTime = aidlradio::RadioConst::VALUE_UNAVAILABLE_LONG;
        result.addresses.push_back(std::move(address));
    }
    if (!call.dns1.empty()) result.dnses.push_back(call.dns1);
    if (!call.dns2.empty()) result.dnses.push_back(call.dns2);
    if (!call.gateway.empty()) result.gateways.push_back(call.gateway);
    result.mtuV4 = call.mtu;
    result.mtuV6 = 0;
    result.handoverFailureMode = aidldata::SetupDataCallResult::HANDOVER_FAILURE_MODE_LEGACY;
    result.pduSessionId = 0;
    result.sliceInfo = std::nullopt;
    return result;
}

std::atomic<int> gNextPduSessionId{1};

}  // namespace

RadioData::RadioData(std::shared_ptr<RadioContext> context) : mCtx(std::move(context)) {}

void RadioData::onResponseFunctionsChanged() {}

void RadioData::notifyDataCallsChanged(const std::vector<modem::DataCall>& calls) {
    auto ind = indication();
    if (!ind) return;
    std::vector<aidldata::SetupDataCallResult> result;
    for (const auto& call : calls) {
        if (call.active) result.push_back(toSetupResult(call));
    }
    ind->dataCallListChanged(aidlradio::RadioIndicationType::UNSOLICITED, result);
}

ScopedAStatus RadioData::getDataCallList(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        std::vector<aidldata::SetupDataCallResult> result;
        if (mCtx->ready()) {
            for (const auto& call : mCtx->backend()->getDataCalls()) {
                if (call.active) result.push_back(toSetupResult(call));
            }
        }
        r->getDataCallListResponse(makeResponseInfo(serial), result);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::setupDataCall(
        int32_t serial, aidlradio::AccessNetwork /*accessNetwork*/,
        const aidldata::DataProfileInfo& dataProfileInfo, bool /*roamingAllowed*/,
        aidldata::DataRequestReason /*reason*/,
        const std::vector<aidldata::LinkAddress>& /*addresses*/,
        const std::vector<std::string>& /*dnses*/, int32_t /*pduSessionId*/,
        const std::optional<aidldata::SliceInfo>& /*sliceInfo*/, bool /*matchAllRuleAllowed*/) {
    mCtx->post([this, serial, dataProfileInfo] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->setupDataCallResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE), {});
            return;
        }
        auto call = mCtx->backend()->setupDataCall(toDataProfile(dataProfileInfo));
        if (!call) {
            r->setupDataCallResponse(makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR), {});
            return;
        }
        r->setupDataCallResponse(makeResponseInfo(serial), toSetupResult(*call));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::deactivateDataCall(int32_t serial, int32_t cid,
                                            aidldata::DataRequestReason /*reason*/) {
    mCtx->post([this, serial, cid] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready() || !mCtx->backend()->deactivateDataCall(cid)) {
            r->deactivateDataCallResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR));
            return;
        }
        r->deactivateDataCallResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::setInitialAttachApn(
        int32_t serial, const std::optional<aidldata::DataProfileInfo>& dataProfileInfo) {
    mCtx->post([this, serial, dataProfileInfo] {
        auto r = response();
        if (!r) return;
        if (dataProfileInfo && mCtx->ready()) {
            mCtx->backend()->setInitialAttachApn(toDataProfile(*dataProfileInfo));
        }
        r->setInitialAttachApnResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::setDataProfile(
        int32_t serial, const std::vector<aidldata::DataProfileInfo>& profiles) {
    mCtx->post([this, serial, profiles] {
        auto r = response();
        if (!r) return;
        if (mCtx->ready()) {
            std::vector<modem::DataProfile> converted;
            for (const auto& profile : profiles) converted.push_back(toDataProfile(profile));
            mCtx->backend()->setDataProfile(converted);
        }
        r->setDataProfileResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::setDataAllowed(int32_t serial, bool allow) {
    mCtx->post([this, serial, allow] {
        auto r = response();
        if (!r) return;
        mCtx->backend()->setDataAllowed(allow);
        r->setDataAllowedResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::setUserDataEnabled(int32_t serial, bool enabled) {
    mCtx->post([this, serial, enabled] {
        auto r = response();
        if (!r) return;
        mCtx->backend()->setUserDataEnabled(enabled);
        r->setUserDataEnabledResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::setUserDataRoamingEnabled(int32_t serial, bool enabled) {
    mCtx->post([this, serial, enabled] {
        auto r = response();
        if (!r) return;
        mCtx->backend()->setUserDataRoamingEnabled(enabled);
        r->setUserDataRoamingEnabledResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::allocatePduSessionId(int32_t serial) {
    const int id = gNextPduSessionId.fetch_add(1);
    mCtx->post([this, serial, id] {
        auto r = response();
        if (r) r->allocatePduSessionIdResponse(makeResponseInfo(serial), id);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::releasePduSessionId(int32_t serial, int32_t /*id*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->releasePduSessionIdResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::setDataThrottling(
        int32_t serial, aidldata::DataThrottlingAction /*dataThrottlingAction*/,
        int64_t /*completionDurationMillis*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->setDataThrottlingResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::notifyImsDataNetwork(
        int32_t serial, const aidldata::ImsDataNetworkInfo& /*info*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->notifyImsDataNetworkResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::startHandover(int32_t serial, int32_t /*callId*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->startHandoverResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::cancelHandover(int32_t serial, int32_t /*callId*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->cancelHandoverResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::getSlicingConfig(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        aidldata::SlicingConfig config;
        r->getSlicingConfigResponse(makeResponseInfo(serial), config);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::startKeepalive(int32_t serial,
                                        const aidldata::KeepaliveRequest& /*keepalive*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) {
            r->startKeepaliveResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::REQUEST_NOT_SUPPORTED), {});
        }
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioData::stopKeepalive(int32_t serial, int32_t /*sessionHandle*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) {
            r->stopKeepaliveResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::REQUEST_NOT_SUPPORTED));
        }
    });
    return ScopedAStatus::ok();
}

}  // namespace radio
}  // namespace quectel

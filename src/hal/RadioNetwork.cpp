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

#include "common/Log.h"

namespace quectel {
namespace radio {
namespace {

using ::ndk::ScopedAStatus;
using modem::Rat;

constexpr int kUnavailable = aidlradio::RadioConst::VALUE_UNAVAILABLE;

aidlradio::RadioTechnology toRadioTechnology(Rat rat) {
    switch (rat) {
        case Rat::GSM: return aidlradio::RadioTechnology::GSM;
        case Rat::GPRS: return aidlradio::RadioTechnology::GPRS;
        case Rat::EDGE: return aidlradio::RadioTechnology::EDGE;
        case Rat::UMTS: return aidlradio::RadioTechnology::UMTS;
        case Rat::HSDPA: return aidlradio::RadioTechnology::HSDPA;
        case Rat::HSUPA: return aidlradio::RadioTechnology::HSUPA;
        case Rat::HSPA: return aidlradio::RadioTechnology::HSPA;
        case Rat::LTE: return aidlradio::RadioTechnology::LTE;
        case Rat::NR: return aidlradio::RadioTechnology::NR;
        default: return aidlradio::RadioTechnology::UNKNOWN;
    }
}

aidlnetwork::RegState toRegState(modem::Registration::State state) {
    using aidlnetwork::RegState;
    switch (state) {
        case modem::Registration::State::HOME: return RegState::REG_HOME;
        case modem::Registration::State::SEARCHING: return RegState::NOT_REG_MT_SEARCHING_OP;
        case modem::Registration::State::DENIED: return RegState::REG_DENIED;
        case modem::Registration::State::ROAMING: return RegState::REG_ROAMING;
        case modem::Registration::State::NOT_REGISTERED:
            return RegState::NOT_REG_MT_NOT_SEARCHING_OP;
        default: return RegState::UNKNOWN;
    }
}

aidlnetwork::OperatorInfo toOperatorInfo(const modem::Operator& op, int status) {
    aidlnetwork::OperatorInfo info;
    info.alphaLong = op.longName;
    info.alphaShort = op.shortName;
    info.operatorNumeric = op.numeric;
    info.status = status;
    return info;
}

aidlnetwork::CellIdentity toCellIdentity(const modem::Cell& cell) {
    using aidlnetwork::CellIdentity;
    const int U = kUnavailable;
    switch (cell.rat) {
        case Rat::GSM:
        case Rat::GPRS:
        case Rat::EDGE: {
            aidlnetwork::CellIdentityGsm id;
            id.mcc = cell.mcc;
            id.mnc = cell.mnc;
            id.lac = cell.lac >= 0 ? cell.lac : U;
            id.cid = cell.cid >= 0 ? cell.cid : U;
            id.arfcn = cell.arfcn >= 0 ? cell.arfcn : 0;
            id.bsic = 0;
            id.operatorNames = toOperatorInfo(cell.op, aidlnetwork::OperatorInfo::STATUS_CURRENT);
            return CellIdentity::make<CellIdentity::gsm>(id);
        }
        case Rat::UMTS:
        case Rat::HSDPA:
        case Rat::HSUPA:
        case Rat::HSPA: {
            aidlnetwork::CellIdentityWcdma id;
            id.mcc = cell.mcc;
            id.mnc = cell.mnc;
            id.lac = cell.lac >= 0 ? cell.lac : U;
            id.cid = cell.cid >= 0 ? cell.cid : U;
            id.psc = cell.psc >= 0 ? cell.psc : U;
            id.uarfcn = cell.arfcn >= 0 ? cell.arfcn : 0;
            id.operatorNames = toOperatorInfo(cell.op, aidlnetwork::OperatorInfo::STATUS_CURRENT);
            return CellIdentity::make<CellIdentity::wcdma>(id);
        }
        case Rat::LTE: {
            aidlnetwork::CellIdentityLte id;
            id.mcc = cell.mcc;
            id.mnc = cell.mnc;
            id.ci = cell.cid >= 0 ? cell.cid : U;
            id.pci = cell.pci >= 0 ? cell.pci : 0;
            id.tac = cell.tac >= 0 ? cell.tac : U;
            id.earfcn = cell.arfcn >= 0 ? cell.arfcn : 0;
            id.bandwidth = 10000;
            id.operatorNames = toOperatorInfo(cell.op, aidlnetwork::OperatorInfo::STATUS_CURRENT);
            return CellIdentity::make<CellIdentity::lte>(id);
        }
        case Rat::NR: {
            aidlnetwork::CellIdentityNr id;
            id.mcc = cell.mcc;
            id.mnc = cell.mnc;
            id.nci = cell.cid >= 0 ? cell.cid : kUnavailable;
            id.pci = cell.pci >= 0 ? cell.pci : 0;
            id.tac = cell.tac >= 0 ? cell.tac : U;
            id.nrarfcn = cell.arfcn >= 0 ? cell.arfcn : 0;
            id.operatorNames = toOperatorInfo(cell.op, aidlnetwork::OperatorInfo::STATUS_CURRENT);
            return CellIdentity::make<CellIdentity::nr>(id);
        }
        default: return aidlnetwork::CellIdentity::make<aidlnetwork::CellIdentity::noinit>(false);
    }
}

aidlnetwork::CellInfo toCellInfo(const modem::Cell& cell, bool registered) {
    using aidlnetwork::CellInfoRatSpecificInfo;
    const int U = kUnavailable;
    aidlnetwork::CellInfo info;
    info.registered = registered;
    info.connectionStatus = registered ? aidlnetwork::CellConnectionStatus::PRIMARY_SERVING
                                        : aidlnetwork::CellConnectionStatus::NONE;
    switch (cell.rat) {
        case Rat::LTE: {
            aidlnetwork::CellInfoLte lte;
            lte.cellIdentityLte = toCellIdentity(cell).get<aidlnetwork::CellIdentity::lte>();
            lte.signalStrengthLte.signalStrength = 0;
            lte.signalStrengthLte.rsrp = cell.rsrp != INT_MAX ? cell.rsrp : U;
            lte.signalStrengthLte.rsrq = cell.rsrq != INT_MAX ? cell.rsrq : U;
            lte.signalStrengthLte.rssnr = cell.sinr != INT_MAX ? cell.sinr : U;
            lte.signalStrengthLte.cqi = U;
            lte.signalStrengthLte.timingAdvance = U;
            lte.signalStrengthLte.cqiTableIndex = U;
            info.ratSpecificInfo = CellInfoRatSpecificInfo::make<CellInfoRatSpecificInfo::lte>(lte);
            break;
        }
        case Rat::GSM:
        case Rat::GPRS:
        case Rat::EDGE: {
            aidlnetwork::CellInfoGsm gsm;
            gsm.cellIdentityGsm = toCellIdentity(cell).get<aidlnetwork::CellIdentity::gsm>();
            gsm.signalStrengthGsm.signalStrength = cell.rssi != INT_MAX ? cell.rssi : U;
            gsm.signalStrengthGsm.bitErrorRate = U;
            gsm.signalStrengthGsm.timingAdvance = U;
            info.ratSpecificInfo = CellInfoRatSpecificInfo::make<CellInfoRatSpecificInfo::gsm>(gsm);
            break;
        }
        case Rat::UMTS:
        case Rat::HSDPA:
        case Rat::HSUPA:
        case Rat::HSPA: {
            aidlnetwork::CellInfoWcdma wcdma;
            wcdma.cellIdentityWcdma = toCellIdentity(cell).get<aidlnetwork::CellIdentity::wcdma>();
            wcdma.signalStrengthWcdma.signalStrength = cell.rssi != INT_MAX ? cell.rssi : U;
            wcdma.signalStrengthWcdma.bitErrorRate = U;
            wcdma.signalStrengthWcdma.rscp = cell.rsrp != INT_MAX ? cell.rsrp : U;
            wcdma.signalStrengthWcdma.ecno = cell.rsrq != INT_MAX ? cell.rsrq : U;
            info.ratSpecificInfo =
                    CellInfoRatSpecificInfo::make<CellInfoRatSpecificInfo::wcdma>(wcdma);
            break;
        }
        default: {
            aidlnetwork::CellInfoGsm gsm;
            gsm.cellIdentityGsm.mcc = cell.mcc;
            gsm.cellIdentityGsm.mnc = cell.mnc;
            gsm.cellIdentityGsm.lac = U;
            gsm.cellIdentityGsm.cid = U;
            gsm.cellIdentityGsm.arfcn = 0;
            gsm.signalStrengthGsm.signalStrength = U;
            gsm.signalStrengthGsm.bitErrorRate = U;
            gsm.signalStrengthGsm.timingAdvance = U;
            info.ratSpecificInfo = CellInfoRatSpecificInfo::make<CellInfoRatSpecificInfo::gsm>(gsm);
            break;
        }
    }
    return info;
}

aidlnetwork::SignalStrength toSignalStrength(const modem::SignalStrength& signal) {
    using aidlnetwork::SignalStrength;
    const int U = kUnavailable;
    SignalStrength out;
    out.gsm.signalStrength = U;
    out.gsm.bitErrorRate = U;
    out.gsm.timingAdvance = U;
    out.lte.signalStrength = U;
    out.lte.rsrp = U;
    out.lte.rsrq = U;
    out.lte.rssnr = U;
    out.lte.cqi = U;
    out.lte.timingAdvance = U;
    out.lte.cqiTableIndex = U;
    out.wcdma.signalStrength = U;
    out.wcdma.bitErrorRate = U;
    out.wcdma.rscp = U;
    out.wcdma.ecno = U;
    out.nr.ssRsrp = U;
    out.nr.ssRsrq = U;
    out.nr.ssSinr = U;
    out.nr.csiRsrp = U;
    out.nr.csiRsrq = U;
    out.nr.csiSinr = U;
    out.nr.csiCqiTableIndex = U;
    out.nr.timingAdvance = U;

    switch (signal.rat) {
        case Rat::LTE:
            out.lte.signalStrength = signal.rssi >= 0 ? signal.rssi : U;
            out.lte.rsrp = signal.rsrp != INT_MAX ? signal.rsrp : U;
            out.lte.rsrq = signal.rsrq != INT_MAX ? signal.rsrq : U;
            out.lte.rssnr = signal.sinr != INT_MAX ? signal.sinr : U;
            break;
        case Rat::GSM:
        case Rat::GPRS:
        case Rat::EDGE:
            out.gsm.signalStrength = signal.rssi;
            out.gsm.bitErrorRate = signal.ber;
            break;
        case Rat::UMTS:
        case Rat::HSDPA:
        case Rat::HSUPA:
        case Rat::HSPA:
            out.wcdma.signalStrength = signal.rssi;
            out.wcdma.bitErrorRate = signal.ber;
            break;
        default:
            out.gsm.signalStrength = signal.rssi;
            out.gsm.bitErrorRate = signal.ber;
            break;
    }
    return out;
}

aidlnetwork::RegStateResult toRegStateResult(const modem::Registration& reg,
                                             const modem::Cell* cell) {
    aidlnetwork::RegStateResult result;
    result.regState = toRegState(reg.state);
    result.rat = toRadioTechnology(reg.rat);
    if (reg.rejectCause > 0) {
        result.reasonForDenial =
                static_cast<aidlnetwork::RegistrationFailCause>(reg.rejectCause);
    }
    result.registeredPlmn = reg.plmn;
    if (cell) result.cellIdentity = toCellIdentity(*cell);
    return result;
}

}  // namespace

RadioNetwork::RadioNetwork(std::shared_ptr<RadioContext> context) : mCtx(std::move(context)) {}

void RadioNetwork::onResponseFunctionsChanged() {}

void RadioNetwork::notifyRegistrationChanged(bool /*dataDomain*/) {
    auto ind = indication();
    if (!ind) return;
    ind->networkStateChanged(aidlradio::RadioIndicationType::UNSOLICITED);
}

void RadioNetwork::notifySignalStrength(const modem::SignalStrength& signal) {
    auto ind = indication();
    if (!ind) return;
    QLOGD("currentSignalStrength: rat=%s rssi=%d rsrp=%d", modem::ratName(signal.rat),
          signal.rssi, signal.rsrp);
    ind->currentSignalStrength(aidlradio::RadioIndicationType::UNSOLICITED,
                               toSignalStrength(signal));
}

ScopedAStatus RadioNetwork::getVoiceRegistrationState(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->getVoiceRegistrationStateResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE), {});
            return;
        }
        auto reg = mCtx->backend()->getRegistration(false);
        auto cells = mCtx->backend()->getCells();
        r->getVoiceRegistrationStateResponse(
                makeResponseInfo(serial), toRegStateResult(reg, cells.empty() ? nullptr : &cells[0]));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getDataRegistrationState(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->getDataRegistrationStateResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE), {});
            return;
        }
        auto reg = mCtx->backend()->getRegistration(true);
        auto cells = mCtx->backend()->getCells();
        r->getDataRegistrationStateResponse(
                makeResponseInfo(serial), toRegStateResult(reg, cells.empty() ? nullptr : &cells[0]));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getOperator(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->getOperatorResponse(makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE),
                                   "", "", "");
            return;
        }
        auto op = mCtx->backend()->getOperator();
        if (!op) {
            // Out of service / no SIM: an empty operator is a valid answer.
            r->getOperatorResponse(makeResponseInfo(serial), "", "", "");
            return;
        }
        r->getOperatorResponse(makeResponseInfo(serial), op->longName, op->shortName,
                               op->numeric);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getSignalStrength(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->getSignalStrengthResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE), {});
            return;
        }
        auto signal = mCtx->backend()->getSignalStrength();
        if (!signal) {
            r->getSignalStrengthResponse(makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR),
                                         {});
            return;
        }
        r->getSignalStrengthResponse(makeResponseInfo(serial), toSignalStrength(*signal));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getCellInfoList(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        std::vector<aidlnetwork::CellInfo> cells;
        if (mCtx->ready()) {
            auto reg = mCtx->backend()->getRegistration(true);
            const bool registered = reg.state == modem::Registration::State::HOME ||
                                    reg.state == modem::Registration::State::ROAMING;
            for (const auto& cell : mCtx->backend()->getCells()) {
                cells.push_back(toCellInfo(cell, registered));
            }
        }
        r->getCellInfoListResponse(makeResponseInfo(serial), cells);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getAvailableNetworks(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->getAvailableNetworksResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE), {});
            return;
        }
        std::vector<aidlnetwork::OperatorInfo> networks;
        for (const auto& op : mCtx->backend()->scanOperators(180000)) {
            networks.push_back(toOperatorInfo(op, aidlnetwork::OperatorInfo::STATUS_AVAILABLE));
        }
        r->getAvailableNetworksResponse(makeResponseInfo(serial), networks);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getNetworkSelectionMode(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        bool manual = mCtx->ready() && mCtx->backend()->isManualNetworkSelection();
        r->getNetworkSelectionModeResponse(makeResponseInfo(serial), manual);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setNetworkSelectionModeAutomatic(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready() || !mCtx->backend()->setAutomaticNetworkSelection()) {
            r->setNetworkSelectionModeAutomaticResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR));
            return;
        }
        r->setNetworkSelectionModeAutomaticResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setNetworkSelectionModeManual(int32_t serial,
                                                          const std::string& operatorNumeric,
                                                          aidlradio::AccessNetwork /*ran*/) {
    mCtx->post([this, serial, operatorNumeric] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready() || !mCtx->backend()->setNetworkSelection(operatorNumeric)) {
            r->setNetworkSelectionModeManualResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR));
            return;
        }
        r->setNetworkSelectionModeManualResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getVoiceRadioTechnology(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        Rat rat = mCtx->ready() ? mCtx->backend()->getVoiceRat() : Rat::UNKNOWN;
        r->getVoiceRadioTechnologyResponse(makeResponseInfo(serial), toRadioTechnology(rat));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getImsRegistrationState(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        r->getImsRegistrationStateResponse(makeResponseInfo(serial), false,
                                           aidlradio::RadioTechnologyFamily::THREE_GPP);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setSuppServiceNotifications(int32_t serial, bool enable) {
    mCtx->post([this, serial, enable] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready() || !mCtx->backend()->setSuppServiceNotifications(enable)) {
            r->setSuppServiceNotificationsResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR));
            return;
        }
        r->setSuppServiceNotificationsResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getAvailableBandModes(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        std::vector<aidlnetwork::RadioBandMode> modes{
                aidlnetwork::RadioBandMode::BAND_MODE_UNSPECIFIED};
        r->getAvailableBandModesResponse(makeResponseInfo(serial), modes);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setBandMode(int32_t serial, aidlnetwork::RadioBandMode /*mode*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        r->setBandModeResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getAllowedNetworkTypesBitmap(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        int bitmap = mCtx->ready() ? mCtx->backend()->getPreferredNetworkBitmap() : 0;
        r->getAllowedNetworkTypesBitmapResponse(makeResponseInfo(serial), bitmap);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setAllowedNetworkTypesBitmap(int32_t serial,
                                                         int32_t networkTypeBitmap) {
    mCtx->post([this, serial, networkTypeBitmap] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready() || !mCtx->backend()->setPreferredNetworkBitmap(networkTypeBitmap)) {
            r->setAllowedNetworkTypesBitmapResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR));
            return;
        }
        r->setAllowedNetworkTypesBitmapResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setUsageSetting(int32_t serial,
                                            aidlnetwork::UsageSetting usageSetting) {
    mCtx->post([this, serial, usageSetting] {
        auto r = response();
        if (!r) return;
        bool voiceCentric = usageSetting == aidlnetwork::UsageSetting::VOICE_CENTRIC;
        mCtx->backend()->setUsageSetting(voiceCentric);
        r->setUsageSettingResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getUsageSetting(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        bool voiceCentric = false;
        mCtx->backend()->getUsageSetting(&voiceCentric);
        r->getUsageSettingResponse(
                makeResponseInfo(serial),
                voiceCentric ? aidlnetwork::UsageSetting::VOICE_CENTRIC
                             : aidlnetwork::UsageSetting::DATA_CENTRIC);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setCellInfoListRate(int32_t serial, int32_t /*rate*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->setCellInfoListRateResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setIndicationFilter(int32_t serial, int32_t /*indicationFilter*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->setIndicationFilterResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setSignalStrengthReportingCriteria(
        int32_t serial, const std::vector<aidlnetwork::SignalThresholdInfo>& /*infos*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->setSignalStrengthReportingCriteriaResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setLinkCapacityReportingCriteria(
        int32_t serial, int32_t /*hysteresisMs*/, int32_t /*hysteresisDlKbps*/,
        int32_t /*hysteresisUlKbps*/, const std::vector<int32_t>& /*thresholdsDownlinkKbps*/,
        const std::vector<int32_t>& /*thresholdsUplinkKbps*/,
        aidlradio::AccessNetwork /*accessNetwork*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->setLinkCapacityReportingCriteriaResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::startNetworkScan(
        int32_t serial, const aidlnetwork::NetworkScanRequest& /*request*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready()) {
            r->startNetworkScanResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::RADIO_NOT_AVAILABLE));
            return;
        }
        r->startNetworkScanResponse(makeResponseInfo(serial));
        auto operators = mCtx->backend()->scanOperators(180000);
        auto ind = indication();
        if (ind) {
            aidlnetwork::NetworkScanResult result;
            result.status = aidlnetwork::NetworkScanResult::SCAN_STATUS_COMPLETE;
            result.error = aidlradio::RadioError::NONE;
            for (const auto& op : operators) {
                modem::Cell cell;
                cell.rat = Rat::GSM;
                cell.op = op;
                if (op.numeric.size() >= 5) {
                    cell.mcc = op.numeric.substr(0, 3);
                    cell.mnc = op.numeric.substr(3);
                }
                result.networkInfos.push_back(toCellInfo(cell, false));
            }
            ind->networkScanResult(aidlradio::RadioIndicationType::UNSOLICITED, result);
        }
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::stopNetworkScan(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->stopNetworkScanResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getSystemSelectionChannels(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) {
            r->getSystemSelectionChannelsResponse(makeResponseInfo(serial),
                                                  std::vector<aidlnetwork::RadioAccessSpecifier>{});
        }
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setSystemSelectionChannels(
        int32_t serial, bool /*specifyChannels*/,
        const std::vector<aidlnetwork::RadioAccessSpecifier>& /*specifiers*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->setSystemSelectionChannelsResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::supplyNetworkDepersonalization(int32_t serial,
                                                           const std::string& netPin) {
    mCtx->post([this, serial, netPin] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready() || !mCtx->backend()->supplyNetworkDepersonalization(netPin)) {
            r->supplyNetworkDepersonalizationResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR), 0);
            return;
        }
        r->supplyNetworkDepersonalizationResponse(makeResponseInfo(serial), 3);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setBarringPassword(int32_t serial, const std::string& facility,
                                               const std::string& oldPassword,
                                               const std::string& newPassword) {
    mCtx->post([this, serial, facility, oldPassword, newPassword] {
        auto r = response();
        if (!r) return;
        if (!mCtx->ready() ||
            !mCtx->backend()->setBarringPassword(facility, oldPassword, newPassword)) {
            r->setBarringPasswordResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::MODEM_ERR));
            return;
        }
        r->setBarringPasswordResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getBarringInfo(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (!r) return;
        auto cells = mCtx->ready() ? mCtx->backend()->getCells() : std::vector<modem::Cell>{};
        aidlnetwork::CellIdentity identity =
                cells.empty() ? aidlnetwork::CellIdentity::make<aidlnetwork::CellIdentity::noinit>(
                                        false)
                              : toCellIdentity(cells[0]);
        r->getBarringInfoResponse(makeResponseInfo(serial), identity,
                                  std::vector<aidlnetwork::BarringInfo>{});
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::isNrDualConnectivityEnabled(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->isNrDualConnectivityEnabledResponse(makeResponseInfo(serial), false);
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setNrDualConnectivityState(
        int32_t serial, aidlnetwork::NrDualConnectivityState /*state*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->setNrDualConnectivityStateResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setLocationUpdates(int32_t serial, bool /*enable*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) r->setLocationUpdatesResponse(makeResponseInfo(serial));
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::getCdmaRoamingPreference(int32_t serial) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) {
            r->getCdmaRoamingPreferenceResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::REQUEST_NOT_SUPPORTED),
                    aidlnetwork::CdmaRoamingType::HOME_NETWORK);
        }
    });
    return ScopedAStatus::ok();
}

ScopedAStatus RadioNetwork::setCdmaRoamingPreference(int32_t serial,
                                                     aidlnetwork::CdmaRoamingType /*type*/) {
    mCtx->post([this, serial] {
        auto r = response();
        if (r) {
            r->setCdmaRoamingPreferenceResponse(
                    makeErrorInfo(serial, aidlradio::RadioError::REQUEST_NOT_SUPPORTED));
        }
    });
    return ScopedAStatus::ok();
}

}  // namespace radio
}  // namespace quectel

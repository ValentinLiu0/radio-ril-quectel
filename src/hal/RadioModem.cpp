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

namespace quectel
{
namespace radio
{
namespace
{

using ::ndk::ScopedAStatus;

int
supportedRaf ()
{
	const int rats[] = {
		static_cast<int> (aidlradio::RadioTechnology::GPRS),
		static_cast<int> (aidlradio::RadioTechnology::EDGE),
		static_cast<int> (aidlradio::RadioTechnology::UMTS),
		static_cast<int> (aidlradio::RadioTechnology::HSDPA),
		static_cast<int> (aidlradio::RadioTechnology::HSUPA),
		static_cast<int> (aidlradio::RadioTechnology::HSPA),
		static_cast<int> (aidlradio::RadioTechnology::LTE),
		static_cast<int> (aidlradio::RadioTechnology::GSM),
	};
	int raf = 0;
	for (int rat : rats)
		raf |= 1 << rat;
	return raf;
}

} // namespace

RadioModem::RadioModem (std::shared_ptr<RadioContext> context)
	: mCtx (std::move (context))
{
}

void
RadioModem::onResponseFunctionsChanged ()
{
	auto ind = indication ();
	auto response = this->response ();
	(void)response;
	if (!ind)
		return;
	ind->rilConnected (aidlradio::RadioIndicationType::UNSOLICITED);
	ind->radioStateChanged (aidlradio::RadioIndicationType::UNSOLICITED,
				mCtx->backend ()->isRadioOn ()
					? aidlmodem::RadioState::ON
					: aidlmodem::RadioState::OFF);
}

void
RadioModem::notifyRadioState (bool on)
{
	auto ind = indication ();
	if (!ind)
		return;
	ind->radioStateChanged (aidlradio::RadioIndicationType::UNSOLICITED,
				on ? aidlmodem::RadioState::ON
				   : aidlmodem::RadioState::OFF);
}

ScopedAStatus
RadioModem::enableModem (int32_t serial, bool on)
{
	return setRadioPower (serial, on, false, false);
}

ScopedAStatus
RadioModem::getBasebandVersion (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ())
					{
						r->getBasebandVersionResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									RADIO_NOT_AVAILABLE),
							"");
						return;
					}
				auto version = mCtx->backend ()
						       ->getBasebandVersion ();
				if (!version)
					{
						r->getBasebandVersionResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									MODEM_ERR),
							"");
						return;
					}
				r->getBasebandVersionResponse (
					makeResponseInfo (serial), *version);
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioModem::getDeviceIdentity (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ())
					{
						r->getDeviceIdentityResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									RADIO_NOT_AVAILABLE),
							"", "", "", "");
						return;
					}
				auto imei = mCtx->backend ()->getImei ();
				auto imeisv = mCtx->backend ()->getImeisv ();
				r->getDeviceIdentityResponse (
					makeResponseInfo (serial),
					imei.value_or (""),
					imeisv.value_or (""), "", "");
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioModem::getImei (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ())
					{
						r->getImeiResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									RADIO_NOT_AVAILABLE),
							std::nullopt);
						return;
					}
				auto imei = mCtx->backend ()->getImei ();
				if (!imei)
					{
						r->getImeiResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									MODEM_ERR),
							std::nullopt);
						return;
					}
				aidlmodem::ImeiInfo info;
				info.type = aidlmodem::ImeiInfo::ImeiType::
					PRIMARY;
				info.imei = *imei;
				// Settings displays IMEI SV from ImeiInfo.svn.
				// Derive the SVN from the 16-digit IMEISV
				// rather than leaving it empty ("未知").
				auto imeisv = mCtx->backend ()->getImeisv ();
				info.svn = (imeisv && imeisv->size () >= 2)
						   ? imeisv->substr (
							     imeisv->size ()
							     - 2)
						   : std::string ("00");
				r->getImeiResponse (makeResponseInfo (serial),
						    info);
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioModem::getHardwareConfig (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				std::vector<aidlmodem::HardwareConfig> configs;

				aidlmodem::HardwareConfigModem modem;
				modem.rilModel = 0;
				modem.rat = static_cast<
					aidlradio::RadioTechnology> (
					supportedRaf ());
				modem.maxVoiceCalls = 1;
				modem.maxDataCalls = 1;
				modem.maxStandby = 1;

				aidlmodem::HardwareConfig modemConfig;
				modemConfig.type = aidlmodem::HardwareConfig::
					TYPE_MODEM;
				modemConfig.uuid = "com.quectel.lm1";
				modemConfig.state = aidlmodem::HardwareConfig::
					STATE_ENABLED;
				modemConfig.modem.push_back (modem);
				configs.push_back (std::move (modemConfig));

				aidlmodem::HardwareConfigSim sim;
				sim.modemUuid = "com.quectel.lm1";
				aidlmodem::HardwareConfig simConfig;
				simConfig.type
					= aidlmodem::HardwareConfig::TYPE_SIM;
				simConfig.uuid = "com.quectel.sim1";
				simConfig.state = aidlmodem::HardwareConfig::
					STATE_ENABLED;
				simConfig.sim.push_back (sim);
				configs.push_back (std::move (simConfig));

				r->getHardwareConfigResponse (
					makeResponseInfo (serial), configs);
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioModem::getModemActivityInfo (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				aidlmodem::ActivityStatsInfo info;
				info.sleepModeTimeMs = 0;
				info.idleModeTimeMs = 0;
				r->getModemActivityInfoResponse (
					makeResponseInfo (serial), info);
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioModem::getModemStackStatus (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				bool enabled
					= mCtx->ready ()
					  && mCtx->backend ()->isRadioOn ();
				r->getModemStackStatusResponse (
					makeResponseInfo (serial), enabled);
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioModem::getRadioCapability (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				aidlmodem::RadioCapability capability;
				capability.session = 1;
				capability.phase = aidlmodem::RadioCapability::
					PHASE_CONFIGURED;
				capability.raf = supportedRaf ();
				capability.logicalModemUuid
					= "com.quectel.lm1";
				capability.status = aidlmodem::
					RadioCapability::STATUS_NONE;
				r->getRadioCapabilityResponse (
					makeResponseInfo (serial), capability);
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioModem::setRadioCapability (int32_t serial,
				const aidlmodem::RadioCapability &capability)
{
	mCtx->post (
		[this, serial, capability]
			{
				auto r = response ();
				if (!r)
					return;
				aidlmodem::RadioCapability result = capability;
				result.status = aidlmodem::RadioCapability::
					STATUS_SUCCESS;
				if (result.phase
				    == aidlmodem::RadioCapability::
					    PHASE_FINISH)
					{
						result.phase = aidlmodem::
							RadioCapability::
								PHASE_CONFIGURED;
					}
				r->setRadioCapabilityResponse (
					makeResponseInfo (serial), result);
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioModem::setRadioPower (int32_t serial, bool powerOn,
			   bool /*forEmergencyCall*/,
			   bool /*preferredForEmergencyCall*/)
{
	mCtx->post (
		[this, serial, powerOn]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ())
					{
						r->setRadioPowerResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								RADIO_NOT_AVAILABLE));
						return;
					}
				if (!mCtx->backend ()->setRadioPower (powerOn))
					{
						r->setRadioPowerResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								MODEM_ERR));
						return;
					}
				r->setRadioPowerResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioModem::sendDeviceState (int32_t serial,
			     aidlmodem::DeviceStateType /*stateType*/,
			     bool /*state*/)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				r->sendDeviceStateResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioModem::requestShutdown (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				mCtx->backend ()->requestShutdown ();
				r->requestShutdownResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

} // namespace radio
} // namespace quectel

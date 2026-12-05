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
#include "modem/quectel/AtUtil.h"

namespace quectel
{
namespace radio
{
namespace
{

using ::ndk::ScopedAStatus;

aidlmessaging::SendSmsResult
toSendResult (const modem::SmsResult &sms)
{
	aidlmessaging::SendSmsResult result;
	result.messageRef = sms.messageRef;
	result.ackPDU = sms.ackPdu;
	result.errorCode = sms.errorCode;
	return result;
}

std::vector<uint8_t>
pduToBytes (const std::string &hex)
{
	return modem::atutil::fromHex (hex);
}

} // namespace

RadioMessaging::RadioMessaging (std::shared_ptr<RadioContext> context)
	: mCtx (std::move (context))
{
}

void
RadioMessaging::onResponseFunctionsChanged ()
{
}

void
RadioMessaging::notifyNewSms (const std::string &pduHex)
{
	auto ind = indication ();
	if (!ind)
		return;
	ind->newSms (aidlradio::RadioIndicationType::UNSOLICITED,
		     pduToBytes (pduHex));
}

void
RadioMessaging::notifyNewSmsOnSim (int index)
{
	auto ind = indication ();
	if (!ind)
		return;
	ind->newSmsOnSim (aidlradio::RadioIndicationType::UNSOLICITED, index);
}

void
RadioMessaging::notifySmsStatusReport (const std::string &pduHex)
{
	auto ind = indication ();
	if (!ind)
		return;
	ind->newSmsStatusReport (aidlradio::RadioIndicationType::UNSOLICITED,
				 pduToBytes (pduHex));
}

ScopedAStatus
RadioMessaging::sendSms (int32_t serial,
			 const aidlmessaging::GsmSmsMessage &message)
{
	mCtx->post (
		[this, serial, message]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ())
					{
						r->sendSmsResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									RADIO_NOT_AVAILABLE),
							{});
						return;
					}
				auto result = mCtx->backend ()->sendSms (
					message.pdu, message.smscPdu, false);
				if (!result)
					{
						r->sendSmsResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									MODEM_ERR),
							{});
						return;
					}
				r->sendSmsResponse (makeResponseInfo (serial),
						    toSendResult (*result));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioMessaging::sendSmsExpectMore (int32_t serial,
				   const aidlmessaging::GsmSmsMessage &message)
{
	mCtx->post (
		[this, serial, message]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ())
					{
						r->sendSmsExpectMoreResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									RADIO_NOT_AVAILABLE),
							{});
						return;
					}
				auto result = mCtx->backend ()->sendSms (
					message.pdu, message.smscPdu, true);
				if (!result)
					{
						r->sendSmsExpectMoreResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									MODEM_ERR),
							{});
						return;
					}
				r->sendSmsExpectMoreResponse (
					makeResponseInfo (serial),
					toSendResult (*result));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioMessaging::writeSmsToSim (int32_t serial,
			       const aidlmessaging::SmsWriteArgs &smsWriteArgs)
{
	mCtx->post (
		[this, serial, smsWriteArgs]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ())
					{
						r->writeSmsToSimResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									RADIO_NOT_AVAILABLE),
							0);
						return;
					}
				auto index = mCtx->backend ()->writeSmsToSim (
					smsWriteArgs.pdu, smsWriteArgs.smsc,
					smsWriteArgs.status);
				if (!index)
					{
						r->writeSmsToSimResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									MODEM_ERR),
							0);
						return;
					}
				r->writeSmsToSimResponse (
					makeResponseInfo (serial), *index);
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioMessaging::deleteSmsOnSim (int32_t serial, int32_t index)
{
	mCtx->post (
		[this, serial, index]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()->deleteSmsOnSim (
					    index))
					{
						r->deleteSmsOnSimResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								MODEM_ERR));
						return;
					}
				r->deleteSmsOnSimResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioMessaging::getSmscAddress (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ())
					{
						r->getSmscAddressResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									RADIO_NOT_AVAILABLE),
							"");
						return;
					}
				auto smsc = mCtx->backend ()->getSmsc ();
				if (!smsc)
					{
						r->getSmscAddressResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									MODEM_ERR),
							"");
						return;
					}
				r->getSmscAddressResponse (
					makeResponseInfo (serial),
					smsc->first);
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioMessaging::setSmscAddress (int32_t serial, const std::string &smsc)
{
	mCtx->post (
		[this, serial, smsc]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()->setSmsc (smsc, 145))
					{
						r->setSmscAddressResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								MODEM_ERR));
						return;
					}
				r->setSmscAddressResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioMessaging::setGsmBroadcastConfig (
	int32_t serial,
	const std::vector<aidlmessaging::GsmBroadcastSmsConfigInfo>
		&configInfo)
{
	mCtx->post (
		[this, serial, configInfo]
			{
				auto r = response ();
				if (!r)
					return;
				std::vector<std::vector<int>> configs;
				for (const auto &config : configInfo)
					{
						configs.push_back (
							{ config.fromServiceId,
							  config.toServiceId,
							  config.fromCodeScheme,
							  config.toCodeScheme,
							  config.selected
								  ? 1
								  : 0 });
					}
				if (mCtx->ready ())
					mCtx->backend ()
						->setGsmBroadcastConfig (
							configs);
				r->setGsmBroadcastConfigResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioMessaging::getGsmBroadcastConfig (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				r->getGsmBroadcastConfigResponse (
					makeResponseInfo (serial),
					std::vector<
						aidlmessaging::
							GsmBroadcastSmsConfigInfo>{});
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioMessaging::setGsmBroadcastActivation (int32_t serial, bool activate)
{
	mCtx->post (
		[this, serial, activate]
			{
				auto r = response ();
				if (!r)
					return;
				if (mCtx->ready ())
					{
						// Broadcast channel filtering
						// is best-effort; some
						// firmwares reject AT+CSCB
						// when no SIM is present.
						mCtx->backend ()
							->setGsmBroadcastActivation (
								activate);
					}
				r->setGsmBroadcastActivationResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioMessaging::reportSmsMemoryStatus (int32_t serial, bool available)
{
	mCtx->post (
		[this, serial, available]
			{
				auto r = response ();
				if (!r)
					return;
				mCtx->backend ()->reportSmsMemoryStatus (
					available);
				r->reportSmsMemoryStatusResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioMessaging::acknowledgeIncomingGsmSmsWithPdu (
	int32_t serial, bool /*success*/, const std::string & /*ackPdu*/)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (r)
					r->acknowledgeIncomingGsmSmsWithPduResponse (
						makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioMessaging::acknowledgeLastIncomingGsmSms (
	int32_t serial, bool /*success*/,
	aidlmessaging::SmsAcknowledgeFailCause /*cause*/)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (r)
					r->acknowledgeLastIncomingGsmSmsResponse (
						makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

} // namespace radio
} // namespace quectel

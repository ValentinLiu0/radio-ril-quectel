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

#include <cstdio>

#include "common/Log.h"
#include "modem/quectel/AtUtil.h"

namespace quectel
{
namespace radio
{
namespace
{

using ::ndk::ScopedAStatus;

aidlvoice::Call
toCall (const modem::Call &call)
{
	aidlvoice::Call out;
	out.state = static_cast<int> (call.state);
	out.index = call.index;
	out.toa = call.toa;
	out.isMpty = call.mpty;
	out.isMT = call.mt;
	out.als = 0;
	out.isVoice = call.voice;
	out.isVoicePrivacy = false;
	out.number = call.number;
	out.numberPresentation
		= call.number.empty () && call.mt
			  ? aidlvoice::Call::PRESENTATION_RESTRICTED
			  : aidlvoice::Call::PRESENTATION_ALLOWED;
	out.name = call.name;
	out.namePresentation = aidlvoice::Call::PRESENTATION_ALLOWED;
	out.audioQuality = aidlvoice::AudioQuality::UNSPECIFIED;
	out.forwardedNumber = "";
	return out;
}

std::vector<aidlvoice::CallForwardInfo>
parseCallForward (const std::vector<std::string> &lines)
{
	std::vector<aidlvoice::CallForwardInfo> out;
	for (const auto &line : lines)
		{
			if (line.rfind ("+CCFC:", 0) != 0)
				continue;
			auto fields = modem::atutil::split (
				modem::atutil::afterColon (line));
			if (fields.size () < 2)
				continue;
			aidlvoice::CallForwardInfo info;
			info.status
				= modem::atutil::toInt (fields[0]).value_or (
					0);
			info.serviceClass
				= modem::atutil::toInt (fields[1]).value_or (
					0);
			info.reason = 0;
			info.toa = 129;
			info.timeSeconds = 0;
			if (fields.size () >= 3)
				info.number
					= modem::atutil::unquote (fields[2]);
			if (fields.size () >= 4)
				info.toa = modem::atutil::toInt (fields[3])
						   .value_or (129);
			if (fields.size () >= 5)
				info.timeSeconds
					= modem::atutil::toInt (fields[4])
						  .value_or (0);
			out.push_back (std::move (info));
		}
	return out;
}

} // namespace

RadioVoice::RadioVoice (std::shared_ptr<RadioContext> context)
	: mCtx (std::move (context))
{
}

void
RadioVoice::onResponseFunctionsChanged ()
{
}

void
RadioVoice::notifyCallStateChanged ()
{
	auto ind = indication ();
	if (!ind)
		return;
	ind->callStateChanged (aidlradio::RadioIndicationType::UNSOLICITED);
}

void
RadioVoice::notifyIncomingCall ()
{
	auto ind = indication ();
	if (!ind)
		return;
	aidlvoice::CdmaSignalInfoRecord record;
	record.isPresent = false;
	ind->callRing (aidlradio::RadioIndicationType::UNSOLICITED, true,
		       record);
	notifyCallStateChanged ();
}

void
RadioVoice::notifyUssd (const modem::UssdMessage &message)
{
	auto ind = indication ();
	if (!ind)
		return;
	ind->onUssd (aidlradio::RadioIndicationType::UNSOLICITED,
		     static_cast<aidlvoice::UssdModeType> (
			     static_cast<int> (message.mode)),
		     message.text);
}

ScopedAStatus
RadioVoice::getCurrentCalls (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ())
					{
						r->getCurrentCallsResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									RADIO_NOT_AVAILABLE),
							{});
						return;
					}
				std::vector<aidlvoice::Call> calls;
				for (const auto &call :
				     mCtx->backend ()->getCurrentCalls ())
					{
						calls.push_back (
							toCall (call));
					}
				r->getCurrentCallsResponse (
					makeResponseInfo (serial), calls);
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::dial (int32_t serial, const aidlvoice::Dial &dialInfo)
{
	mCtx->post (
		[this, serial, dialInfo]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()->dial (
					    dialInfo.address, dialInfo.clir))
					{
						r->dialResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								MODEM_ERR));
						return;
					}
				r->dialResponse (makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::emergencyDial (int32_t serial, const aidlvoice::Dial &dialInfo,
			   int32_t /*categories*/,
			   const std::vector<std::string> & /*urns*/,
			   aidlvoice::EmergencyCallRouting /*routing*/,
			   bool /*hasKnownUserIntentEmergency*/,
			   bool /*isTesting*/)
{
	return dial (serial, dialInfo);
}

ScopedAStatus
RadioVoice::acceptCall (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()->answerCall ())
					{
						r->acceptCallResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								MODEM_ERR));
						return;
					}
				r->acceptCallResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::rejectCall (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()->rejectCall ())
					{
						r->rejectCallResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								MODEM_ERR));
						return;
					}
				r->rejectCallResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::hangup (int32_t serial, int32_t gsmIndex)
{
	mCtx->post (
		[this, serial, gsmIndex]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()->hangupCall (
					    gsmIndex))
					{
						r->hangupConnectionResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								MODEM_ERR));
						return;
					}
				r->hangupConnectionResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::hangupWaitingOrBackground (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()
						->hangupWaitingOrBackground ())
					{
						r->hangupWaitingOrBackgroundResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									MODEM_ERR));
						return;
					}
				r->hangupWaitingOrBackgroundResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::hangupForegroundResumeBackground (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()
						->hangupForegroundResumeBackground ())
					{
						r->hangupForegroundResumeBackgroundResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									MODEM_ERR));
						return;
					}
				r->hangupForegroundResumeBackgroundResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::switchWaitingOrHoldingAndActive (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()
						->switchWaitingOrHolding ())
					{
						r->switchWaitingOrHoldingAndActiveResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									MODEM_ERR));
						return;
					}
				r->switchWaitingOrHoldingAndActiveResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::conference (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()->conference ())
					{
						r->conferenceResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								MODEM_ERR));
						return;
					}
				r->conferenceResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::separateConnection (int32_t serial, int32_t gsmIndex)
{
	mCtx->post (
		[this, serial, gsmIndex]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()->separateConnection (
					    gsmIndex))
					{
						r->separateConnectionResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								MODEM_ERR));
						return;
					}
				r->separateConnectionResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::explicitCallTransfer (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()
						->explicitCallTransfer ())
					{
						r->explicitCallTransferResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									MODEM_ERR));
						return;
					}
				r->explicitCallTransferResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::sendDtmf (int32_t serial, const std::string &s)
{
	mCtx->post (
		[this, serial, s]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()->sendDtmf (s))
					{
						r->sendDtmfResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								MODEM_ERR));
						return;
					}
				r->sendDtmfResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::startDtmf (int32_t serial, const std::string &s)
{
	return sendDtmf (serial, s);
}

ScopedAStatus
RadioVoice::stopDtmf (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (r)
					r->stopDtmfResponse (
						makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::sendBurstDtmf (int32_t serial, const std::string &dtmf,
			   int32_t /*on*/, int32_t /*off*/)
{
	mCtx->post (
		[this, serial, dtmf]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ())
					{
						r->sendBurstDtmfResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								RADIO_NOT_AVAILABLE));
						return;
					}
				for (char digit : dtmf)
					{
						if (!mCtx->backend ()->sendDtmf (
							    std::string (
								    1, digit)))
							{
								r->sendBurstDtmfResponse (makeErrorInfo (
									serial,
									aidlradio::RadioError::
										MODEM_ERR));
								return;
							}
					}
				r->sendBurstDtmfResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::setMute (int32_t serial, bool enable)
{
	mCtx->post (
		[this, serial, enable]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()->setMute (enable))
					{
						r->setMuteResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								MODEM_ERR));
						return;
					}
				r->setMuteResponse (makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::getMute (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				auto mute = mCtx->ready ()
						    ? mCtx->backend ()
							      ->getMute ()
						    : std::nullopt;
				r->getMuteResponse (makeResponseInfo (serial),
						    mute.value_or (false));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::setCallWaiting (int32_t serial, bool enable, int32_t serviceClass)
{
	mCtx->post (
		[this, serial, enable, serviceClass]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()->setCallWaiting (
					    enable, serviceClass))
					{
						r->setCallWaitingResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								MODEM_ERR));
						return;
					}
				r->setCallWaitingResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::getCallWaiting (int32_t serial, int32_t serviceClass)
{
	mCtx->post (
		[this, serial, serviceClass]
			{
				auto r = response ();
				if (!r)
					return;
				auto enabled
					= mCtx->ready ()
						  ? mCtx->backend ()
							    ->getCallWaiting (
								    serviceClass)
						  : std::optional<bool>{};
				r->getCallWaitingResponse (
					makeResponseInfo (serial),
					enabled.value_or (false),
					serviceClass);
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::setCallForward (int32_t serial,
			    const aidlvoice::CallForwardInfo &callInfo)
{
	mCtx->post (
		[this, serial, callInfo]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()->setCallForward (
					    callInfo.status, callInfo.reason,
					    callInfo.number, callInfo.toa,
					    callInfo.serviceClass,
					    callInfo.timeSeconds))
					{
						r->setCallForwardResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								MODEM_ERR));
						return;
					}
				r->setCallForwardResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::getCallForwardStatus (int32_t serial,
				  const aidlvoice::CallForwardInfo &callInfo)
{
	mCtx->post (
		[this, serial, callInfo]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ())
					{
						r->getCallForwardStatusResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									RADIO_NOT_AVAILABLE),
							{});
						return;
					}
				std::vector<std::string> lines;
				if (!mCtx->backend ()->getCallForward (
					    callInfo.reason,
					    callInfo.serviceClass, &lines))
					{
						r->getCallForwardStatusResponse (
							makeErrorInfo (
								serial,
								aidlradio::RadioError::
									MODEM_ERR),
							{});
						return;
					}
				auto infos = parseCallForward (lines);
				for (auto &info : infos)
					info.reason = callInfo.reason;
				r->getCallForwardStatusResponse (
					makeResponseInfo (serial), infos);
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::getClir (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				auto clir = mCtx->ready ()
						    ? mCtx->backend ()
							      ->getClir ()
						    : std::nullopt;
				r->getClirResponse (makeResponseInfo (serial),
						    clir ? clir->first : 0,
						    clir ? clir->second : 0);
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::setClir (int32_t serial, int32_t status)
{
	mCtx->post (
		[this, serial, status]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()->setClir (status))
					{
						r->setClirResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								MODEM_ERR));
						return;
					}
				r->setClirResponse (makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::getClip (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				auto clip = mCtx->ready ()
						    ? mCtx->backend ()
							      ->getClip ()
						    : std::nullopt;
				aidlvoice::ClipStatus status
					= aidlvoice::ClipStatus::UNKNOWN;
				if (clip)
					{
						status = *clip == 1
								 ? aidlvoice::ClipStatus::
									   CLIP_PROVISIONED
								 : aidlvoice::ClipStatus::
									   CLIP_UNPROVISIONED;
					}
				r->getClipResponse (makeResponseInfo (serial),
						    status);
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::sendUssd (int32_t serial, const std::string &ussd)
{
	mCtx->post (
		[this, serial, ussd]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()->sendUssd (ussd))
					{
						r->sendUssdResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								MODEM_ERR));
						return;
					}
				r->sendUssdResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::cancelPendingUssd (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				if (!mCtx->ready ()
				    || !mCtx->backend ()->cancelUssd ())
					{
						r->cancelPendingUssdResponse (makeErrorInfo (
							serial,
							aidlradio::RadioError::
								MODEM_ERR));
						return;
					}
				r->cancelPendingUssdResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::getLastCallFailCause (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				int cause = 0xffff;
				if (mCtx->ready ())
					{
						auto value
							= mCtx->backend ()
								  ->getLastCallFailCause ();
						if (value)
							cause = *value;
					}
				aidlvoice::LastCallFailCauseInfo info;
				info.causeCode = static_cast<
					aidlvoice::LastCallFailCause> (cause);
				info.vendorCause = "";
				r->getLastCallFailCauseResponse (
					makeResponseInfo (serial), info);
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::setTtyMode (int32_t serial, aidlvoice::TtyMode mode)
{
	mCtx->post (
		[this, serial, mode]
			{
				auto r = response ();
				if (!r)
					return;
				mCtx->backend ()->setTtyMode (
					static_cast<int> (mode));
				r->setTtyModeResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::getTtyMode (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (!r)
					return;
				int mode = 0;
				if (mCtx->ready ())
					{
						auto value
							= mCtx->backend ()
								  ->getTtyMode ();
						if (value)
							mode = *value;
					}
				r->getTtyModeResponse (
					makeResponseInfo (serial),
					static_cast<aidlvoice::TtyMode> (
						mode));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::isVoNrEnabled (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (r)
					r->isVoNrEnabledResponse (
						makeResponseInfo (serial),
						mCtx->ready ()
							&& mCtx->backend ()
								   ->isVoNrEnabled ());
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::setVoNrEnabled (int32_t serial, bool enable)
{
	mCtx->post (
		[this, serial, enable]
			{
				auto r = response ();
				if (!r)
					return;
				mCtx->backend ()->setVoNrEnabled (enable);
				r->setVoNrEnabledResponse (
					makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::exitEmergencyCallbackMode (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (r)
					r->exitEmergencyCallbackModeResponse (
						makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::setPreferredVoicePrivacy (int32_t serial, bool /*enable*/)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (r)
					r->setPreferredVoicePrivacyResponse (
						makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::getPreferredVoicePrivacy (int32_t serial)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (r)
					r->getPreferredVoicePrivacyResponse (
						makeResponseInfo (serial),
						false);
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::sendCdmaFeatureCode (int32_t serial,
				 const std::string & /*featureCode*/)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (r)
					r->sendCdmaFeatureCodeResponse (
						makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

ScopedAStatus
RadioVoice::handleStkCallSetupRequestFromSim (int32_t serial, bool /*accept*/)
{
	mCtx->post (
		[this, serial]
			{
				auto r = response ();
				if (r)
					r->handleStkCallSetupRequestFromSimResponse (
						makeResponseInfo (serial));
			});
	return ScopedAStatus::ok ();
}

} // namespace radio
} // namespace quectel

/*
 * Copyright (C) 2026 Valentin Liu
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#pragma once

#include <aidl/android/hardware/radio/RadioError.h>
#include <aidl/android/hardware/radio/RadioResponseInfo.h>
#include <aidl/android/hardware/radio/RadioResponseType.h>

namespace quectel {
namespace radio {

namespace aidlradio = ::aidl::android::hardware::radio;

inline aidlradio::RadioResponseInfo makeResponseInfo(
        int32_t serial, aidlradio::RadioError error = aidlradio::RadioError::NONE) {
    aidlradio::RadioResponseInfo info;
    info.type = aidlradio::RadioResponseType::SOLICITED;
    info.serial = serial;
    info.error = error;
    return info;
}

inline aidlradio::RadioResponseInfo makeErrorInfo(
        int32_t serial, aidlradio::RadioError error) {
    return makeResponseInfo(serial, error);
}

}  // namespace radio
}  // namespace quectel

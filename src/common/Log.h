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

#include <log/log.h>

#ifndef LOG_TAG
#define LOG_TAG "QuectelRadio"
#endif

#define QLOGD(...) ALOGD (__VA_ARGS__)
#define QLOGI(...) ALOGI (__VA_ARGS__)
#define QLOGW(...) ALOGW (__VA_ARGS__)
#define QLOGE(...) ALOGE (__VA_ARGS__)

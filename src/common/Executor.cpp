/*
 * Copyright (C) 2026 Valentin Liu
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 */

#include "common/Executor.h"

#include "common/Log.h"

namespace quectel {
namespace radio {

Executor::Executor() : mThread(&Executor::loop, this) {}

Executor::~Executor() { stop(); }

void Executor::post(std::function<void()> task) {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mStopping) return;
        mQueue.push_back(std::move(task));
    }
    mCv.notify_one();
}

void Executor::stop() {
    {
        std::lock_guard<std::mutex> lock(mMutex);
        if (mStopping) return;
        mStopping = true;
    }
    mCv.notify_all();
    if (mThread.joinable()) mThread.join();
}

void Executor::loop() {
    while (true) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(mMutex);
            mCv.wait(lock, [this] { return mStopping || !mQueue.empty(); });
            if (mStopping) return;
            task = std::move(mQueue.front());
            mQueue.pop_front();
        }
        task();
    }
}

}  // namespace radio
}  // namespace quectel

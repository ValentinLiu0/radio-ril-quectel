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

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace quectel {
namespace radio {

// Single-threaded task queue.  All AT traffic is funneled through one thread so
// that command/response pairs can never interleave.
class Executor {
  public:
    Executor();
    ~Executor();

    Executor(const Executor&) = delete;
    Executor& operator=(const Executor&) = delete;

    void post(std::function<void()> task);
    void stop();

  private:
    void loop();

    std::thread mThread;
    std::mutex mMutex;
    std::condition_variable mCv;
    std::deque<std::function<void()>> mQueue;
    bool mStopping = false;
};

}  // namespace radio
}  // namespace quectel

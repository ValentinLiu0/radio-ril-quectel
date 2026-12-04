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

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace quectel {
namespace at {

struct Result {
    bool ok = false;
    bool timeout = false;
    int error = 0;  // numeric +CME ERROR / +CMS ERROR code, 0 if none
    std::string errorText;
    std::vector<std::string> lines;
};

// A single serial AT channel with one reader thread.
//
// Commands are strictly serialized by mCommandMutex.  Unsolicited result
// codes (URCs) that arrive while a command is in flight are delivered to the
// URC handler instead of being mixed into the command response.  The handler
// runs on the reader thread, so it must not issue AT commands.
class AtChannel {
  public:
    using UrcHandler = std::function<void(const std::string& line)>;

    AtChannel() = default;
    ~AtChannel();

    AtChannel(const AtChannel&) = delete;
    AtChannel& operator=(const AtChannel&) = delete;

    bool open(const std::string& port, int baud);
    void close();
    bool isOpen() const { return mOpen.load(); }

    void setUrcHandler(UrcHandler handler);

    // Sends <cmd>CR and waits for OK/ERROR.  Lines starting with one of
    // `expected` are retained in Result::lines; other lines are either URCs
    // (dispatched to the handler) or kept as part of the response.
    Result command(const std::string& cmd, int timeoutMs = 1500,
                   const std::vector<std::string>& expected = {});

    // Sends <cmd>CR, waits for the '>' prompt, writes `body` followed by
    // Ctrl-Z and waits for the final response (used by AT+CMGS/AT+CMGW).
    Result commandWithBody(const std::string& cmd, const std::string& body,
                           int timeoutMs, const std::vector<std::string>& expected = {});

  private:
    void readLoop();
    void processLine(std::string line);
    void dispatchUrc(const std::string& line);
    void finish(bool ok, int error, const std::string& errorText);
    bool writeAll(const std::string& data);
    static bool isUrc(const std::string& line);
    static bool startsWith(const std::string& s, const std::string& prefix);

    std::atomic<bool> mOpen{false};
    std::atomic<bool> mRunning{false};
    std::atomic<int> mFd{-1};
    std::string mPort;
    std::thread mReader;

    std::mutex mCommandMutex;  // one command at a time
    std::recursive_mutex mLifecycleMutex;  // open/close serialization
    std::mutex mMutex;         // protects the fields below
    std::condition_variable mCv;

    bool mInCommand = false;
    bool mDone = false;
    bool mExpectPrompt = false;
    bool mPromptSeen = false;
    bool mExpectUrcData = false;
    bool mOk = false;
    bool mTimedOut = false;
    int mError = 0;
    std::string mErrorText;
    std::string mLastCommand;
    std::string mBuffer;
    std::vector<std::string> mExpected;
    std::vector<std::string> mLines;

    std::mutex mUrcMutex;
    UrcHandler mUrcHandler;
};

}  // namespace at
}  // namespace quectel

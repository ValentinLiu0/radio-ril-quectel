/*
 * Copyright (C) 2026 Valentin Liu
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 */

#include "at/AtChannel.h"

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <termios.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <chrono>
#include <cstring>

#include "common/Log.h"

namespace quectel {
namespace at {
namespace {

constexpr int kPollMs = 200;

int baudToConstant(int baud) {
    switch (baud) {
        case 9600: return B9600;
        case 19200: return B19200;
        case 38400: return B38400;
        case 57600: return B57600;
        case 115200: return B115200;
        case 230400: return B230400;
        case 460800: return B460800;
        case 921600: return B921600;
        default: return B115200;
    }
}

int parseErrorCode(const std::string& line) {
    auto colon = line.find(':');
    if (colon == std::string::npos) return -1;
    char* end = nullptr;
    long value = std::strtol(line.c_str() + colon + 1, &end, 10);
    if (end == line.c_str() + colon + 1) return -1;
    return static_cast<int>(value);
}

}  // namespace

AtChannel::~AtChannel() { close(); }

void AtChannel::setUrcHandler(UrcHandler handler) {
    std::lock_guard<std::mutex> lock(mUrcMutex);
    mUrcHandler = std::move(handler);
}

bool AtChannel::open(const std::string& port, int baud) {
    std::lock_guard<std::recursive_mutex> lifecycle(mLifecycleMutex);
    if (mOpen.load()) return true;
    if (mReader.joinable()) {
        QLOGW("AT channel reopen with a stale reader thread; closing first");
        close();
    }

    int fd = ::open(port.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        QLOGW("open(%s) failed: %s", port.c_str(), strerror(errno));
        return false;
    }

    struct termios tio {};
    if (tcgetattr(fd, &tio) != 0) {
        QLOGE("tcgetattr(%s) failed: %s", port.c_str(), strerror(errno));
        ::close(fd);
        return false;
    }
    cfmakeraw(&tio);
    tio.c_cflag |= CLOCAL | CREAD;
    tio.c_cflag &= ~CRTSCTS;
    tio.c_cc[VMIN] = 0;
    tio.c_cc[VTIME] = 0;
    cfsetispeed(&tio, baudToConstant(baud));
    cfsetospeed(&tio, baudToConstant(baud));
    if (tcsetattr(fd, TCSANOW, &tio) != 0) {
        QLOGE("tcsetattr(%s) failed: %s", port.c_str(), strerror(errno));
        ::close(fd);
        return false;
    }
    tcflush(fd, TCIOFLUSH);

    {
        std::lock_guard<std::mutex> lock(mMutex);
        mPort = port;
        mBuffer.clear();
        mInCommand = false;
        mDone = false;
        mExpectPrompt = false;
        mPromptSeen = false;
        mExpectUrcData = false;
    }
    mFd.store(fd);
    mRunning.store(true);
    mOpen.store(true);
    mReader = std::thread(&AtChannel::readLoop, this);
    QLOGI("AT channel opened on %s at %d", port.c_str(), baud);
    return true;
}

void AtChannel::close() {
    std::lock_guard<std::recursive_mutex> lifecycle(mLifecycleMutex);
    mRunning.store(false);
    mOpen.store(false);
    int fd = mFd.load();
    if (fd >= 0) ::shutdown(fd, SHUT_RDWR);
    if (mReader.joinable()) mReader.join();
    fd = mFd.exchange(-1);
    if (fd >= 0) ::close(fd);
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mDone = true;
        mInCommand = false;
        mExpectPrompt = false;
    }
    mCv.notify_all();
}

bool AtChannel::startsWith(const std::string& s, const std::string& prefix) {
    return s.compare(0, prefix.size(), prefix) == 0;
}

bool AtChannel::isUrc(const std::string& line) {
    static const char* const kExact[] = {"RING", "NO CARRIER", "BUSY", "NO ANSWER", "RDY"};
    for (const char* exact : kExact) {
        if (line == exact) return true;
    }
    static const char* const kPrefix[] = {
            "+CMTI:", "+CMT:",  "+CDS:",  "+CBM:",   "+CREG:", "+CGREG:", "+CEREG:",
            "+CUSD:", "+CLIP:", "+CRING:", "+CGEV:", "+QNETDEVSTATUS:", "+QUSIM:",
            "+QSIMSTAT:", "+QIND:", "+CIEV:", "+CPIN:", "+QENG:", "+CSQ:",
            "+ESM ERROR:", "+EMM ERROR:", "+CP ERROR:", "+GMM ERROR:", "+MM ERROR:",
            "+SM ERROR:",
    };
    for (const char* prefix : kPrefix) {
        if (startsWith(line, prefix)) return true;
    }
    return false;
}

bool AtChannel::writeAll(const std::string& data) {
    int fd = mFd.load();
    if (fd < 0) return false;
    size_t offset = 0;
    while (offset < data.size()) {
        ssize_t n = ::write(fd, data.data() + offset, data.size() - offset);
        if (n > 0) {
            offset += static_cast<size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            struct pollfd pfd = {.fd = fd, .events = POLLOUT, .revents = 0};
            ::poll(&pfd, 1, kPollMs);
        } else {
            QLOGE("AT write failed: %s", strerror(errno));
            return false;
        }
    }
    return true;
}

Result AtChannel::command(const std::string& cmd, int timeoutMs,
                          const std::vector<std::string>& expected) {
    std::lock_guard<std::mutex> commandLock(mCommandMutex);
    Result result;
    if (!mOpen.load()) {
        result.errorText = "AT channel not open";
        return result;
    }

    {
        std::lock_guard<std::mutex> lock(mMutex);
        mInCommand = true;
        mDone = false;
        mOk = false;
        mTimedOut = false;
        mError = 0;
        mErrorText.clear();
        mLines.clear();
        mBuffer.clear();
        mExpected = expected;
        mLastCommand = cmd;
    }

    if (!writeAll(cmd + "\r")) {
        std::lock_guard<std::mutex> lock(mMutex);
        mInCommand = false;
        mDone = true;
        result.errorText = "write failed";
        return result;
    }

    std::unique_lock<std::mutex> lock(mMutex);
    if (!mCv.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this] { return mDone; })) {
        mInCommand = false;
        mTimedOut = true;
        mDone = true;
        QLOGW("AT timeout: %s", cmd.c_str());
    }
    result.ok = mOk;
    result.timeout = mTimedOut;
    result.error = mError;
    result.errorText = mErrorText;
    result.lines = std::move(mLines);
    mExpected.clear();
    return result;
}

Result AtChannel::commandWithBody(const std::string& cmd, const std::string& body,
                                  int timeoutMs, const std::vector<std::string>& expected) {
    std::lock_guard<std::mutex> commandLock(mCommandMutex);
    Result result;
    if (!mOpen.load()) {
        result.errorText = "AT channel not open";
        return result;
    }

    {
        std::lock_guard<std::mutex> lock(mMutex);
        mInCommand = true;
        mDone = false;
        mOk = false;
        mTimedOut = false;
        mError = 0;
        mErrorText.clear();
        mLines.clear();
        mBuffer.clear();
        mExpected = expected;
        mExpectPrompt = true;
        mPromptSeen = false;
        mLastCommand = cmd;
    }

    if (!writeAll(cmd + "\r")) {
        std::lock_guard<std::mutex> lock(mMutex);
        mInCommand = false;
        mExpectPrompt = false;
        mDone = true;
        result.errorText = "write failed";
        return result;
    }

    std::unique_lock<std::mutex> lock(mMutex);
    if (!mCv.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                      [this] { return mPromptSeen || mDone; })) {
        mInCommand = false;
        mExpectPrompt = false;
        mTimedOut = true;
        mDone = true;
        result.timeout = true;
        result.errorText = "prompt timeout";
        lock.unlock();
        writeAll(std::string(1, '\x1B') + "\r");
        return result;
    }
    if (!mPromptSeen) {
        result.ok = mOk;
        result.error = mError;
        result.errorText = mErrorText;
        result.lines = std::move(mLines);
        return result;
    }
    lock.unlock();

    if (!writeAll(body + std::string(1, '\x1A'))) {
        lock.lock();
        mInCommand = false;
        mDone = true;
        result.errorText = "body write failed";
        return result;
    }

    lock.lock();
    if (!mCv.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this] { return mDone; })) {
        mInCommand = false;
        mTimedOut = true;
        mDone = true;
        QLOGW("AT body timeout: %s", cmd.c_str());
        lock.unlock();
        writeAll(std::string(1, '\x1B') + "\r");
        lock.lock();
    }
    result.ok = mOk;
    result.timeout = mTimedOut;
    result.error = mError;
    result.errorText = mErrorText;
    result.lines = std::move(mLines);
    mExpected.clear();
    return result;
}

void AtChannel::finish(bool ok, int error, const std::string& errorText) {
    mInCommand = false;
    mOk = ok;
    mError = error;
    mErrorText = errorText;
    mDone = true;
    mCv.notify_all();
}

void AtChannel::processLine(std::string line) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const auto first = line.find_first_not_of(" \t");
    if (first == std::string::npos) return;
    const auto last = line.find_last_not_of(" \t");
    line = line.substr(first, last - first + 1);

    std::lock_guard<std::mutex> lock(mMutex);
    if (mLastCommand == line) return;  // local echo before ATE0 takes effect

    if (mExpectUrcData) {
        mExpectUrcData = false;
        dispatchUrc(line);
        return;
    }

    if (mInCommand) {
        if (line == "OK") {
            finish(true, 0, "");
            return;
        }
        if (line == "ERROR") {
            finish(false, -1, "ERROR");
            return;
        }
        if (startsWith(line, "+CME ERROR")) {
            finish(false, parseErrorCode(line), line);
            return;
        }
        if (startsWith(line, "+CMS ERROR")) {
            finish(false, parseErrorCode(line), line);
            return;
        }
        for (const auto& prefix : mExpected) {
            if (startsWith(line, prefix)) {
                mLines.push_back(line);
                return;
            }
        }
        if (isUrc(line)) {
            dispatchUrc(line);
            return;
        }
        mLines.push_back(line);
        return;
    }

    if (isUrc(line)) dispatchUrc(line);
}

void AtChannel::dispatchUrc(const std::string& line) {
    if (startsWith(line, "+CMT:") || startsWith(line, "+CDS:") ||
        startsWith(line, "+CBM:")) {
        mExpectUrcData = true;
    }
    UrcHandler handler;
    {
        std::lock_guard<std::mutex> lock(mUrcMutex);
        handler = mUrcHandler;
    }
    if (handler) {
        // Called with mMutex held; the handler must not call back into this
        // class.  It only parses and posts work elsewhere.
        handler(line);
    }
}

void AtChannel::readLoop() {
    const int fd = mFd.load();
    std::vector<char> buf(4097);
    while (mRunning.load()) {
        struct pollfd pfd = {.fd = fd, .events = POLLIN, .revents = 0};
        int rc = ::poll(&pfd, 1, kPollMs);
        if (rc < 0) {
            if (errno == EINTR) continue;
            QLOGE("AT poll failed: %s", strerror(errno));
            break;
        }
        if (rc == 0) continue;
        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
            QLOGW("AT channel hung up (revents=%x)", pfd.revents);
            break;
        }
        if (!(pfd.revents & POLLIN)) continue;

        ssize_t n = ::read(fd, buf.data(), buf.size());
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            QLOGE("AT read failed: %s", strerror(errno));
            break;
        }
        if (n == 0) {
            QLOGW("AT channel EOF");
            break;
        }
        buf[n] = '\0';
        std::string chunk(buf.data(), static_cast<size_t>(n));
        std::vector<std::string> lines;
        bool prompt = false;
        {
            std::lock_guard<std::mutex> lock(mMutex);
            mBuffer += chunk;
            if (mExpectPrompt) {
                auto pos = mBuffer.find('>');
                if (pos != std::string::npos) {
                    mBuffer.erase(0, pos + 1);
                    mExpectPrompt = false;
                    mPromptSeen = true;
                    prompt = true;
                }
            }
            size_t start = 0;
            size_t pos;
            while ((pos = mBuffer.find_first_of("\r\n", start)) != std::string::npos) {
                if (pos > start) lines.push_back(mBuffer.substr(start, pos - start));
                start = pos + 1;
            }
            mBuffer.erase(0, start);
        }
        if (prompt) mCv.notify_all();
        for (auto& line : lines) processLine(std::move(line));
    }

    mRunning.store(false);
    mOpen.store(false);
    {
        std::lock_guard<std::mutex> lock(mMutex);
        mDone = true;
        mInCommand = false;
        mExpectPrompt = false;
    }
    mCv.notify_all();
    QLOGW("AT reader stopped");
}

}  // namespace at
}  // namespace quectel

//
// AirPodsDesktop - AirPods Desktop User Experience Enhancement Program.
// Copyright (C) 2021-2022 SpriteOvO
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.
//

#pragma once

#include <mutex>
#include <vector>
#include <chrono>
#include <thread>
#include <functional>
#include <condition_variable>

#include <QString>

#define __TO_STRING(expr) #expr
#define TO_STRING(expr) __TO_STRING(expr)

namespace Helper {

template <class E>
[[nodiscard]] constexpr decltype(auto) ToUnderlying(E e) noexcept
{
    return static_cast<std::underlying_type_t<E>>(e);
}

//////////////////////////////////////////////////

template <class T>
[[nodiscard]] constexpr decltype(auto) Hash(const T &value) noexcept
{
    return std::hash<T>{}(value);
}

//////////////////////////////////////////////////

template <class... Ts>
struct Overloaded : Ts... {
    using Ts::operator()...;
};

template <class... Ts>
Overloaded(Ts...) -> Overloaded<Ts...>;

//////////////////////////////////////////////////

class NonCopyable
{
protected:
    NonCopyable() = default;

    NonCopyable(const NonCopyable &) = delete;
    NonCopyable &operator=(const NonCopyable &) = delete;
};

//////////////////////////////////////////////////

template <class D>
class Singleton : Helper::NonCopyable
{
public:
    static D &GetInstance()
    {
        static D i;
        return i;
    }

protected:
    Singleton() = default;
};

#define SINGLETON_EXPOSE_FUNCTION(class_name, function)                                            \
    template <class... Args>                                                                       \
    inline decltype(auto) function(Args &&...args)                                                 \
    {                                                                                              \
        return class_name::GetInstance().function(std::forward<Args>(args)...);                    \
    }

//////////////////////////////////////////////////

namespace Impl {
template <class T>
class MemberPointerType
{
private:
    template <class ClassT, class MemberT>
    static MemberT ExtractType(MemberT ClassT::*);

public:
    using Type = decltype(ExtractType(static_cast<T>(nullptr)));
};
} // namespace Impl

template <class T>
using MemberPointerType = typename Impl::MemberPointerType<T>::Type;

//////////////////////////////////////////////////

//////////////////////////////////////////////////

template <class T>
QString ToString(const T &value);

template <>
inline QString ToString<std::vector<uint8_t>>(const std::vector<uint8_t> &value)
{
    QString result;

    size_t bytesSize = value.size();

    for (size_t i = 0; i < bytesSize; ++i) {
        result += QString::number(value.at(i), 16).rightJustified(2, '0');

        if (i + 1 != bytesSize) {
            result += ' ';
        }
    }

    return result;
}

template <>
inline QString ToString<Qt::ApplicationState>(const Qt::ApplicationState &value)
{
    switch (value) {
    case Qt::ApplicationState::ApplicationSuspended:
        return "Qt::ApplicationState::ApplicationSuspended";
    case Qt::ApplicationState::ApplicationHidden:
        return "Qt::ApplicationState::ApplicationHidden";
    case Qt::ApplicationState::ApplicationInactive:
        return "Qt::ApplicationState::ApplicationInactive";
    case Qt::ApplicationState::ApplicationActive:
        return "Qt::ApplicationState::ApplicationActive";
    default:
        return QString{"Unhandled 'Qt::ApplicationState' value: '%1'"}.arg(value);
    }
}

//////////////////////////////////////////////////

template <class T>
struct Sides {
    using Type = T;

    T left, right;
};

//////////////////////////////////////////////////

using CbHandle = uint64_t;

template <class Function>
class Callback
{
public:
    inline CbHandle Register(Function &&callback)
    {
        std::lock_guard<std::mutex> lock{_mutex};

        auto thisHandle = _nextHandle++;
        _callbacks.emplace_back(thisHandle, std::move(callback));
        return thisHandle;
    }

    inline bool Unregister(CbHandle handle)
    {
        std::lock_guard<std::mutex> lock{_mutex};

        auto iter =
            std::find_if(_callbacks.begin(), _callbacks.end(), [handle](const auto &callbackInfo) {
                return callbackInfo.first == handle;
            });

        if (iter == _callbacks.end()) {
            return false;
        }

        _callbacks.erase(iter);
        return true;
    }

    inline void UnregisterAll()
    {
        std::lock_guard<std::mutex> lock{_mutex};

        _callbacks.clear();
    }

    template <class... Args>
    inline void Invoke(Args &&...args) const
    {
        std::lock_guard<std::mutex> lock{_mutex};

        for (const auto &callbackInfo : _callbacks) {
            callbackInfo.second(args...);
        }
    }

    inline Callback &operator+=(Function &&callback)
    {
        Register(std::move(callback));
        return *this;
    }

private:
    mutable std::mutex _mutex;
    CbHandle _nextHandle{1};
    std::vector<std::pair<CbHandle, Function>> _callbacks;
};

class Timer
{
public:
    using FnTrigger = std::function<void()>;

    Timer() = default;

    template <class... Args>
    inline Timer(Args &&...args)
    {
        Start(std::forward<Args>(args)...);
    }

    inline ~Timer()
    {
        Stop();
    }

    inline void
    Start(std::chrono::milliseconds interval, FnTrigger callback, bool immediatelyOnce = false)
    {
        Stop();
        _interval = std::move(interval);
        _thread = std::jthread{
            [this, callback = std::move(callback), immediatelyOnce](std::stop_token stopToken) {
                Thread(stopToken, callback, immediatelyOnce);
            }};
    }

    inline void Stop()
    {
        // Wakes the thread as well: it waits with the stop token, so unlike a plain notification
        // this cannot get lost between the thread's last check and its wait.
        _thread.request_stop();
        if (_thread.joinable()) {
            _thread.join();
        }
    }

    inline void Reset()
    {
        // The deadline only ever moves back, so the thread can keep sleeping until the old one.
        _deadline = Clock::now() + _interval.load();
    }

private:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;

    std::mutex _mutex;
    std::condition_variable_any _stopConVar;
    std::atomic<std::chrono::milliseconds> _interval;
    std::atomic<TimePoint> _deadline;
    std::jthread _thread;

    inline void Thread(std::stop_token stopToken, const FnTrigger &callback, bool immediatelyOnce)
    {
        if (immediatelyOnce) {
            callback();
        }

        Reset();

        while (true) {
            std::unique_lock<std::mutex> lock{_mutex};
            _stopConVar.wait_until(lock, stopToken, _deadline.load(), [] { return false; });
            lock.unlock();

            if (stopToken.stop_requested()) {
                break;
            }
            if (_deadline.load() > Clock::now()) {
                continue;
            }
            Reset();
            callback();
        }
    }
};
} // namespace Helper

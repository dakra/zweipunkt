/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Platform.h>

#if !defined(AK_OS_MACOS)
#    error "This file is only available on macOS"
#endif

#include <AK/Assertions.h>
#include <LibCore/Platform/ThreadQoS.h>
#include <errno.h>
#include <mach/mach.h>
#include <mach/mach_error.h>
#include <mach/mach_time.h>
#include <mach/thread_policy.h>
#include <pthread/qos.h>
#include <string.h>
#include <sys/qos.h>

namespace Core::Platform {

static qos_class_t qos_class_for(ThreadQoS qos)
{
    switch (qos) {
    case ThreadQoS::UserInteractive:
        return QOS_CLASS_USER_INTERACTIVE;
    case ThreadQoS::UserInitiated:
        return QOS_CLASS_USER_INITIATED;
    case ThreadQoS::Default:
        return QOS_CLASS_DEFAULT;
    case ThreadQoS::Utility:
        return QOS_CLASS_UTILITY;
    case ThreadQoS::Background:
        return QOS_CLASS_BACKGROUND;
    }
    VERIFY_NOT_REACHED();
}

static ErrorOr<void> mach_result_to_error(kern_return_t result)
{
    if (result != KERN_SUCCESS)
        return Error::from_string_view(StringView { mach_error_string(result), strlen(mach_error_string(result)) });
    return {};
}

static ErrorOr<void> validate_relative_priority(int relative_priority)
{
    if (relative_priority > 0 || relative_priority < QOS_MIN_RELATIVE_PRIORITY)
        return Error::from_errno(EINVAL);
    return {};
}

ErrorOr<void> set_current_thread_qos(ThreadQoS qos, int relative_priority)
{
    TRY(validate_relative_priority(relative_priority));
    if (auto rc = pthread_set_qos_class_self_np(qos_class_for(qos), relative_priority); rc != 0)
        return Error::from_errno(rc);
    return {};
}

ErrorOr<void> apply_thread_qos_to_pthread_attributes(pthread_attr_t& attributes, ThreadQoS qos, int relative_priority)
{
    TRY(validate_relative_priority(relative_priority));
    if (auto rc = pthread_attr_set_qos_class_np(&attributes, qos_class_for(qos), relative_priority); rc != 0)
        return Error::from_errno(rc);
    return {};
}

ErrorOr<void> set_current_thread_to_real_time_audio()
{
    static constexpr u64 COMPUTATION_IN_NANOSECONDS = 2'000'000;
    static constexpr u64 CONSTRAINT_IN_NANOSECONDS = 10'000'000;

    mach_timebase_info_data_t timebase {};
    TRY(mach_result_to_error(mach_timebase_info(&timebase)));
    auto to_absolute_time = [&](u64 nanoseconds) {
        return static_cast<u32>(nanoseconds * timebase.denom / timebase.numer);
    };

    thread_time_constraint_policy_data_t policy {
        .period = 0,
        .computation = to_absolute_time(COMPUTATION_IN_NANOSECONDS),
        .constraint = to_absolute_time(CONSTRAINT_IN_NANOSECONDS),
        .preemptible = true,
    };
    return mach_result_to_error(thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_TIME_CONSTRAINT_POLICY,
        reinterpret_cast<thread_policy_t>(&policy), THREAD_TIME_CONSTRAINT_POLICY_COUNT));
}

}

/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Error.h>
#include <AK/Platform.h>
#include <AK/Types.h>
#include <LibCore/Export.h>

#if defined(AK_OS_MACOS)
#    include <pthread.h>
#endif

namespace Core::Platform {

// On macOS these are the QoS classes the scheduler uses to choose cores and clock speeds. Other platforms accept and
// ignore them.
enum class ThreadQoS : u8 {
    UserInteractive,
    UserInitiated,
    Default,
    Utility,
    Background,
};

#if defined(AK_OS_MACOS)

// relative_priority is 0 or negative, down to QOS_MIN_RELATIVE_PRIORITY.
// Calling pthread_setschedparam() on the same thread resets its QoS class.
CORE_API ErrorOr<void> set_current_thread_qos(ThreadQoS, int relative_priority = 0);

// Applied at pthread_create() time, so it needs no extra syscall and works inside the helper process sandboxes.
CORE_API ErrorOr<void> apply_thread_qos_to_pthread_attributes(pthread_attr_t&, ThreadQoS, int relative_priority = 0);

// For a thread that has to hand over audio every few milliseconds. The kernel holds everything that a launchd job
// without a ProcessType starts down to the utility QoS class whatever its threads ask for, and lets their timed waits
// run up to 75 ms late. Real-time threads are exempt. The thread has no QoS class afterwards.
CORE_API ErrorOr<void> set_current_thread_to_real_time_audio();

#else

inline ErrorOr<void> set_current_thread_qos(ThreadQoS, int = 0) { return {}; }
inline ErrorOr<void> set_current_thread_to_real_time_audio() { return {}; }

#endif

}

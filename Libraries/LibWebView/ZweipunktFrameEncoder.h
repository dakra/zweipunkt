/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Array.h>
#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Error.h>
#include <AK/Noncopyable.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/Optional.h>
#include <AK/Span.h>
#include <LibGfx/Forward.h>
#include <LibGfx/Rect.h>
#include <LibWebView/Export.h>

namespace WebView {

// A POSIX shared memory object that a client on this machine maps by name to read whole frames from. It is never
// resized; a larger frame gets a new segment.
class WEBVIEW_API ZweipunktSharedFrameBuffer {
    AK_MAKE_NONCOPYABLE(ZweipunktSharedFrameBuffer);
    AK_MAKE_NONMOVABLE(ZweipunktSharedFrameBuffer);

public:
    AK_ALLOC_WITH_KMALLOC;

    // The segment has room for a frame somewhat larger than the one asked for.
    static ErrorOr<NonnullOwnPtr<ZweipunktSharedFrameBuffer>> create(size_t frame_size_in_bytes);
    static ErrorOr<NonnullOwnPtr<ZweipunktSharedFrameBuffer>> create_with_exact_size(size_t);
    ~ZweipunktSharedFrameBuffer();

    ByteString const& name() const { return m_name; }
    size_t size() const { return m_size; }
    Bytes bytes() { return { m_data, m_size }; }

private:
    ZweipunktSharedFrameBuffer() = default;

    ByteString m_name;
    u8* m_data { nullptr };
    size_t m_size { 0 };
};

// Whole frames of one size in a shared memory segment, which a client on this machine reads whenever it draws, without
// the server waiting for it. The segment begins with the serial and the slot of the newest frame, which the server
// writes, and a bit for each slot that the client is reading, which the client writes.
class WEBVIEW_API ZweipunktFrameRing {
    AK_MAKE_NONCOPYABLE(ZweipunktFrameRing);
    AK_MAKE_NONMOVABLE(ZweipunktFrameRing);

public:
    AK_ALLOC_WITH_KMALLOC;

    // The newest frame, the one the client shows, and one to write to.
    static constexpr u32 slot_count = 3;

    static ErrorOr<NonnullOwnPtr<ZweipunktFrameRing>> create(Gfx::IntSize frame_size);

    ZweipunktSharedFrameBuffer const& buffer() const { return *m_buffer; }
    NonnullOwnPtr<ZweipunktSharedFrameBuffer> take_buffer() { return move(m_buffer); }
    Gfx::IntSize frame_size() const { return m_frame_size; }
    size_t offset() const { return slot_alignment; }
    size_t slot_size() const { return m_slot_size; }
    size_t row_stride() const { return m_row_stride; }
    // The serial of the newest frame.
    u64 serial() const { return m_serial; }

    // Makes the bitmap the newest frame, given what of it changed since the last call. Returns false, for the caller to
    // try again soon, while the client reads every slot that could be written to.
    bool publish(Gfx::Bitmap const&, Gfx::IntRect damage);

private:
    // NB: A GPU can use slots and rows that are aligned like this as textures, on every platform.
    static constexpr size_t slot_alignment = 16384;
    static constexpr size_t row_alignment = 256;

    ZweipunktFrameRing(NonnullOwnPtr<ZweipunktSharedFrameBuffer>, Gfx::IntSize, size_t slot_size, size_t row_stride);

    NonnullOwnPtr<ZweipunktSharedFrameBuffer> m_buffer;
    Gfx::IntSize m_frame_size;
    size_t m_slot_size { 0 };
    size_t m_row_stride { 0 };
    u64 m_serial { 0 };
    u32 m_newest_slot { 0 };
    // What each slot lacks of the newest frame.
    Array<Gfx::IntRect, slot_count> m_outdated;
};

// Turns rectangles of a presented frame into the pixel payloads of frame records: BGRA8888 rows, tightly packed.
class WEBVIEW_API ZweipunktFrameEncoder {
    AK_MAKE_NONCOPYABLE(ZweipunktFrameEncoder);
    AK_MAKE_NONMOVABLE(ZweipunktFrameEncoder);

public:
    ZweipunktFrameEncoder() = default;
    ~ZweipunktFrameEncoder();

    // Copies the rectangle into rows that are row_stride bytes apart.
    static void copy_pixels(Gfx::Bitmap const&, Gfx::IntRect, Bytes destination, size_t row_stride);

    ErrorOr<void> append_raw(ByteBuffer&, Gfx::Bitmap const&, Gfx::IntRect);
    // Appends one zstd frame that states the size of the pixels it holds, unless that would be no smaller than the
    // pixels are. Returns whether it did.
    ErrorOr<bool> append_zstd(ByteBuffer&, Gfx::Bitmap const&, Gfx::IntRect);

    // Frees the pixels kept for the next frame to compress.
    void release_scratch() { m_scratch.clear(); }

private:
    void* m_compression_context { nullptr };
    ByteBuffer m_scratch;
};

}

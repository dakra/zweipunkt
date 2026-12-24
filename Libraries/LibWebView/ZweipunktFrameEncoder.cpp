/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/StdLibExtras.h>
#include <LibGfx/Bitmap.h>
#include <LibWebView/ZweipunktFrameEncoder.h>

#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <zstd.h>

namespace WebView {

static constexpr int zstd_compression_level = 1;

static u64 s_next_segment_generation = 1;

ErrorOr<NonnullOwnPtr<ZweipunktSharedFrameBuffer>> ZweipunktSharedFrameBuffer::create(size_t frame_size_in_bytes)
{
    return create_with_exact_size(frame_size_in_bytes + frame_size_in_bytes / 4);
}

ErrorOr<NonnullOwnPtr<ZweipunktSharedFrameBuffer>> ZweipunktSharedFrameBuffer::create_with_exact_size(size_t size)
{
    auto page_size = static_cast<size_t>(::sysconf(_SC_PAGESIZE));
    size = align_up_to(size, page_size);

    // macOS limits the name to 31 bytes.
    auto name = ByteString::formatted("/ladybird-{}-{}", getpid(), s_next_segment_generation++);

    // NB: macOS rejects O_CLOEXEC here, and lets an object be sized only once.
    auto fd = ::shm_open(name.characters(), O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd < 0)
        return Error::from_syscall("shm_open"sv, errno);
    (void)::fcntl(fd, F_SETFD, FD_CLOEXEC);

    if (::ftruncate(fd, static_cast<off_t>(size)) < 0) {
        auto error = Error::from_syscall("ftruncate"sv, errno);
        ::close(fd);
        ::shm_unlink(name.characters());
        return error;
    }
#if defined(AK_OS_LINUX)
    // NB: Without memory of its own, a segment that finds /dev/shm full ends the process on the first write.
    int allocate_errno = 0;
    do {
        allocate_errno = ::posix_fallocate(fd, 0, static_cast<off_t>(size));
    } while (allocate_errno == EINTR);
    if (allocate_errno != 0) {
        ::close(fd);
        ::shm_unlink(name.characters());
        return Error::from_syscall("posix_fallocate"sv, allocate_errno);
    }
#endif

    auto* data = ::mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    auto mmap_errno = errno;
    ::close(fd);
    if (data == MAP_FAILED) {
        ::shm_unlink(name.characters());
        return Error::from_syscall("mmap"sv, mmap_errno);
    }

    auto buffer = adopt_own(*new ZweipunktSharedFrameBuffer);
    buffer->m_name = move(name);
    buffer->m_data = static_cast<u8*>(data);
    buffer->m_size = size;
    return buffer;
}

ZweipunktSharedFrameBuffer::~ZweipunktSharedFrameBuffer()
{
    ::munmap(m_data, m_size);
    ::shm_unlink(m_name.characters());
}

ErrorOr<NonnullOwnPtr<ZweipunktFrameRing>> ZweipunktFrameRing::create(Gfx::IntSize frame_size)
{
    auto row_stride = align_up_to(static_cast<size_t>(frame_size.width()) * 4, row_alignment);
    auto slot_size = align_up_to(row_stride * frame_size.height(), slot_alignment);
    auto buffer = TRY(ZweipunktSharedFrameBuffer::create_with_exact_size(slot_alignment + slot_count * slot_size));
    return adopt_own(*new ZweipunktFrameRing(move(buffer), frame_size, slot_size, row_stride));
}

ZweipunktFrameRing::ZweipunktFrameRing(NonnullOwnPtr<ZweipunktSharedFrameBuffer> buffer, Gfx::IntSize frame_size, size_t slot_size, size_t row_stride)
    : m_buffer(move(buffer))
    , m_frame_size(frame_size)
    , m_slot_size(slot_size)
    , m_row_stride(row_stride)
{
    m_outdated.fill({ {}, frame_size });
}

bool ZweipunktFrameRing::publish(Gfx::Bitmap const& bitmap, Gfx::IntRect damage)
{
    damage.intersect({ {}, m_frame_size });
    for (auto& outdated : m_outdated)
        outdated = outdated.united(damage);

    auto* newest = reinterpret_cast<u64*>(m_buffer->bytes().data());
    auto const* busy = reinterpret_cast<u32 const*>(m_buffer->bytes().data() + 8);
    // NB: The client marks a slot as busy and then looks whether it still is the newest, so a slot that is neither here
    //     is not read until it is the newest again.
    auto busy_slots = __atomic_load_n(busy, __ATOMIC_SEQ_CST);
    for (u32 slot = 0; slot < slot_count; ++slot) {
        if ((m_serial != 0 && slot == m_newest_slot) || (busy_slots & (1u << slot)) != 0)
            continue;
        auto rect = m_outdated[slot];
        auto first_pixel = offset() + slot * m_slot_size + rect.y() * m_row_stride + static_cast<size_t>(rect.x()) * 4;
        ZweipunktFrameEncoder::copy_pixels(bitmap, rect, m_buffer->bytes().slice(first_pixel), m_row_stride);
        m_outdated[slot] = {};
        m_newest_slot = slot;
        ++m_serial;
        __atomic_store_n(newest, m_serial << 8 | slot, __ATOMIC_SEQ_CST);
        return true;
    }
    return false;
}

ZweipunktFrameEncoder::~ZweipunktFrameEncoder()
{
    if (m_compression_context)
        ZSTD_freeCCtx(static_cast<ZSTD_CCtx*>(m_compression_context));
}

static bool red_is_low_byte(Gfx::Bitmap const& bitmap)
{
    return bitmap.format() == Gfx::BitmapFormat::RGBA8888 || bitmap.format() == Gfx::BitmapFormat::RGBx8888;
}

void ZweipunktFrameEncoder::copy_pixels(Gfx::Bitmap const& bitmap, Gfx::IntRect rect, Bytes destination, size_t row_stride)
{
    VERIFY(Gfx::IntRect { {}, bitmap.size() }.contains(rect));
    auto row_size = static_cast<size_t>(rect.width()) * 4;
    VERIFY(row_stride >= row_size);
    VERIFY(rect.is_empty() || destination.size() >= row_stride * (rect.height() - 1) + row_size);

    auto swaps_red_and_blue = red_is_low_byte(bitmap);
    for (int row = 0; row < rect.height(); ++row) {
        auto const* source = bitmap.scanline_u8(rect.y() + row) + static_cast<size_t>(rect.x()) * 4;
        auto* out = destination.data() + row * row_stride;
        if (!swaps_red_and_blue) {
            __builtin_memcpy(out, source, row_size);
            continue;
        }
        for (size_t offset = 0; offset < row_size; offset += 4) {
            out[offset] = source[offset + 2];
            out[offset + 1] = source[offset + 1];
            out[offset + 2] = source[offset];
            out[offset + 3] = source[offset + 3];
        }
    }
}

ErrorOr<void> ZweipunktFrameEncoder::append_raw(ByteBuffer& record, Gfx::Bitmap const& bitmap, Gfx::IntRect rect)
{
    auto size = static_cast<size_t>(rect.width()) * rect.height() * 4;
    auto offset = record.size();
    TRY(record.try_resize(offset + size));
    copy_pixels(bitmap, rect, record.bytes().slice(offset), static_cast<size_t>(rect.width()) * 4);
    return {};
}

ErrorOr<bool> ZweipunktFrameEncoder::append_zstd(ByteBuffer& record, Gfx::Bitmap const& bitmap, Gfx::IntRect rect)
{
    if (!m_compression_context) {
        auto* context = ZSTD_createCCtx();
        if (!context)
            return Error::from_string_literal("Cannot create a zstd compression context");
        ZSTD_CCtx_setParameter(context, ZSTD_c_compressionLevel, zstd_compression_level);
        m_compression_context = context;
    }

    auto size = static_cast<size_t>(rect.width()) * rect.height() * 4;
    ReadonlyBytes pixels;
    // Whole rows of a frame in the wire's pixel format are compressed where they are.
    if (!red_is_low_byte(bitmap) && rect.x() == 0 && rect.width() == bitmap.width() && bitmap.pitch() == static_cast<size_t>(rect.width()) * 4) {
        pixels = { bitmap.scanline_u8(rect.y()), size };
    } else {
        TRY(m_scratch.try_resize(size));
        copy_pixels(bitmap, rect, m_scratch.bytes(), static_cast<size_t>(rect.width()) * 4);
        pixels = m_scratch.bytes();
    }

    // NB: With room for no more than the pixels take, compression fails for pixels it would not make smaller.
    auto offset = record.size();
    TRY(record.try_resize(offset + size));
    auto compressed_size = ZSTD_compress2(static_cast<ZSTD_CCtx*>(m_compression_context), record.data() + offset, size, pixels.data(), pixels.size());
    if (ZSTD_isError(compressed_size)) {
        record.resize(offset);
        return false;
    }
    record.resize(offset + compressed_size);
    return true;
}

}

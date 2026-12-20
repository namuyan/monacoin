// Copyright (c) 2026 The Monacoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <hdrstore.h>

#include <logging.h>
#include <tinyformat.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifndef WIN32
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

// C++11 では ODR-use される static constexpr メンバーに定義が必要
constexpr uint32_t HeaderStore::NO_SLOT;
constexpr int HeaderStore::SEGMENT_SHIFT;
constexpr uint32_t HeaderStore::SEGMENT_RECORDS;
constexpr size_t HeaderStore::SEGMENT_BYTES;
constexpr size_t HeaderStore::MAX_SEGMENTS;

HeaderStore& GetHeaderStore()
{
    static HeaderStore store;
    return store;
}

[[noreturn]] static void HeaderStoreFatal(const std::string& msg)
{
    LogPrintf("*** HeaderStore: %s\n", msg);
    fprintf(stderr, "Error: HeaderStore: %s\n", msg.c_str());
    std::abort();
}

bool HeaderStore::OpenFile(const std::string& path, std::string& error)
{
#ifdef WIN32
    error = "file-backed header store is not supported on Windows";
    return false;
#else
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_size.load() != 0 || m_fd >= 0) {
        error = "header store is already in use";
        return false;
    }
    int fd = open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        error = strprintf("cannot open %s: %s", path, strerror(errno));
        return false;
    }
    // 匿名メモリに確保済みのセグメント（まだ1件も使っていない）は捨てる。
    for (auto& seg : m_segments) {
        HeaderRecord* p = seg.exchange(nullptr);
        if (p) free(p);
    }
    m_fd = fd;
    m_path = path;
    return true;
#endif
}

HeaderRecord* HeaderStore::AllocateSegment(size_t index)
{
    if (index >= MAX_SEGMENTS) {
        HeaderStoreFatal("capacity exhausted");
    }
#ifndef WIN32
    if (m_fd >= 0) {
        const off_t offset = static_cast<off_t>(index) * static_cast<off_t>(SEGMENT_BYTES);
        // 先に領域を確保しておく。疎なファイルのままだと、ディスクが満杯のときに
        // 書き込みが SIGBUS になるため。
        int ret = posix_fallocate(m_fd, offset, SEGMENT_BYTES);
        if (ret != 0) {
            HeaderStoreFatal(strprintf("cannot extend %s: %s (disk full?)", m_path, strerror(ret)));
        }
        void* p = mmap(nullptr, SEGMENT_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, m_fd, offset);
        if (p == MAP_FAILED) {
            HeaderStoreFatal(strprintf("cannot mmap %s: %s", m_path, strerror(errno)));
        }
        return static_cast<HeaderRecord*>(p);
    }
#endif
    void* p = calloc(SEGMENT_RECORDS, sizeof(HeaderRecord));
    if (!p) {
        HeaderStoreFatal("out of memory");
    }
    return static_cast<HeaderRecord*>(p);
}

uint32_t HeaderStore::Append(const HeaderRecord& rec)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const uint32_t slot = m_size.load(std::memory_order_relaxed);
    if (slot == NO_SLOT) {
        HeaderStoreFatal("capacity exhausted");
    }
    const size_t seg_index = slot >> SEGMENT_SHIFT;
    HeaderRecord* seg = m_segments[seg_index].load(std::memory_order_relaxed);
    if (!seg) {
        seg = AllocateSegment(seg_index);
        m_segments[seg_index].store(seg, std::memory_order_release);
    }
    seg[slot & (SEGMENT_RECORDS - 1)] = rec;
    m_size.store(slot + 1, std::memory_order_release);
    return slot;
}

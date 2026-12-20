// Copyright (c) 2026 The Monacoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <mmappool.h>

#include <logging.h>
#include <tinyformat.h>

#include <algorithm>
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
constexpr size_t MmapPool::OBJECTS_PER_SEGMENT;
constexpr size_t MmapPool::ALIGNMENT;

MmapPool& GetBlockIndexPool()
{
    static MmapPool pool("blockindex");
    return pool;
}

MmapPool& GetBlockMapNodePool()
{
    static MmapPool pool("blockmap");
    return pool;
}

[[noreturn]] static void MmapPoolFatal(const char* name, const std::string& msg)
{
    LogPrintf("*** MmapPool(%s): %s\n", name, msg);
    fprintf(stderr, "Error: MmapPool(%s): %s\n", name, msg.c_str());
    std::abort();
}

bool MmapPool::OpenFile(const std::string& path, std::string& error)
{
#ifdef WIN32
    error = "file-backed pool is not supported on Windows";
    return false;
#else
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_segments.empty() || m_fd >= 0) {
        error = strprintf("pool %s is already in use", m_name);
        return false;
    }
    int fd = open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        error = strprintf("cannot open %s: %s", path, strerror(errno));
        return false;
    }
    m_fd = fd;
    m_path = path;
    return true;
#endif
}

char* MmapPool::AllocateSegment()
{
    const size_t bytes = m_object_size * OBJECTS_PER_SEGMENT;
#ifndef WIN32
    if (m_fd >= 0) {
        const off_t offset = static_cast<off_t>(m_segments.size()) * static_cast<off_t>(bytes);
        // 疎なファイルのままだと、ディスクが満杯のときに書き込みが SIGBUS になるため先に確保する
        int ret = posix_fallocate(m_fd, offset, bytes);
        if (ret != 0) {
            MmapPoolFatal(m_name, strprintf("cannot extend %s: %s (disk full?)", m_path, strerror(ret)));
        }
        void* p = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, m_fd, offset);
        if (p == MAP_FAILED) {
            MmapPoolFatal(m_name, strprintf("cannot mmap %s: %s", m_path, strerror(errno)));
        }
        return static_cast<char*>(p);
    }
#endif
    void* p = calloc(OBJECTS_PER_SEGMENT, m_object_size);
    if (!p) {
        MmapPoolFatal(m_name, "out of memory");
    }
    return static_cast<char*>(p);
}

void* MmapPool::Allocate(size_t size)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_requested_size == 0) {
        if (size == 0) return nullptr;
        m_requested_size = size;
        // フリーリストのポインタを置けるだけの大きさは必要
        const size_t min_size = std::max(size, sizeof(void*));
        m_object_size = (min_size + ALIGNMENT - 1) / ALIGNMENT * ALIGNMENT;
    } else if (size != m_requested_size) {
        return nullptr;
    }
    void* p;
    if (m_free_list) {
        p = m_free_list;
        m_free_list = *static_cast<void**>(p);
    } else {
        if (m_used_in_last == OBJECTS_PER_SEGMENT) {
            m_segments.push_back(AllocateSegment());
            m_used_in_last = 0;
        }
        p = m_segments.back() + m_used_in_last * m_object_size;
        ++m_used_in_last;
    }
    ++m_in_use;
    return p;
}

void MmapPool::Free(void* p)
{
    if (!p) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    *static_cast<void**>(p) = m_free_list;
    m_free_list = p;
    --m_in_use;
}

size_t MmapPool::ObjectSize() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_object_size;
}

size_t MmapPool::RequestedSize() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_requested_size;
}

size_t MmapPool::InUse() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_in_use;
}

bool MmapPool::IsFileBacked() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_fd >= 0;
}

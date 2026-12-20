// Copyright (c) 2026 The Monacoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_MMAPPOOL_H
#define BITCOIN_MMAPPOOL_H

// 省メモリ版: 固定長オブジェクトのプール。
//
// - オブジェクトの大きさは、最初の Allocate() で渡された大きさに固定する。
//   それと違う大きさの要求には nullptr を返す（呼び出し側は通常の確保へ回す）。
// - 領域は「セグメント」（OBJECTS_PER_SEGMENT 個ずつ）に分けて確保し、確保した
//   セグメントは解放・移動しない（ポインタが変わらない）。
// - Free() したものはフリーリストで再利用する。
// - 既定では匿名メモリに置く。OpenFile() すると、セグメントをファイルの MAP_SHARED
//   領域に置くようになり、冷たいページは OS がファイルへ書き戻して捨てられる。
// - ファイルは起動のたびに作り直す（中身は永続化しない。正本は blocks/index）。

#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

class MmapPool
{
public:
    static constexpr size_t OBJECTS_PER_SEGMENT = size_t{1} << 20;
    static constexpr size_t ALIGNMENT = 8;

    explicit MmapPool(const char* name) : m_name(name) {}
    ~MmapPool() = default; // セグメントはプロセス終了まで保持する（意図的に解放しない）
    MmapPool(const MmapPool&) = delete;
    MmapPool& operator=(const MmapPool&) = delete;

    /**
     * セグメントをファイル（path）上の mmap 領域に置くよう切り替える。ファイルは作り直す。
     * まだ1つも確保していないときだけ呼べる。失敗したら false（匿名メモリのまま）。
     */
    bool OpenFile(const std::string& path, std::string& error);

    //! size バイトのオブジェクトを確保する。プールの大きさと違えば nullptr。
    void* Allocate(size_t size);

    //! Allocate() で確保したものを返す。
    void Free(void* p);

    //! プールのオブジェクトの大きさ（ALIGNMENT に切り上げたもの。まだ決まっていなければ 0）。
    size_t ObjectSize() const;
    //! 最初に要求された大きさ（まだ決まっていなければ 0）。
    size_t RequestedSize() const;
    //! 使用中のオブジェクトの数。
    size_t InUse() const;
    bool IsFileBacked() const;

private:
    char* AllocateSegment();

    const char* const m_name;
    mutable std::mutex m_mutex;
    size_t m_object_size{0};   // ALIGNMENT に切り上げた大きさ
    size_t m_requested_size{0}; // 最初に要求された大きさ
    std::vector<char*> m_segments;
    size_t m_used_in_last{OBJECTS_PER_SEGMENT}; // 最後のセグメントで使った数
    void* m_free_list{nullptr};
    size_t m_in_use{0};
    int m_fd{-1};
    std::string m_path;
};

//! CBlockIndex 用のプール。
MmapPool& GetBlockIndexPool();
//! BlockMap（unordered_map）のノード用のプール。
MmapPool& GetBlockMapNodePool();

/**
 * BlockMap のノードを GetBlockMapNodePool() から確保するアロケータ。
 * 1個ずつの確保（ノード）だけをプールへ回し、それ以外（バケット配列など）は
 * std::allocator で確保する。
 */
template <typename T>
struct BlockMapAllocator {
    typedef T value_type;

    BlockMapAllocator() noexcept = default;
    template <typename U>
    BlockMapAllocator(const BlockMapAllocator<U>&) noexcept {}

    T* allocate(size_t n)
    {
        if (n == 1) {
            if (void* p = GetBlockMapNodePool().Allocate(sizeof(T))) return static_cast<T*>(p);
        }
        return std::allocator<T>().allocate(n);
    }

    void deallocate(T* p, size_t n) noexcept
    {
        if (n == 1 && sizeof(T) == GetBlockMapNodePool().RequestedSize()) {
            GetBlockMapNodePool().Free(p);
            return;
        }
        std::allocator<T>().deallocate(p, n);
    }

    template <typename U>
    bool operator==(const BlockMapAllocator<U>&) const noexcept { return true; }
    template <typename U>
    bool operator!=(const BlockMapAllocator<U>&) const noexcept { return false; }
};

#endif // BITCOIN_MMAPPOOL_H

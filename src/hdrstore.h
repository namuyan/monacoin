// Copyright (c) 2026 The Monacoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_HDRSTORE_H
#define BITCOIN_HDRSTORE_H

// 省メモリ版: ブロックヘッダーのフィールドを CBlockIndex から追い出して置く場所。
//
// - 80 バイト固定長のレコード（HeaderRecord）をスロット番号で引く。
// - レコードは「セグメント」（SEGMENT_RECORDS 件ずつ）に分けて確保し、確保した
//   セグメントは決して解放・移動しない。そのため読み取りはロック不要。
// - 一度書いたレコードは変更しない（書き換えは新しいスロットへのコピーで行う）。
// - 既定では匿名メモリに置く。OpenFile() するとファイルを MAP_SHARED で mmap した
//   領域に置くようになり、冷たいページは OS がファイルへ書き戻して捨てられる
//   （swap が無くても回収できる）。
// - ファイルは起動のたびに作り直すキャッシュで、正本は blocks/index（LevelDB）。

#include <uint256.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

class CBlockHeader;

struct HeaderRecord {
    int32_t nVersion{0};
    uint256 hashPrevBlock{};
    uint256 hashMerkleRoot{};
    uint32_t nTime{0};
    uint32_t nBits{0};
    uint32_t nNonce{0};
};
static_assert(sizeof(HeaderRecord) == 80, "HeaderRecord must be 80 bytes");

class HeaderStore
{
public:
    static constexpr uint32_t NO_SLOT = 0xffffffff;
    static constexpr int SEGMENT_SHIFT = 20;                                // 1 セグメント = 2^20 件（80MiB）
    static constexpr uint32_t SEGMENT_RECORDS = uint32_t{1} << SEGMENT_SHIFT;
    static constexpr size_t SEGMENT_BYTES = size_t{SEGMENT_RECORDS} * sizeof(HeaderRecord);
    static constexpr size_t MAX_SEGMENTS = 256;                             // 最大 2.6 億件

    HeaderStore() = default;
    ~HeaderStore() = default; // セグメントはプロセス終了まで保持する（意図的に解放しない）
    HeaderStore(const HeaderStore&) = delete;
    HeaderStore& operator=(const HeaderStore&) = delete;

    /**
     * レコードをファイル（path）上の mmap 領域に置くよう切り替える。
     * ファイルは作り直す（既存の内容は捨てる）。まだ1件も追加していないときだけ呼べる。
     * 失敗したら false を返し、error に理由を入れる（匿名メモリのまま）。
     */
    bool OpenFile(const std::string& path, std::string& error);

    //! レコードを追加してスロット番号を返す。容量やディスクが尽きたら異常終了する。
    uint32_t Append(const HeaderRecord& rec);

    //! スロットのレコードを返す（ロック不要）。
    const HeaderRecord& Get(uint32_t slot) const
    {
        const HeaderRecord* seg = m_segments[slot >> SEGMENT_SHIFT].load(std::memory_order_acquire);
        return seg[slot & (SEGMENT_RECORDS - 1)];
    }

    uint32_t Size() const { return m_size.load(std::memory_order_acquire); }
    bool IsFileBacked() const { return m_fd >= 0; }
    std::string GetPath() const { return m_path; }

private:
    HeaderRecord* AllocateSegment(size_t index);

    std::mutex m_mutex; // Append とセグメント確保を直列化する
    std::array<std::atomic<HeaderRecord*>, MAX_SEGMENTS> m_segments{};
    std::atomic<uint32_t> m_size{0};
    int m_fd{-1};
    std::string m_path;
};

//! プロセス全体で1つのヘッダーストア。
HeaderStore& GetHeaderStore();

//! -hdrstore の既定値（ファイルを使うかどうか）。
#ifdef WIN32
static constexpr bool DEFAULT_HDRSTORE = false;
#else
static constexpr bool DEFAULT_HDRSTORE = true;
#endif

#endif // BITCOIN_HDRSTORE_H

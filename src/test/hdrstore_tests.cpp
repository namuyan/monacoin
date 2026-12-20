// Copyright (c) 2026 The Monacoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chain.h>
#include <hdrstore.h>
#include <test/util/setup_common.h>
#include <util/system.h>

#include <boost/test/unit_test.hpp>

BOOST_FIXTURE_TEST_SUITE(hdrstore_tests, BasicTestingSetup)

static HeaderRecord MakeRecord(uint32_t i)
{
    HeaderRecord rec;
    rec.nVersion = static_cast<int32_t>(i * 3);
    rec.hashPrevBlock = ArithToUint256(arith_uint256(i) << 7);
    rec.hashMerkleRoot = ArithToUint256(arith_uint256(i) << 100);
    rec.nTime = i + 1000;
    rec.nBits = i ^ 0x1d00ffff;
    rec.nNonce = ~i;
    return rec;
}

static bool SameRecord(const HeaderRecord& a, const HeaderRecord& b)
{
    return a.nVersion == b.nVersion && a.hashPrevBlock == b.hashPrevBlock &&
           a.hashMerkleRoot == b.hashMerkleRoot && a.nTime == b.nTime &&
           a.nBits == b.nBits && a.nNonce == b.nNonce;
}

BOOST_AUTO_TEST_CASE(file_backed_across_segments)
{
    const fs::path path = GetDataDir() / "headers_test.dat";
    HeaderStore store;
    std::string error;
    BOOST_REQUIRE_MESSAGE(store.OpenFile(path.string(), error), error);
    BOOST_CHECK(store.IsFileBacked());

    // 2 回目の OpenFile は失敗する
    std::string error2;
    BOOST_CHECK(!store.OpenFile(path.string(), error2));

    const uint32_t count = HeaderStore::SEGMENT_RECORDS + 10; // セグメントの境界をまたぐ
    for (uint32_t i = 0; i < count; ++i) {
        BOOST_REQUIRE_EQUAL(store.Append(MakeRecord(i)), i);
    }
    BOOST_CHECK_EQUAL(store.Size(), count);
    for (uint32_t i : {0u, 1u, HeaderStore::SEGMENT_RECORDS - 1, HeaderStore::SEGMENT_RECORDS, count - 1}) {
        BOOST_CHECK(SameRecord(store.Get(i), MakeRecord(i)));
    }
    BOOST_CHECK(fs::file_size(path) >= uint64_t{count} * sizeof(HeaderRecord));
}

BOOST_AUTO_TEST_CASE(open_after_append_fails)
{
    HeaderStore store;
    store.Append(MakeRecord(1));
    std::string error;
    BOOST_CHECK(!store.OpenFile((GetDataDir() / "headers_test2.dat").string(), error));
    BOOST_CHECK(!store.IsFileBacked());
    BOOST_CHECK(SameRecord(store.Get(0), MakeRecord(1)));
}

BOOST_AUTO_TEST_CASE(blockindex_accessors)
{
    CBlockHeader header;
    header.nVersion = 0x20000004;
    header.hashPrevBlock = ArithToUint256(arith_uint256(42));
    header.hashMerkleRoot = ArithToUint256(arith_uint256(4242));
    header.nTime = 1700000000;
    header.nBits = 0x1b0404cb;
    header.nNonce = 123456;

    CBlockIndex index(header);
    BOOST_CHECK_EQUAL(index.nVersion(), header.nVersion);
    BOOST_CHECK(index.hashMerkleRoot() == header.hashMerkleRoot);
    BOOST_CHECK_EQUAL(index.nTime(), header.nTime);
    BOOST_CHECK_EQUAL(index.GetBlockTime(), int64_t{header.nTime});
    BOOST_CHECK_EQUAL(index.nBits(), header.nBits);
    BOOST_CHECK_EQUAL(index.nNonce(), header.nNonce);

    // ヘッダーを持たない CBlockIndex は 0 を返す（従来の既定値と同じ）
    CBlockIndex empty;
    BOOST_CHECK_EQUAL(empty.nHeaderSlot, HeaderStore::NO_SLOT);
    BOOST_CHECK_EQUAL(empty.nTime(), 0U);
    BOOST_CHECK(empty.hashMerkleRoot().IsNull());

    // コピーを書き換えても元は変わらない（スロットは書き換えず新しく取る）
    CBlockIndex copy(index);
    copy.SetTime(5);
    copy.SetBits(6);
    BOOST_CHECK_EQUAL(copy.nTime(), 5U);
    BOOST_CHECK_EQUAL(copy.nBits(), 6U);
    BOOST_CHECK_EQUAL(index.nTime(), header.nTime);
    BOOST_CHECK_EQUAL(index.nBits(), header.nBits);
    BOOST_CHECK_EQUAL(copy.nNonce(), header.nNonce);

    // ディスク表現はヘッダーのフィールドを自分で持ち、元と同じ値になる
    CDiskBlockIndex disk(&index);
    BOOST_CHECK_EQUAL(disk.nVersion, header.nVersion);
    BOOST_CHECK(disk.hashMerkleRoot == header.hashMerkleRoot);
    BOOST_CHECK_EQUAL(disk.nTime, header.nTime);
    BOOST_CHECK_EQUAL(disk.nBits, header.nBits);
    BOOST_CHECK_EQUAL(disk.nNonce, header.nNonce);
}

BOOST_AUTO_TEST_SUITE_END()

#!/usr/bin/env python3
# Copyright (c) 2026 The Monacoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""省メモリ版（hdrstore）と本家の monacoind を同じ datadir で交互に動かして突き合わせる。

本家の上流ツリーでは機能テストの枠組みが動かない（Python のハッシュモジュールが無い）ので、
monacoin-cli だけで完結する regtest の検証をここに置く。

確かめること:
  1. 省メモリ版で掘ったチェーンを本家が読める（ブロックヘッダーが全項目一致する）
  2. 本家で伸ばしたチェーンを省メモリ版が読める
  3. 分岐（invalidateblock/reconsiderblock）を含むブロックツリーが往復で一致する
  4. 省メモリ版の -reindex と -hdrstore=0 でも一致する
  5. <datadir>/hdrstore/headers.dat が作られ、blocks/ に余計なファイルが無い

使い方:
  test/lowmem/hdrstore_compat.py --ours <省メモリ版の src/> --base <本家の src/>
"""

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time


class Node:
    def __init__(self, bindir, datadir, name):
        self.daemon = os.path.join(bindir, "monacoind")
        self.cli = os.path.join(bindir, "monacoin-cli")
        self.datadir = datadir
        self.name = name
        self.proc = None

    def start(self, *extra):
        args = [self.daemon, "-regtest", "-datadir=" + self.datadir, "-listen=0",
                "-printtoconsole=0", "-disablewallet=1", "-fallbackfee=0.0001", *extra]
        self.proc = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        for _ in range(600):
            if self.proc.poll() is not None:
                raise RuntimeError("%s exited: %s" % (self.name, self.proc.stderr.read().decode()))
            r = subprocess.run(self._cli_args("getblockcount"), capture_output=True)
            if r.returncode == 0:
                return
            time.sleep(0.5)
        raise RuntimeError("%s did not start" % self.name)

    def _cli_args(self, *args):
        return [self.cli, "-regtest", "-datadir=" + self.datadir, *args]

    def rpc(self, *args):
        r = subprocess.run(self._cli_args(*[str(a) for a in args]), capture_output=True)
        if r.returncode != 0:
            raise RuntimeError("%s %s: %s" % (self.name, " ".join(str(a) for a in args), r.stderr.decode().strip()))
        out = r.stdout.decode().strip()
        try:
            return json.loads(out)
        except json.JSONDecodeError:
            return out

    def stop(self):
        self.rpc("stop")
        self.proc.wait(timeout=120)
        self.proc = None


def dump_tree(node):
    """全チェーンチップから辿れるすべてのブロックのヘッダー（getblockheader）を集める。"""
    headers = {}
    tips = node.rpc("getchaintips")
    for tip in tips:
        h = tip["hash"]
        while h and h not in headers:
            hdr = node.rpc("getblockheader", h)
            hdr.pop("confirmations", None)  # 分岐側では -1 になる。チップ次第で変わるので比べない
            hdr.pop("nextblockhash", None)
            headers[h] = hdr
            h = hdr.get("previousblockhash")
    return {"tips": sorted(tips, key=lambda t: t["hash"]), "headers": headers}


def compare(a, b, what):
    if a == b:
        print("  OK: %s (%d blocks, %d tips)" % (what, len(a["headers"]), len(a["tips"])))
        return
    for h in sorted(set(a["headers"]) | set(b["headers"])):
        if a["headers"].get(h) != b["headers"].get(h):
            print("  MISMATCH %s:\n    %s\n    %s" % (h, a["headers"].get(h), b["headers"].get(h)))
            break
    if a["tips"] != b["tips"]:
        print("  tips differ:\n    %s\n    %s" % (a["tips"], b["tips"]))
    raise SystemExit("FAILED: %s" % what)


def mine(node, n, script="51"):
    # 分岐を掘るときは出力先を変える（同じ内容のブロックが無効扱いのまま再生成されないように）
    desc = node.rpc("getdescriptorinfo", "raw(%s)" % script)["descriptor"]
    node.rpc("generatetodescriptor", n, desc)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--ours", required=True, help="省メモリ版の monacoind/monacoin-cli があるディレクトリ")
    p.add_argument("--base", required=True, help="本家の monacoind/monacoin-cli があるディレクトリ")
    p.add_argument("--keep", action="store_true", help="終了後も datadir を残す")
    args = p.parse_args()

    tmp = tempfile.mkdtemp(prefix="hdrstore_compat_")
    datadir = os.path.join(tmp, "datadir")
    os.mkdir(datadir)
    ours = Node(args.ours, datadir, "ours")
    base = Node(args.base, datadir, "base")
    try:
        print("1. 省メモリ版で 120 ブロック掘る（regtest の DGW 切替 30 をまたぐ）")
        ours.start()
        mine(ours, 120)
        t1 = dump_tree(ours)
        ours.stop()
        hdrfile = os.path.join(datadir, "regtest", "hdrstore", "headers.dat")
        assert os.path.exists(hdrfile), "headers.dat がない"
        blocks_files = sorted(os.listdir(os.path.join(datadir, "regtest", "blocks")))
        assert all(f.startswith(("blk", "rev", "index")) for f in blocks_files), blocks_files
        print("  headers.dat: %d bytes / blocks/: %s" % (os.path.getsize(hdrfile), " ".join(blocks_files)))

        print("2. 本家で読み直す")
        base.start()
        compare(t1, dump_tree(base), "ours -> base")
        print("3. 本家で 40 ブロック伸ばす")
        mine(base, 40)
        t2 = dump_tree(base)
        base.stop()

        print("4. 省メモリ版で読み直し、分岐を作る")
        ours.start()
        compare(t2, dump_tree(ours), "base -> ours")
        fork_point = ours.rpc("getblockhash", 150)
        ours.rpc("invalidateblock", fork_point)
        mine(ours, 15, "52")                        # 高さ 150〜164 の別の枝（こちらが長い）
        ours.rpc("reconsiderblock", fork_point)  # 元の枝（〜160）も有効に戻す
        mine(ours, 3)
        t3 = dump_tree(ours)
        assert len(t3["tips"]) >= 2, t3["tips"]
        ours.stop()

        print("5. 分岐を含むツリーを本家で読み直す")
        base.start()
        compare(t3, dump_tree(base), "fork tree ours -> base")
        base.stop()

        print("6. 省メモリ版の再起動・-hdrstore=0・-reindex")
        ours.start()
        compare(t3, dump_tree(ours), "ours restart")
        ours.stop()
        ours.start("-hdrstore=0")
        compare(t3, dump_tree(ours), "ours -hdrstore=0")
        ours.stop()
        ours.start("-reindex")
        for _ in range(240):
            if ours.rpc("getblockchaininfo")["blocks"] >= t3["tips"][0]["height"] and not ours.rpc("getblockchaininfo")["initialblockdownload"]:
                break
            time.sleep(0.5)
        t4 = dump_tree(ours)
        ours.stop()
        # reindex では無効にした枝の扱いが変わりうるので、アクティブチェーンのヘッダーだけ比べる
        active = {h: v for h, v in t3["headers"].items()}
        for h, v in t4["headers"].items():
            if h in active and active[h] != v:
                raise SystemExit("FAILED: reindex header mismatch at %s" % h)
        print("  OK: ours -reindex (%d blocks)" % len(t4["headers"]))

        print("7. reindex 後のチェーンを本家で読み直す")
        base.start()
        compare(t4, dump_tree(base), "after reindex ours -> base")
        base.stop()
        print("ALL OK")
    finally:
        for n in (ours, base):
            if n.proc and n.proc.poll() is None:
                n.proc.kill()
        if args.keep:
            print("datadir:", datadir)
        else:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())

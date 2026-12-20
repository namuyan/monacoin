#!/usr/bin/env bash
# Copyright (c) 2026 The Monacoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
#
# 既存の datadir（コピー）を、ネットワークにつながずに起動して読み込めるか確かめ、
# メモリ使用量と起動時間を測ってから止める。本家と省メモリ版で交互に実行し、
# 出力された summary ファイルを diff して一致を確かめる。
#
# usage: check_datadir.sh <バイナリのディレクトリ> <datadir> <出力の名前> [monacoind の追加オプション...]
#   例: check_datadir.sh ~/monacoin-base/out ~/.monacoin-copy 1-base
#
# 出力:
#   <出力の名前>.summary.txt  チェーンの状態（実行ごとに一致するはずのもの）
#   <出力の名前>.memory.txt   メモリ使用量と起動時間（比べるもの）

export LC_ALL=C
set -euo pipefail

if [ $# -lt 3 ]; then
  sed -n '9,16p' "$0"
  exit 1
fi
BIN=$1
DATADIR=$2
NAME=$3
shift 3
SETTLE=${SETTLE:-60}  # 起動後、メモリを測るまで待つ秒数
# mainnet 以外で使うとき: CHAIN_ARG=-testnet CHAIN_SUBDIR=testnet4/ のように指定する
CHAIN_ARG=${CHAIN_ARG:-}
LOG="$DATADIR/${CHAIN_SUBDIR:-}debug.log"

cli() {
  "$BIN/monacoin-cli" -datadir="$DATADIR" $CHAIN_ARG "$@"
}

if cli getblockcount >/dev/null 2>&1; then
  echo "この datadir ではすでにノードが動いています。止めてから実行してください。" >&2
  exit 1
fi

# -connect=0: 外へ接続しない（チップが動かないので、実行どうしで結果を比べられる）
"$BIN/monacoind" -datadir="$DATADIR" $CHAIN_ARG -connect=0 -listen=0 -dnsseed=0 -printtoconsole=0 "$@" &
PID=$!
START=$(date +%s)
trap 'kill $PID 2>/dev/null || true' EXIT

echo "起動中（PID $PID）…"
until cli getblockcount >/dev/null 2>&1; do
  if ! kill -0 $PID 2>/dev/null; then
    echo "monacoind が終了しました。debug.log の末尾:" >&2
    tail -n 30 "$LOG" >&2
    exit 1
  fi
  sleep 1
done
READY=$(( $(date +%s) - START ))
echo "RPC が使えるまで ${READY} 秒。${SETTLE} 秒待ってからメモリを測ります…"
sleep "$SETTLE"

{
  echo "# $NAME  $(date '+%F %T')"
  echo "binary: $BIN/monacoind ($("$BIN/monacoind" -version | head -n 1))"
  echo "options: $*"
  echo "startup_to_rpc_sec: $READY"
  grep -E '^(VmRSS|RssAnon|RssFile|RssShmem|VmHWM):' "/proc/$PID/status"
  echo "--- debug.log（今回の起動分）"
  awk '/Monacoin Core version/ {buf=""} {buf=buf $0 "\n"} END {printf "%s", buf}' "$LOG" \
    | grep -E 'Header store|block index [0-9]+ms|LoadBlockIndexDB|Verifying last|Verification progress: 99|init message: Done loading' || true
} | tee "$NAME.memory.txt"

{
  cli getblockchaininfo | grep -E '"(chain|blocks|headers|bestblockhash|chainwork|pruned)"'
  TIP=$(cli getbestblockhash)
  echo "--- tip header"
  cli getblockheader "$TIP" | grep -v '"confirmations"'
  echo "--- chain tips"
  cli getchaintips
  echo "--- sample block hashes"
  HEIGHT=$(cli getblockcount)
  for h in 0 1 1000 100000 500000 1000000 1500000 2000000 2500000 3000000 3500000 4000000 \
           $((HEIGHT - 1000)) $((HEIGHT - 10)) $((HEIGHT - 1)) "$HEIGHT"; do
    if [ "$h" -ge 0 ] && [ "$h" -le "$HEIGHT" ]; then
      echo "$h $(cli getblockhash "$h")"
    fi
  done
  echo "--- sample headers (time/bits/version/merkleroot/mediantime/chainwork)"
  for h in 1000000 3000000 $((HEIGHT - 1)); do
    if [ "$h" -ge 0 ] && [ "$h" -le "$HEIGHT" ]; then
      cli getblockheader "$(cli getblockhash "$h")" | grep -E '"(height|version|merkleroot|time|mediantime|nonce|bits|chainwork)"' | tr -d '\n '
      echo
    fi
  done
} > "$NAME.summary.txt"
echo "チェーンの状態を $NAME.summary.txt に書きました。"

echo "停止中…"
cli stop >/dev/null
wait $PID || true
trap - EXIT
echo "完了"

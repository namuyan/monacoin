省メモリ版 Monacoin Core（個人用フォーク）
=========================================

このリポジトリは [Monacoin Core](https://github.com/monacoinproject/monacoin) の個人用フォークです。

自宅サーバーで動かしている monacoind のメモリ消費量が気になったので、フォークして改造しています。
Monacoin はブロック間隔が 90 秒と短く、ブロック数が Bitcoin の約 6.7 倍あります。
そのため、全ブロックのインデックス（ブロックヘッダー）をメモリに持つ設計の影響が大きく、
これをディスクへ追い出すことでメモリ使用量を減らすのが目的です。

注意
----

- **本家（monacoinproject/monacoin）へ取り込んでもらう意図はありません。**
  ブロックインデックスはコードの根幹にあたる部分で、Bitcoin Core でもメモリから外すかどうかは
  まだ議論が続いている（例: bitcoin/bitcoin#24760、#35612）部位です。
- **利用は自己責任でお願いします。** サポートはありません。配布用のリリースバイナリも作りません。
- 作業ブランチは `mem-header-offload`（上流の `master-0.20.6` から分岐）です。

変更内容
--------

- `CBlockIndex` からブロックヘッダーのフィールド（nVersion・hashMerkleRoot・nTime・nBits・nNonce、
  計 48 バイト）を外し、datadir 直下のヘッダーストア `hdrstore/headers.dat` に置くようにしました。
  `CBlockIndex` は 152 バイトから 104 バイトになります。
- ヘッダーストアは 80 バイト固定長のレコードを並べたファイルを mmap で読みます。
  冷たいページは OS がファイルへ書き戻して捨てられるので、swap が無くても回収できます。
  ファイルは 80MiB 単位で確保します（mainnet で約 400MiB）。
- さらに `CBlockIndex` 本体と、ブロックのハッシュから引く表（`BlockMap`）のノードも、
  同じ仕組みで `hdrstore/blockindex.dat`・`hdrstore/blockmap.dat` に置きます
  （`CBlockIndex` のクラス専用の `operator new` と、`BlockMap` のアロケータで実現）。
- `hdrstore/` の 3 つのファイルは mainnet で合わせて約 1.2GB になります（SSD に置くことを想定）。
- これらのファイルは起動のたびに `blocks/index` から作り直すキャッシュです。
  `blocks/`・`chainstate/` のフォーマットは変えていないので、本家の monacoind と
  同じ datadir を交互に使えます（reindex 不要。`test/lowmem/hdrstore_compat.py` で確認）。
- 起動オプション `-hdrstore=0` で、これらをファイルではなく匿名メモリに置きます
  （メモリは減りませんが、問題が起きたときの退避路です）。

実測（mainnet）
--------------

2026-12 時点の mainnet（約 419 万ブロック、`txindex=1`、`dbcache=80`）の datadir のコピーで、
ネットワークにつながずに起動して測りました（`test/lowmem/check_datadir.sh`）。

| | 本家 v0.20.6 | ヘッダーのみ追い出し | 現在の版 |
|---|---|---|---|
| RssAnon（匿名メモリ） | 1,233MB | 1,037MB | **316MB** |
| RssFile（OS が回収できる分） | 597MB | 925MB | 1,580MB |
| 起動してから RPC が使えるまで | 14 秒 | 14 秒 | 13 秒 |
| `getchaintips`（全ブロックを走査） | 0.43 秒 | 0.42 秒 | 0.32 秒 |
| 起動時の SSD への書き込み | 0.1MB | 336MB | 1,145MB |

- 匿名メモリは本家より約 917MB（74%）減りました。起動時間と `getchaintips` の速さは落ちていません。
- 代わりに、起動のたびに `hdrstore/` の作り直しで SSD へ約 1.1GB 書き込みます。
- 本家 → 省メモリ版 → 本家の順に同じ datadir で起動して、チェーンの状態が一致することを確かめました。
  省メモリ版でネットワークにつないで新しいブロックを取り込んだあとも、本家で読めました。

メモリ使用量を確かめるときは、`ps` の RSS ではなく `/proc/<pid>/status` の `RssAnon` を見てください。
mmap したファイルのページは `RssFile` に数えられ、空きメモリがある間は OS が残しておきますが、
必要になれば捨てられます。

ビルド（Docker）
---------------

ホストに開発用のライブラリを入れずに済むよう、Docker の中でビルドしてバイナリだけを取り出します。
`depends/` で依存ライブラリ（boost・libevent・zeromq・Berkeley DB 4.8）を静的リンクするので、
出来上がった `monacoind` は glibc 2.31 以降の x86_64 Linux ならホストでそのまま動きます。
ウォレットのフォーマットも本家のリリース版と同じです。

必要なもの: Docker（BuildKit が使えるもの。最近の Docker なら既定で有効）

```sh
git clone -b mem-header-offload https://github.com/namuyan/monacoin.git
cd monacoin
DOCKER_BUILDKIT=1 docker build \
    -f contrib/lowmem-docker/Dockerfile \
    --build-arg JOBS=$(nproc) \
    --output type=local,dest=./out .
```

`./out/` に次のファイルが出力されます。

- `monacoind`
- `monacoin-cli`
- `monacoin-tx`
- `monacoin-wallet`

補足:

- 初回は依存ライブラリのビルドに時間がかかります（2 コアで数十分）。
  2 回目以降はソースを直しても依存ライブラリの層は Docker のキャッシュが効きます。
- 依存ライブラリのソースは、元の配布元から取れないとき
  `https://bitcoincore.org/depends-sources` から取得します（boost 1.70 など）。
- テストを実行する場合は、`--enable-tests` を付けてビルド用のステージをイメージにし、
  コンテナ内で実行します（Monacoin Core はテストのビルドが既定で無効です）。

  ```sh
  docker build -f contrib/lowmem-docker/Dockerfile --target build \
      --build-arg CONFIGURE_FLAGS=--enable-tests -t monacoin-lowmem-build .
  docker run --rm monacoin-lowmem-build src/test/test_monacoin
  ```

  上流のツリーでは Python の機能テスト（`test/functional/`）は動きません。
  代わりに、本家と省メモリ版を regtest の同じ datadir で交互に動かして突き合わせる
  `test/lowmem/hdrstore_compat.py` を用意しています。

  ```sh
  test/lowmem/hdrstore_compat.py --ours <省メモリ版のバイナリのディレクトリ> --base <本家のバイナリのディレクトリ>
  ```

- 上流にあるテスト用のイメージ（`contrib/docker/`）はそのまま残しています。

ライセンス
----------

本家と同じく MIT ライセンスです。[COPYING](COPYING) を参照してください。

元の README は [doc/README.upstream.md](doc/README.upstream.md) にあります。

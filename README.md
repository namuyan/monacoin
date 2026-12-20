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

変更内容（予定）
----------------

- `CBlockIndex` からブロックヘッダーのフィールドを外し、datadir 直下の
  ヘッダーストア（`hdrstore/headers.dat`、mmap で読む平ファイル）から読むようにします。
- ヘッダーストアは `blocks/index` から作り直せるキャッシュです。
  `blocks/`・`chainstate/` のフォーマットは変えないので、本家の monacoind と
  同じ datadir を交互に使えること（reindex 不要）を目標にしています。
- 起動オプション `-hdrstore=0` で従来どおりの動作に戻せるようにします。

進み具合によって内容は変わります。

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
- テストを実行する場合は、ビルド用のステージをイメージにしてからコンテナ内で実行します。

  ```sh
  docker build -f contrib/lowmem-docker/Dockerfile --target build -t monacoin-lowmem-build .
  docker run --rm monacoin-lowmem-build make check
  docker run --rm monacoin-lowmem-build test/functional/test_runner.py
  ```

- 上流にあるテスト用のイメージ（`contrib/docker/`）はそのまま残しています。

ライセンス
----------

本家と同じく MIT ライセンスです。[COPYING](COPYING) を参照してください。

元の README は [doc/README.upstream.md](doc/README.upstream.md) にあります。

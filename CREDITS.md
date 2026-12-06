# クレジット

## 基板（ハードウェア）

MusashiRipper は、CheapDumperJP の基板の上で動きます。ピンの配線（`firmware/src/board_cheapdumperjp.c` の表）は、CheapDumperJP の回路図から読み取りました。

- 回路図：[PepperCat-YamanekoVillage/CheapDumperJP](https://github.com/PepperCat-YamanekoVillage/CheapDumperJP) の `hardware/`
- ライセンス：Creative Commons Attribution 4.0 International（CC BY 4.0）
- 元の設計：sanni さんとコントリビューターのみなさん（[sanni/cartreader](https://github.com/sanni/cartreader)）
- 改造：PepperCat さん（2026）

基板の設計ファイルは、このリポジトリには入っていません。基板の作り方は、[PepperCat さんの作り方の記事（yamanekovillage.com）](https://yamanekovillage.com/articles/dumper/) にあります。

## GBxCart RW v1.3（チビ）

チビのピンの配線（`firmware/src/board_gbxcart13.c` の表）は、公開されている v1.3 の基板データ（KiCad）のつながりから読み取りました。ファイルはこのリポジトリにコピーしていません。

- 基板データ：[Auroxin/Auroxin-GBxCart-RW-v1.3](https://github.com/Auroxin/Auroxin-GBxCart-RW-v1.3)（insideGadgets の GBxCart RW v1.3 を元にした作り直し版）
- 元の設計：[insideGadgets](https://www.gbxcart.com/)
- 電圧をソフトで切り替えること、マイコンが ATmega8515L であることは、insideGadgets の公開資料によります。

GBxCart RW のファームウェア（GPL）と FlashGBX（GPL-3.0）のコードは見ていません。

## ファームウェア（ソフトウェア）

ファームウェアは MusashiGBProject が一から書いたもので、MIT です（LICENSE）。CheapDumperJP と sanni/cartreader のファームウェア（GPL-3.0）のコードは含みません。

手順の出典：

- [Pan Docs](https://gbdev.io/pandocs/)（カートのヘッダー、MBC1、MBC2、MBC3、MBC5、MBC7）
- MusashiGB のこれまでの記録（MBC1M の見分け方、MBC3 の時計の読み方、MBC7 の .sav の形）

正直な注意：作った私たち（Claude と Muse）は、以前のパッチ作りで CheapDumperJP のファームウェアのコードを読んでいます。厳密な意味のクリーンルーム（一度も見ていない人が書く）ではありません。構成と書き方を自分たちで決め、元のコードは開かずに、仕様書と公開資料だけから書きました。法律の専門家の確認は受けていません。

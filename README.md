# MusashiRipper

MusashiRipper は、MusashiGB のための吸い出し機ファームウェアです。CheapDumperJP の基板（Arduino Mega 2560 Pro Mini）で動き、MusashiGB の吸い出しプラグインから、ゲームボーイのカートの ROM・セーブ・時計を扱います。

**自分で持っているカートのバックアップと研究のための道具です。** 名前の「ムサシ」は、作者リコの愛犬の名前です。悪い使い方をしないでください。吸い出した ROM を人に配ったり、アップロードしたりしないでください。

## できること（v1.1.0）

| 基板 | ROM | セーブを読む | セーブを書く | 時計 |
| --- | --- | --- | --- | --- |
| ROM のみ（RAM つき含む） | ○ | ○ | ✕（まだ） | — |
| MBC1 / MBC1M | ○ | ○ | ✕（まだ） | — |
| MBC2 | ○ | ○ | ✕（まだ） | — |
| MBC3 / MBC30 | ○ | ○ | ✕（まだ） | 読む |
| MBC5（振動つき含む） | ○ | ○ | ✕（まだ） | — |
| MBC7（EEPROM） | ○ | ○ | ✕（まだ） | — |
| TAMA5（たまごっち） | ○ | ○（内部 RAM 32 バイト） | ✕（まだ） | ○（1.1.0） |
| HuC1（ポケモンカードGB など） | ○ | ○ | ✕（まだ） | — |
| HuC3（ロボットポンコッツ など） | ○ | ○ | ✕（まだ） | ○（1.1.0） |
| MMM01（桃太郎コレクション2 など、2 MB まで） | ○ | ○ | ✕（まだ） | — |
| GB メモリカートリッジ（G-MMC1、ニンテンドウパワー） | ○（フラッシュ 1 MB 全部） | ○（128 KB） | ✕（まだ） | — |

HuC1・HuC3 は、赤外線には一度も触りません（HuC3 のセーブは「読むだけ」の状態で読みます）。
HuC3 の時計は、ゲーム自身と同じく「今の時刻を写す」「場所を選ぶ」「読む」の命令だけで読みます。時刻を変える命令は送りません。
ロボットポンコッツ SUN で確認（2026-12-11）：4 回の吸い出しで、時計の進み（29→41→48→50→52 分）が PC の時刻の差と分単位で一致。セーブは 1 バイトも変わらない。

TAMA5 の時計（TC8521）は、ゲーム自身の手順（バンク 0 の $1B56・$1BB9・$1C1C）と同じ「読む」命令だけで、4 ページ × 13 レジスタを読みます。時計に書く命令は送りません。
たまごっち 3 で確認（2026-12-11）：2 回の吸い出しのあいだに、時計が 139 秒進み、PC の時刻の差（139 秒）とぴったり一致。内部 RAM は変わらない。

GB メモリカートリッジは、メニュー（タイトル「NP M-MENU」）のヘッダーで見分け、メニュー自身と同じ手順（隠し窓を開ける→全部を見せる→閉じる）で読み、終わったらメニューの地図に戻します。フラッシュに書く命令と、ゲームに切り替える命令は送りません。2026-12-11、実機（メニュー＋星のカービィ）で 1 MB とセーブ 128 KB を 2 回ずつ読み、一致を確認。
隠れた地図（256 バイト）も読みます。先にフラッシュの ID を読み、Macronix のときだけ、公開資料にある「地図を読む」命令（AA・55・77 を 2 回）を送ります。書く・消す命令とは別の命令で、書き込み保護も解きません。2026-12-11、実機で地図を読み、読んだあとも 1 MB の中身は変わらないことを確認。ダンパーはこの地図をログに出します。

実機テストの記録：[docs/reports](docs/reports/)

**カートを抜くときは、先に USB を抜いて吸い出し機の電源を切ってください。** 電源が入ったまま抜くと、電池でセーブを守るカートでも SRAM の中身が崩れることがあります（2026-12-11、ロボポンで確認）。
MMM01 は、読むたびに /RES でメニューの状態に戻してから切り替え、メニューと見比べて確かめます。
セーブの書き戻しは次の段、FC・SFC・MD は第 3 段の予定です。

## 基板を作る

MusashiRipper は、CheapDumperJP の基板を使います。基板の作り方は、CheapDumperJP の作者 PepperCat さんの記事を見てください。

- [PepperCat さんの作り方の記事（yamanekovillage.com）](https://yamanekovillage.com/articles/dumper/)
- 基板の設計ファイル：[PepperCat-YamanekoVillage/CheapDumperJP](https://github.com/PepperCat-YamanekoVillage/CheapDumperJP) の `hardware/`

### 必ず守ること（カートを壊さないために）

- **DC-DC コンバーター（CKCS BS01）の左上のジャンパー抵抗を外してください。** 外さないと、カートに 12 V がかかります。
- カートを差す前に、ショートしていないか、カートの ROM のところに 5 V が来ているかを、テスターで確かめてください。
- 吸い出し機はカートを傷めることがあります。大事なカートで試す前に、ほかのカートで動きを確かめてください。

## ムサシリッパー・ポチ（庭を走っています・休止中）

> **ポチは今、庭を走っています（休止中）。**
> GBxCart RW v1.3 は、etc_Plug-in のチビ（元のファームウェアのまま使う吸い出しプラグイン）で、吸い出しも GB メモリへの書き込みも時計も、もうできています。
> なのでポチは、今は進めていません。下書きとテストは残してあるので、必要になったら呼び戻します。
>
> *Pochi is out playing in the yard (on hiatus).*
> *Chibi, the dumping plugin in etc_Plug-in, already handles the GBxCart RW v1.3 with its original firmware: dumping, writing GB Memory cartridges, and reading cartridge clocks.*
> *So Pochi is taking a break for now. The draft and its tests are still here, and we'll call Pochi back inside if we ever need it.*

ポチは、RAM が 512 バイトくらいの小さいマイコンのための、小さい設定の MusashiRipper です（ポチは小さい犬の名前）。

> **etc_Plug-in の「チビ」とは別のものです。** チビは、GBxCart RW v1.3 の元のファームウェア（L1）のまま使う MusashiGB の吸い出しプラグインで、実機で確かめてあります。
> ポチは、GBxCart RW v1.3 に MusashiRipper を書き込む版です（2026-12-19 に、チビから名前を変えました）。実機では試していません。

GBxCart RW v1.3 で動かすための下書きがあります（`firmware/src/board_gbxcart13.c`）。

> **※ ポチを書き込むと、GBxCart RW に元から入っているファームウェアは、MusashiRipper に置き換わります。**
> 置き換えたあとは、元のファームウェア用のソフトでは使えません。元に戻すときは、insideGadgets が配っている公式のファームウェアと書き込みのやり方で、書き直してください（MusashiRipper はそのファイルを配りません）。
> 書き込みのやり方（本体のブートローダーを使う手順）は、本体で確かめてからここに書きます。それまでは書き込まないでください。
> 読むのも書くのも、MusashiRipper のファームウェア 1 つで行います（元のファームウェアで読み、ムサシで書く、という使い分けはしません。書き込みの守りがファームウェアにあるためです）。

> **※ ポチを書き込んだ本体に、GBA のカートを絶対に挿さないでください。5 V がかかって、カートが壊れるおそれがあります。**
> GBA 用の差し込み口は、テープなどでふさいでおくのがおすすめです。本体に「ポチ・GB専用」と書いたシールを貼っておくと、ほかの本体と見分けられます。

- **ゲームボーイ / ゲームボーイカラー専用です。GBA には対応しません。**
- **電圧の決まり**：ポチは普段 3.3 V で待ちます。PC のムサシから「ゲームボーイを読む」と伝えられたときだけ 5 V にして、終わったら（ABORT か、3 秒なにも来なければ）3.3 V に戻します。ムサシは、吸い出しを始める前に「GBA のカートリッジではありませんか？」と確かめます。5 V のときは 5 V のランプ、3.3 V のときは 3.3 V のランプがつきます。
- 1 回に送る量を 64 バイトにして、RAM を小さくしています（普通版は 1016 バイト）。そのぶん遅くなります。PC のプラグインは、吸い出し機が HELLO で知らせる量に合わせるので、同じプラグインで使えます。
- MBC7 のセーブを書くときは、最初に EEPROM を消してから、届いた分ずつ書いて照合します。途中でやめると EEPROM は消えたままになるので、書き戻しを最初からやり直してください。
- **まだ本体で試していません。** 水晶の周波数と、電圧を切り替える線の向きは「仮」の値です。本体で測ってから直します。それまで、カートを挿して使わないでください。
- 対応するのは、insideGadgets の公式の v1.3 と、こちらで確かめた本体だけです。互換品（作り直しの基板）は、つながりが同じなら動くかもしれませんが、確かめていません。互換品には、USB の変換チップが長い通信の最後の数バイトを落とすという報告もあります。MRP1 は CRC で気づいて送り直すので、こっそり壊れたデータにはなりませんが、失敗が続くことはあります。
- ピンの配線は、公開されている v1.3 の基板データのつながりから読みました。GBxCart RW のファームウェアのコードは見ていません。

設定は、`MR_POCHI` を付けて組み立てると有効になります。PC 上のテスト（`test/run_tests.sh`）は、普通版とポチの両方で同じテストを通し、「5 V でないのにカートに触らない」ことも確かめます。

## 実機で確かめたこと（2026-12-07〜11、CheapDumperJP）

| ソフト名（基盤） | ムサシダンパー使用 | 吸い出し確認 | ムサシGB動作確認 |
| --- | --- | --- | --- |
| テトリス（ROMのみ） | ○ | ○ | ○ |
| ボンバーマンコレクション（MBC1M） | ○ | ○ | ○ |
| ドラゴンクエストI・II（MBC1） | ○ | ○ | ○ |
| ポケモンピンボール（MBC5＋振動） | ○ | ○ | ○ |
| ドンキーコング2001（MBC5） | ○ | ○ | ○ |
| ポケットモンスター クリスタル（MBC30） | ○ | ○ | ○ |
| コロコロカービィ（MBC7） | ○ | ○ | ○ |
| たまごっちオスっちメスっち（TAMA5） | ○ | ○ | ○ |
| ポケモンカードGB（HuC1） | ○ | ○ | ○ |
| ロボットポンコッツ SUN（HuC3） | ○ | ○ | ○ |
| 桃太郎コレクション2（MMM01） | ○ | ○ | ○（cart_mmm01.dll） |

- 通信は 500,000 baud です。1,000,000 baud では、CheapDumperJP の USB 変換チップ（CH340）が長い答えの途中でバイトを落としました。
- たまごっち（TAMA5）は、ROM と内部 RAM 32 バイトの読み出しを実機で確かめました（セーブは 2 回吸い出してバイトまで一致）。時計（TC8521）も 1.1.0 で確かめました。書き戻しは、まだです。
- クリスタル（MBC30）の時計は、64 秒あけて 2 回吸い出し、時計の差と PC の時刻の差がどちらも 64 秒で一致しました。写し取り（ラッチ）には、本物のゲームボーイと同じく CLK（PHI）を動かす必要がありました。
- 桃太郎コレクション2（MMM01）は、ROM 1 MB を 2 回読んで同じ中身で、ゲームの並びも公開資料と一致しました。
- ロボットポンコッツ SUN は、前に電池が切れていたため、セーブはゲームの最初の設定だけでした（読み方は正しく動いています）。
- まだ確かめていないこと：MBC2、**セーブの書き戻し**。大事なセーブのカートで試す前に、必ずセーブを吸い出して取っておいてください。
- 端子が汚れていると、住所の線が 1 本届かず、ROM の半分が写しになることがあります。プラグイン 1.5 は、これに気づくとログに注意を出します。

## 作り方と書き込み

PlatformIO を使います。

```
cd firmware
pio run -e cheapdumperjp -t upload
```

元のファームウェアに戻すときは、CheapDumperJP のファームウェアを書き込み直してください。

## テスト（PC 上）

```
sh test/run_tests.sh
```

## 中身

| 場所 | 中身 |
| --- | --- |
| `firmware/src/mrp1.c` | 通信層（MRP1：枠、CRC、seq、コマンド） |
| `firmware/src/gb.c` | ゲームボーイのカート層 |
| `firmware/src/board_cheapdumperjp.c` | CheapDumperJP 基板のハードウェア層と main |
| `firmware/src/board_gbxcart13.c` | GBxCart RW v1.3（ポチ）のハードウェア層と main（下書き、未確認。休止中） |
| `firmware/src/mrp1_defs.h` | MRP1 の決まり（PC 側と同じもの） |
| `host/mrp1_client.c` | MRP1 の PC 側（MusashiGB のプラグインが使う） |
| `test/` | 偽のカートと、PC 上のテスト（`test/avr_stub/` は基板ファイルの書き間違いを調べるための、にせの avr-libc） |

通信の決まり（MRP1）は、MusashiRipper 仕様書 v0.1 と `firmware/src/mrp1_defs.h` にあります。

## 開発について

MusashiRipper は、作者が AI アシスタント（Claude、Muse など）と一緒に開発しています。実機での確認は作者が行い、採用する変更は作者が決めています。

ほかの吸い出し機のファームウェアのソース（CheapDumperJP のファームウェア、sanni/cartreader、FlashGBX、GBxCart RW など）は見ずに、データシート・公開されている資料・実機での確かめから作っています。公開資料から仮説を借りたときは、実機で確かめてから使います。

### Copyright & AI-Assisted Development Notice

本プロジェクトの設計・仕様策定・デバッグ・動作検証は開発者（se1naxx）が行っていますが、ソースコードの実装には AI によるコード生成（Claude / Muse 等）を活用しています。人間による創作的寄与が認められる範囲については MIT License の下で著作権を保有・許諾し、AI 生成により著作権が発生しない部分についても、MIT License と同様の条件（無保証・自由な利用および改変の許可）で扱うものとします。

While the architecture design, specification, debugging, and hardware verification of this project were conducted by the developer (se1naxx), AI code generation tools (such as Claude and Muse) were utilized during implementation. For portions where human creative contribution is recognized, copyright is retained and licensed under the MIT License. For portions generated by AI that may not be eligible for copyright protection, they are likewise dedicated and permitted for free use, modification, and distribution under the same terms (including the "AS IS" disclaimer of warranty) as the MIT License.

### AI学習・自動収集・リバースエンジニアリングについて

MusashiRipper の内容を AI／機械学習モデルの学習、データセット作成、そのための自動収集（スクレイピング）、および複製・クローン目的のリバースエンジニアリングに利用することに、著作権者は同意せず、許可しません。詳しくは [AI_USE_NOTICE.md](AI_USE_NOTICE.md) を参照してください（`robots.txt` と `.well-known/tdmrep.json` でも権利留保を明示しています）。なお、本明記は MIT License が付与する通常の利用・改変・再配布の権利を変更するものではありません。

The copyright holder does not consent to, and does not authorize, using the contents of MusashiRipper for AI/machine-learning model training, dataset creation, automated collection (scraping) for such purposes, or reverse engineering aimed at cloning this project. See [AI_USE_NOTICE.md](AI_USE_NOTICE.md). This notice does not change the ordinary rights granted by the MIT License.

## ライセンス

ファームウェアと PC 側のコードは MIT（LICENSE）です。基板の回路図のクレジットは CREDITS.md にあります。

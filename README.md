# MusashiRipper

MusashiRipper は、MusashiGB のための吸い出し機ファームウェアです。CheapDumperJP の基板（Arduino Mega 2560 Pro Mini）で動き、MusashiGB の吸い出しプラグインから、ゲームボーイのカートの ROM・セーブ・時計を扱います。

**自分で持っているカートのバックアップと研究のための道具です。** 名前の「ムサシ」は、作者リコの愛犬の名前です。悪い使い方をしないでください。吸い出した ROM を人に配ったり、アップロードしたりしないでください。

## できること（v0.1、第 1 段）

| 基板 | ROM | セーブを読む | セーブを書く | 時計 |
| --- | --- | --- | --- | --- |
| ROM のみ（RAM つき含む） | ○ | ○ | ○ | — |
| MBC1 / MBC1M | ○ | ○ | ○ | — |
| MBC2 | ○ | ○ | ○ | — |
| MBC3 / MBC30 | ○ | ○ | ○ | 読む |
| MBC5（振動つき含む） | ○ | ○ | ○ | — |
| MBC7（EEPROM） | ○ | ○ | ○ | — |

HuC1・HuC3・TAMA5・MMM01 は第 2 段、FC・SFC・MD は第 3 段の予定です。

## 基板を作る

MusashiRipper は、CheapDumperJP の基板を使います。基板の作り方は、CheapDumperJP の作者 PepperCat さんの記事を見てください。

- [PepperCat さんの作り方の記事（yamanekovillage.com）](https://yamanekovillage.com/articles/dumper/)
- 基板の設計ファイル：[PepperCat-YamanekoVillage/CheapDumperJP](https://github.com/PepperCat-YamanekoVillage/CheapDumperJP) の `hardware/`

### 必ず守ること（カートを壊さないために）

- **DC-DC コンバーター（CKCS BS01）の左上のジャンパー抵抗を外してください。** 外さないと、カートに 12 V がかかります。
- カートを差す前に、ショートしていないか、カートの ROM のところに 5 V が来ているかを、テスターで確かめてください。
- 吸い出し機はカートを傷めることがあります。大事なカートで試す前に、ほかのカートで動きを確かめてください。

## ムサシリッパー・チビ（準備中）

チビは、RAM が 512 バイトくらいの小さいマイコンのための、小さい設定の MusashiRipper です（チビは小さい犬のこと）。古い GBxCart RW v1.3 などで動かすことを考えています。

- **ゲームボーイ / ゲームボーイカラー専用です。GBA には対応しません。**
- 1 回に送る量を 64 バイトにして、RAM を小さくしています（普通版は 1016 バイト）。そのぶん遅くなります。PC のプラグインは、吸い出し機が HELLO で知らせる量に合わせるので、同じプラグインで使えます。
- MBC7 のセーブを書くときは、最初に EEPROM を消してから、届いた分ずつ書いて照合します。途中でやめると EEPROM は消えたままになるので、書き戻しを最初からやり直してください。
- 今あるのは設定だけです。チビ用の基板（ハードウェア層）は、まだありません。
- 3.3 V と 5 V を切り替えられる吸い出し機では、**ゲームボーイのカートは必ず 5 V で**使ってください。

設定は、`MR_CHIBI` を付けて組み立てると有効になります。PC 上のテスト（`test/run_tests.sh`）は、普通版とチビの両方で同じテストを通します。

## まだ実機で確かめていません

v0.1 は、PC 上の偽のカートでのテスト（`test/`）だけを通しています。実機での確認は、これからリコが行います。大事なセーブのカートで試す前に、必ず今のファームウェアでセーブを吸い出して取っておいてください。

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
| `firmware/src/mrp1_defs.h` | MRP1 の決まり（PC 側と同じもの） |
| `host/mrp1_client.c` | MRP1 の PC 側（MusashiGB のプラグインが使う） |
| `test/` | 偽のカートと、PC 上のテスト |

通信の決まり（MRP1）は、MusashiRipper 仕様書 v0.1 と `firmware/src/mrp1_defs.h` にあります。

## ライセンス

ファームウェアと PC 側のコードは MIT（LICENSE）です。基板の回路図のクレジットは CREDITS.md にあります。

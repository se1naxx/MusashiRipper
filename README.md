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

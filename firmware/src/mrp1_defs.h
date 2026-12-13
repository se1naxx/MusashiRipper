/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 KuroiLoliko (MusashiGBProject)
 * MusashiRipper: MusashiGB の吸い出し機ファームウェア */
/* mrp1_defs.h — MRP1（MusashiRipper Protocol 1）の決まり。吸い出し機と PC の両方が使う。
 *
 * 枠：'M' 'R' | seq (1) | cmd (1) | len (2, LE) | payload (len) | crc16 (2, LE)
 *   crc16 = CRC-16/CCITT-FALSE（多項式 0x1021、初期値 0xFFFF、反転なし）を seq から payload の終わりまで。
 *   答え：同じ seq、cmd | 0x80、payload[0] = 結果コード。
 *   EVENT：cmd 0x7F、seq 0（吸い出し機から。今は使わない）。
 *   seq：PC は 1〜255 を回す（0 は EVENT 専用）。同じ seq で届いた枠には、作業をやり直さず
 *        覚えている答えを返す（送り直しで WRITE が二重にならない）。
 *   CRC が合わない枠、len が MRP1_MAX_PAYLOAD を超える枠は、答えずに捨てて次の 'M' 'R' を探す。
 *   数字はすべてリトルエンディアン。
 */
#ifndef MRP1_DEFS_H
#define MRP1_DEFS_H
#include <stdint.h>

#define MRP1_SYNC0 0x4D  /* 'M' */
#define MRP1_SYNC1 0x52  /* 'R' */
#define MRP1_PROTO_VERSION 1

/* 通信の速さ（8N1）。最初は 1,000,000 にしたが、CheapDumperJP の USB 変換チップ（CH340）では
   長く続けて送ると途中のバイトが落ちた（2026-12-07、実機）。前のファームウェアと同じ 500,000 にする。
   16 MHz・8 MHz のどちらでも、U2X で誤差 0%（UBRR = F_CPU / 8 / 500000 - 1）。 */
#define MRP1_BAUD 500000UL
#define MRP1_MAX_PAYLOAD 1024u
#define MRP1_MAX_BLOCK   1016u   /* READ / WRITE の 1 回のデータ（答えと頼みが MAX_PAYLOAD に収まる） */
#define MRP1_HEAD 6u             /* 'M' 'R' seq cmd len(2) */
#define MRP1_FRAME_MAX (MRP1_HEAD + MRP1_MAX_PAYLOAD + 2u)
#define MRP1_FRAME_GAP_MS 100u   /* 枠の途中でこれだけ黙ったら、その枠を捨てる */

/* コマンド */
#define MRP1_HELLO     0x01
#define MRP1_SELECT    0x02
#define MRP1_CART_INFO 0x03
#define MRP1_READ      0x10
#define MRP1_WRITE     0x11
#define MRP1_BEGIN     0x12
#define MRP1_COMMIT    0x13
#define MRP1_ABORT     0x1F
#define MRP1_EVENT     0x7F
#define MRP1_REPLY     0x80

/* 結果コード */
#define MRP1_OK           0
#define MRP1_E_FORMAT     1  /* CRC は合うが、中身の形が違う */
#define MRP1_E_UNKNOWN    2  /* 知らないコマンド */
#define MRP1_E_UNSUPPORTED 3 /* 対応していない機種・基板・領域 */
#define MRP1_E_NO_CART    4  /* カートがない、ヘッダーが読めない */
#define MRP1_E_RANGE      5  /* 範囲外 */
#define MRP1_E_VERIFY     6  /* 照合で違いがあった（答えに違った数） */
#define MRP1_E_ORDER      7  /* 順番がおかしい */

/* 機種（SELECT、HELLO の対応ビットは 1 << 機種） */
#define MRP1_SYS_GB  1
#define MRP1_SYS_FC  2
#define MRP1_SYS_SFC 3
#define MRP1_SYS_MD  4
#define MRP1_SYS_MSX 5

/* 領域 */
#define MRP1_SPACE_ROM  0
#define MRP1_SPACE_SAVE 1
#define MRP1_SPACE_RTC  2
#define MRP1_SPACE_MAP  3   /* GB メモリ（G-MMC1）の隠れた地図 256 バイト（読むだけ） */
#define MRP1_SPACE_FLASHID 4  /* GB メモリのフラッシュの ID とセクター保護 18 バイト（読むだけ）：
                                 [0] メーカー [1] 品番 [2+2n] ブロック n の前半 64 KB の保護 [3+2n] 後半（n = 0〜7、1 = 保護、0xEE = そのバンクで ID 読みに入れなかった） */
#define MRP1_FLASHID_LEN 18
/* 同じ場所で番地 1・長さ 64 なら「保護の読み比べ」（読むだけ）：決まった 16 か所（MRP1_PROBE_ADDRS）で ID 読みに入り、
   その場所の +0〜+3 を読む。1 か所 4 バイト。+0 が C2 でなければ、その場所では ID 読みに入れなかった。
   場所：ブロック 0 を細かく 8 か所、比べる見本にブロック 1 を 2 か所、ブロック 7 を細かく 6 か所（どれも奇数のバンクかバンク 0 の窓） */
#define MRP1_FLASHPROBE_LEN 64
#define MRP1_PROBE_COUNT 16
#define MRP1_PROBE_ADDRS { \
    0x00000u, 0x02000u, 0x04000u, 0x06000u, 0x0C000u, 0x14000u, 0x1C000u, 0x1E000u, \
    0x24000u, 0x3C000u, 0xE4000u, 0xEC000u, 0xF4000u, 0xF6000u, 0xFC000u, 0xFE000u }
#define MRP1_SPACE_FLASH 5   /* GB メモリのフラッシュに書く（W1：空きブロック 3〜7 の本体だけ）。
                                BEGIN は 10 バイト：space・mode・始めの番地（4）・長さ（4）。番地と長さは 128 の倍数。
                                WRITE の番地はフラッシュの番地そのもの。書く前に FF か確かめ、FF でなければ書かない。
                                WRITE の答え（19 バイト）：結果・違ったバイト数（2）・止まったページの番地（4、なければ FFFFFFFF）・
                                この WRITE で合ったページ数（2）・待ち直して合ったページ数（2）・止まったページの頭 8 バイト。
                                新しいファームは、続けて W1 の見るだけの記録 14 バイト（この WRITE で最初に書いたページの待ち：
                                記録したか・待った回数（2）・値の数・最初の 8 回の値・F0 を送った回数（2））を足して 33 バイト */
#define MRP1_SPACE_MAPOBS 7  /* GB メモリの地図の命令への答えを見る（読むだけ、2026-12-13 ステップ 1 の非破壊観測）。READ は番地 0・34 バイト。
                                書き込み・消去・保護の変更はしない。地図を読むときと同じ窓・条件で、次の 4 つの段で
                                8 か所（0000・0001・0002・0003・007F・0104・4000・5555）を読む：
                                段 0 ふだんの読み／段 1 地図を読む命令（対照）のあと／段 2 地図の前置きだけを送ったあと／段 3 F0 で戻したあと。
                                32 バイトのあとに、段 3 が段 0 と同じか（1/0）・版（1） */
#define MRP1_MAPOBS_LEN 34u
#define MRP1_MAPOBS5_LEN 206u /* 版 5（2026-12-13 観測 5、シャム対照用）：142 バイトのあとに、窓を開けた直後の窓 32 バイト（0120〜013F）と、
                                 観測が全部終わって窓を開け直した直後の窓 32 バイト。読むだけ */
#define MRP1_MAPOBS4_LEN 142u /* 版 4（2026-12-13 観測 4）：101 バイトのあとに、前置きの並びを 1 点ずつ変えてから ID 読みをした 4 × 8 バイト
                                 （1 前置きを 2 回／4 前置きのあと 5 ms 待つ／3 前置きの前に窓の「全体を見せる」をもう一度／2 前置きを 2AAA に送る）、
                                 最後の対照の ID 読み 8 バイト、最後の対照が最初の対照と同じか（1/0） */
#define MRP1_MAPOBS3_LEN 101u /* 版 3（2026-12-13 観測 3）：76 バイトのあとに、ID 読みを バンク 1（対照）・バンク 2（偶数）・もう一度バンク 1 で
                                 ID を読む 8 か所で読んだ 3 × 8 バイトと、バンク 1 の 2 回が同じか（1/0）。
                                 バンク 2 で ID が読めれば、チップは命令の番地の A14 を見ていない */
#define MRP1_MAPOBS2_LEN 76u  /* 版 2（2026-12-13 ステップ 2）：34 バイトのあとに、ID を読む 8 か所（0000 0001 0002 0003 4000 4001 4002 5555）で
                                 ふだん・ID 読み（対照）・前置きのあとの ID 読み・F0 で戻したあと・もう一度 ID 読み の 5 つ × 8 バイト、
                                 戻したあとがふだんと同じか（1/0）・2 回の ID 読みが同じか（1/0、保護が変わっていないこと） */
#define MRP1_SPACE_WPOBS 8   /* GB メモリの窓の /WP の手順（0A・02）を送って、読むだけで観測する（2026-12-13 リコの決定、仮説としての手順）。
                                READ は番地 0・MRP1_WPOBS_LEN バイト。フラッシュに書く・消す・保護を変える命令は送らない。
                                /WP を元に戻す命令は分かっていないので送らない（電源を切れば戻る見込み、未確認）。
                                並び：窓（前）32・ID 読み 8・窓（/WP のあと）32・ID 読み（/WP のあと）8・前置きのあとの ID 読み 8・
                                地図を読む命令のあと 8（観測と同じ 8 か所）・窓（閉じて開け直したあと）32・版（1） */
#define MRP1_WPOBS_LEN 129u
#define MRP1_SPACE_MAPW 6    /* GB メモリの隠れた地図に書く（W2：FF の項目に足すだけ）。BEGIN は 6 バイト（space・mode・長さ 128）。
                                WRITE は番地 0・128 バイト（地図の前半 00〜7F をそのまま全部）。今の地図と違ってよいのは、
                                項目 1〜7（03〜17）のうち、今は FF の項目だけ。ほかの 1 バイトでも違えば書かない。
                                答えは FLASH と同じ 19 バイト（止まった番地は 0、頭 8 バイトは読み戻した地図の頭）に、見るだけの記録 27 バイトを足した 46 バイト：
                                変えた最初の項目（なければ FF）・その項目の読み戻し 3 バイト・合図のあと待った回数（2 バイト、最大 4000）・
                                記録した値の数（0〜8）・待つあいだにチップが返した最初の 8 回の値・
                                命令の直前に 007F と 0104 を読んだ値・待つあいだ同じ回に 0104 を読んだ 8 回の値・F0 を送った回数（2）。古い本体は先頭 19 バイトだけ読めばよい */
#define MRP1_MAPW_LEN 128u
#define MRP1_FLASH_MIN   0x60000u   /* ブロック 3 の先頭。これより前（メニュー・カービィ）には書かない */
#define MRP1_FLASH_END   0x100000u
#define MRP1_FLASH_PAGE  128u

/* BEGIN のモード */
#define MRP1_MODE_READ  0
#define MRP1_MODE_WRITE 1

/* 基板（HELLO の board id） */
#define MRP1_BOARD_FAKE         0
#define MRP1_BOARD_CHEAPDUMPERJP 1
#define MRP1_BOARD_GBXCART13    2   /* GBxCart RW v1.3（チビ） */

/* GB の見分けた基板（CART_INFO） */
#define MRP1_GB_NONE   0   /* ROM のみ（RAM つきを含む） */
#define MRP1_GB_MBC1   1
#define MRP1_GB_MBC1M  2
#define MRP1_GB_MBC2   3
#define MRP1_GB_MBC3   4
#define MRP1_GB_MBC30  5
#define MRP1_GB_MBC5   6
#define MRP1_GB_MBC7   7
#define MRP1_GB_TAMA5  8   /* たまごっち（BANDAI TAMA5）：ROM と、32 バイトの内部 RAM を読むだけ */
#define MRP1_GB_HUC1   9   /* ハドソン HuC1（ポケモンカードGB など）：ROM とセーブを読むだけ。赤外線は使わない */
#define MRP1_GB_HUC3  10   /* ハドソン HuC3（ロボットポンコッツ など）：ROM とセーブを読むだけ。時計と赤外線は使わない */
#define MRP1_GB_MMM01 11   /* MMM01（桃太郎コレクション2 など、何本かを 1 本にしたカート）：ROM とセーブを読むだけ */
#define MRP1_GB_GBMEM 12   /* GB メモリカートリッジ（G-MMC1、ニンテンドウパワー）：フラッシュ 1 MB とセーブ 128 KB を読むだけ */
#define MRP1_GB_UNSUPPORTED 0xFF

/* GB の印（CART_INFO） */
#define MRP1_GBF_RTC     0x01
#define MRP1_GBF_RUMBLE  0x02
#define MRP1_GBF_MBC1M   0x04
#define MRP1_GBF_BATTERY 0x08

/* HELLO の答え：status, proto, fw major, minor, patch, board, systems(1), maxBlock(2), name... */
/* CART_INFO（GB）の答え：status, header[80]（0x0100-0x014F）, mapper, romSize(4), saveSize(4), flags */
#define MRP1_GB_HEADER_LEN 80u

static inline uint16_t mrp1_crc16(const uint8_t *p, uint32_t n, uint16_t crc) {
    while (n--) {
        crc ^= (uint16_t)(*p++) << 8;
        for (int i = 0; i < 8; i++) crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return crc;
}

#endif

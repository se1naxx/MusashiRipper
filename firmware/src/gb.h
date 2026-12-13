/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 KuroiLoliko (MusashiGBProject)
 * MusashiRipper: MusashiGB の吸い出し機ファームウェア */
/* gb.h — ゲームボーイのカート層。手順の出典は Pan Docs（https://gbdev.io/pandocs/）。 */
#ifndef MR_GB_H
#define MR_GB_H
#include <stdint.h>

typedef struct GbCart {
    uint8_t  valid;        /* ヘッダーの合計が合った */
    uint8_t  header[80];   /* 0x0100-0x014F */
    uint8_t  type;         /* 0x0147 */
    uint8_t  mapper;       /* MRP1_GB_* */
    uint8_t  flags;        /* MRP1_GBF_* */
    uint32_t romSize;
    uint32_t saveSize;
} GbCart;

extern GbCart gb_cart;

/* 戻り値はすべて MRP1 の結果コード */
void    gb_forget(void);   /* GB を選び直したとき：前のカートの覚えを捨てる */
uint8_t gb_detect(void);                                  /* ヘッダーを読んで gb_cart を埋める */
uint8_t gb_read(uint8_t space, uint32_t addr, uint16_t len, uint8_t *out);
uint8_t gb_begin(uint8_t space, uint8_t mode, uint32_t total);
uint8_t gb_write(uint8_t space, uint32_t addr, const uint8_t *data, uint16_t len, uint16_t *mismatch);
uint8_t gb_commit(uint16_t *mismatch);
uint8_t gb_begin_flash(uint32_t start, uint32_t len);       /* GB メモリ：空きブロックに書く準備（W1） */
/* 直前のフラッシュの WRITE の様子（止まったときの手がかり） */
typedef struct { uint32_t failAddr; uint16_t ok, late; uint8_t head[8];
                 /* W1 の見るだけの記録（この WRITE で最初に書いたページの待ち）：記録したか・待った回数・値の数・最初の 8 回の値・F0 を送った回数 */
                 uint8_t wrec; uint16_t wpolls; uint8_t wnpoll, wpoll[8]; uint16_t wf0; } GbFlashDiag;
const GbFlashDiag *gb_flash_diag(void);
/* 地図に書いたとき（W2）の様子（見るだけの記録）：変えた最初の項目・その項目の読み戻し 3 バイト・
   書き始めの合図のあと待った回数・待つあいだにチップが返した最初の 8 回の値 */
typedef struct { uint8_t entry, rb[3]; uint16_t polls; uint8_t npoll, poll[8];
                 uint8_t pre7F, pre104, alt[8]; uint16_t f0; } GbMapDiag;
/* pre7F・pre104：命令を送る直前に 007F・0104 を読んだ値（チップがどの読み方の状態にいたか）。
   alt：待つあいだ、poll と同じ回に 0104 を読んだ値（ふだんの中身が FF でも 00 でもない場所）。f0：待つあいだに F0 を送った回数 */
const GbMapDiag *gb_map_diag(void);
void    gb_abort(void);                                   /* カートを安全な状態に戻す */

#endif

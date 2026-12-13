/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 KuroiLoliko (MusashiGBProject)
 * MusashiRipper: MusashiGB の吸い出し機ファームウェア */
/* mrp1_client.h — MRP1 の PC 側（MusashiGB のプラグインとテストが使う）。libc を使わない。 */
#ifndef MRP1_CLIENT_H
#define MRP1_CLIENT_H
#include <stdint.h>
#include "mrp1_defs.h"

/* 通信の口。OS ごとの層が用意する。 */
typedef struct Mrp1Io {
    void *user;
    int (*write)(void *user, const uint8_t *p, uint32_t n);                 /* 全部書けたら 0 */
    int (*read)(void *user, uint8_t *p, uint32_t cap, uint32_t waitMs);     /* 読めた数、0 = まだ、負 = 失敗 */
    uint64_t (*nowMs)(void *user);
} Mrp1Io;

/* 進み具合と中止（なくてもよい） */
typedef struct Mrp1Hooks {
    void *user;
    void (*progress)(void *user, uint32_t done, uint32_t total);
    int  (*cancelled)(void *user);
} Mrp1Hooks;

/* 負の戻り値。0 以上は吸い出し機の結果コード（MRP1_OK など）。 */
#define MRP1C_E_IO        -1
#define MRP1C_E_TIMEOUT   -2
#define MRP1C_E_CANCELLED -3
#define MRP1C_E_PROTOCOL  -4   /* 答えの形がおかしい */
#define MRP1C_E_TOO_SMALL -5

typedef struct Mrp1Timeouts {
    uint32_t reply;     /* 500：ふつうの答え */
    uint32_t commit;    /* 5000：COMMIT */
    uint32_t hello;     /* 3000：HELLO を送り直す全体の時間 */
    uint32_t helloEvery;/* 250：HELLO を送り直す間隔 */
    uint8_t  retries;   /* 3：時間切れで同じ seq を送り直す回数 */
} Mrp1Timeouts;
extern Mrp1Timeouts mrp1c_timeouts;

typedef struct Mrp1Info {
    uint8_t proto, fwMajor, fwMinor, fwPatch, board, systems;
    uint16_t maxBlock;
    char name[32];
} Mrp1Info;

typedef struct Mrp1GbInfo {
    uint8_t  header[MRP1_GB_HEADER_LEN];   /* 0x0100-0x014F */
    uint8_t  mapper, flags;
    uint32_t romSize, saveSize;
} Mrp1GbInfo;

typedef struct Mrp1Client {
    Mrp1Io io;
    uint8_t seq;
    uint8_t rx[2 * MRP1_FRAME_MAX];
    uint32_t rxLen;
    uint8_t tx[MRP1_FRAME_MAX];
    uint8_t resp[MRP1_MAX_PAYLOAD];   /* 直前の答えの payload */
    uint16_t respLen;
    Mrp1Info info;
    uint32_t resends;                 /* 送り直した回数（テストが見る） */
    /* フラッシュに書いたときの様子（mrp1c_write_flash が埋める） */
    struct { uint32_t failAddr; uint32_t late; uint8_t head[8]; uint8_t valid;
             uint8_t wrec; uint16_t wpolls; uint8_t wnpoll, wpoll[8]; uint16_t wf0; } flash;   /* wrec 以降：最初に書いたページの待ち（新しいファーム） */
    /* 地図に書いたときの見るだけの記録（mrp1c_write_map が埋める。古いファームなら valid = 0） */
    struct { uint8_t valid, entry, rb[3]; uint16_t polls; uint8_t npoll, poll[8]; uint8_t ext, pre7F, pre104, alt[8]; uint16_t f0; } map;
} Mrp1Client;

void mrp1c_init(Mrp1Client *c, const Mrp1Io *io);

/* HELLO を送り直しながら待つ。MRP1 の吸い出し機なら 0、答えがなければ MRP1C_E_TIMEOUT */
int mrp1c_hello(Mrp1Client *c, const Mrp1Hooks *k);
/* 1 つのコマンドを送って答えを待つ（時間切れなら同じ seq で送り直す）。答えの payload は c->resp */
int mrp1c_call(Mrp1Client *c, uint8_t cmd, const uint8_t *p, uint16_t n, uint32_t timeoutMs);

int mrp1c_select(Mrp1Client *c, uint8_t system);
int mrp1c_gb_info(Mrp1Client *c, Mrp1GbInfo *gi);
int mrp1c_read(Mrp1Client *c, uint8_t space, uint32_t addr, uint32_t len, uint8_t *out, const Mrp1Hooks *k);
/* セーブを書く（BEGIN → WRITE … → COMMIT）。*mismatch に違った数（WRITE と COMMIT の合計） */
int mrp1c_write_save(Mrp1Client *c, const uint8_t *data, uint32_t len, uint32_t *mismatch, const Mrp1Hooks *k);
/* GB メモリ：フラッシュの空きブロック（0x60000 以上）に書く（W1）。start・len は 128 の倍数。
   ファームが 128 バイトごとに「FF か確かめる → 書く → 読み戻して比べる」をし、違ったらその場で止める。
   *written に、書けて照合も合ったバイト数を返す */
int mrp1c_write_flash(Mrp1Client *c, uint32_t start, const uint8_t *data, uint32_t len, uint32_t *written, uint32_t *mismatch, const Mrp1Hooks *k);
int mrp1c_write_map(Mrp1Client *c, const uint8_t *data, uint32_t *mismatch);   /* W2：地図の前半 128 バイト（FF の項目に足すだけ） */
int mrp1c_abort(Mrp1Client *c);

/* 結果コードの説明（日本語、UTF-8） */
const char *mrp1c_status_text(int st);

#endif

/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 KuroiLoliko (MusashiGBProject)
 * MusashiRipper: MusashiGB の吸い出し機ファームウェア */
/* mrp1.c — 通信層（MRP1、吸い出し機の側）。決まりは mrp1_defs.h と仕様書 v0.1。 */
#include "mrp1.h"
#include "mrp1_defs.h"
#include "gb.h"
#include "hal.h"

/* 吸い出し機の側の大きさ。ポチ（MR_POCHI：RAM 512 バイトの小さいマイコン用）は小さくする。
   PC 側は HELLO の「1 回の最大量」を見て合わせるので、どちらでも同じプラグインで話せる。 */
#ifdef MR_POCHI
#define MR_PAYLOAD 96u    /* CART_INFO の答え（91 バイト）が入る大きさ */
#define MR_BLOCK   64u
#else
#define MR_PAYLOAD MRP1_MAX_PAYLOAD
#define MR_BLOCK   MRP1_MAX_BLOCK
#endif
#define MR_FRAME (MRP1_HEAD + MR_PAYLOAD + 2u)

/* GB を選んだあと、この時間なにも来なければ、カートを安全な電圧（3.3 V）に戻す */
#define MR_IDLE_OFF_MS 3000u

/* 受け取り中の枠 */
static uint8_t  rx[MR_FRAME];
static uint16_t rxLen;      /* 組み立て済みのバイト数 */
static uint16_t rxNeed;     /* 枠全体の長さ（ヘッダーが揃うまでは 0） */
static uint32_t rxLastMs;

/* 直前の答え（同じ seq の送り直しにそのまま返す） */
static uint8_t  tx[MR_FRAME];
static uint16_t txLen;
static uint8_t  lastSeq, lastCmd;   /* lastSeq 0 = 覚えていない */

static uint8_t  selected;           /* SELECT された機種（0 = まだ）。GB のときだけカートは 5 V */
static uint32_t lastCmdMs;          /* 最後に PC から枠が届いた時刻 */

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (uint16_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

/* 選んだ機種をやめて、カートを安全な電圧（3.3 V）に戻す。
   カートのレジスタを戻す（gb_abort）のは、まだ 5 V のうちに済ませる。 */
static void power_off(void) {
    if (selected == MRP1_SYS_GB) gb_abort();
    hal_gb_power(0);
    selected = 0;
    gb_cart.valid = 0;
}

void mrp1_init(void) {
    rxLen = 0; rxNeed = 0; txLen = 0; lastSeq = 0; lastCmd = 0; selected = 0; lastCmdMs = 0;
    gb_cart.valid = 0;
    hal_gb_power(0);   /* 起動したら、まず安全な電圧 */
}

/* 答えの枠を tx に作って送る。payload は tx + MRP1_HEAD に置いてあること。 */
static void reply(uint8_t seq, uint8_t cmd, uint16_t plen) {
    tx[0] = MRP1_SYNC0; tx[1] = MRP1_SYNC1; tx[2] = seq; tx[3] = (uint8_t)(cmd | MRP1_REPLY);
    wr16(tx + 4, plen);
    uint16_t crc = mrp1_crc16(tx + 2, 4u + plen, 0xFFFF);
    wr16(tx + MRP1_HEAD + plen, crc);
    txLen = (uint16_t)(MRP1_HEAD + plen + 2);
    lastSeq = seq; lastCmd = cmd;
    hal_uart_write(tx, txLen);
}

static void handle(uint8_t seq, uint8_t cmd, const uint8_t *p, uint16_t n) {
    uint8_t *o = tx + MRP1_HEAD;   /* 答えの payload */
    uint16_t olen = 1;
    uint8_t st = MRP1_OK;
    hal_led(1);
    switch (cmd) {
    case MRP1_HELLO: {
        static const char name[] = MR_FW_NAME;
        power_off();   /* つなぎ直し：前の続きは使わない */
        o[1] = MRP1_PROTO_VERSION; o[2] = MR_FW_MAJOR; o[3] = MR_FW_MINOR; o[4] = MR_FW_PATCH;
        o[5] = hal_board_id(); o[6] = hal_systems(); wr16(o + 7, MR_BLOCK);
        olen = 9;
        for (uint8_t i = 0; name[i]; i++) o[olen++] = (uint8_t)name[i];
        break;
    }
    case MRP1_SELECT:
        if (n != 1) { st = MRP1_E_FORMAT; break; }
        if (p[0] >= 8 || !(hal_systems() & (1u << p[0]))) { st = MRP1_E_UNSUPPORTED; break; }
        if (p[0] != MRP1_SYS_GB) { power_off(); selected = p[0]; break; }
        /* GB：ここで初めて 5 V にする。PC は、GBA のカートではないことを人に確かめてから送る */
        if (selected == MRP1_SYS_GB) gb_abort();
        else { if (selected) power_off(); hal_gb_power(1); }
        selected = MRP1_SYS_GB;
        gb_forget();
        break;
    case MRP1_CART_INFO:
        if (n != 0) { st = MRP1_E_FORMAT; break; }
        if (selected != MRP1_SYS_GB) { st = selected ? MRP1_E_UNSUPPORTED : MRP1_E_ORDER; break; }
        st = gb_detect();
        for (uint8_t i = 0; i < MRP1_GB_HEADER_LEN; i++) o[1 + i] = gb_cart.header[i];
        if (st) { if (st == MRP1_E_NO_CART) olen = 81; break; }   /* 読めなかったヘッダーも返す（原因を調べるため） */
        o[81] = gb_cart.mapper;
        wr32(o + 82, gb_cart.romSize);
        wr32(o + 86, gb_cart.saveSize);
        o[90] = gb_cart.flags;
        olen = 91;
        break;
    case MRP1_READ: {
        if (n != 7) { st = MRP1_E_FORMAT; break; }
        uint16_t len = rd16(p + 5);
        if (len > MR_BLOCK) { st = MRP1_E_RANGE; break; }
        if (selected != MRP1_SYS_GB) { st = selected ? MRP1_E_UNSUPPORTED : MRP1_E_ORDER; break; }
        st = gb_read(p[0], rd32(p + 1), len, o + 1);
        if (!st) olen = (uint16_t)(1 + len);
        break;
    }
    case MRP1_WRITE: {
        if (n < 5 || (uint16_t)(n - 5) > MR_BLOCK) { st = MRP1_E_FORMAT; break; }
        if (selected != MRP1_SYS_GB) { st = selected ? MRP1_E_UNSUPPORTED : MRP1_E_ORDER; break; }
        uint16_t bad = 0;
        st = gb_write(p[0], rd32(p + 1), p + 5, (uint16_t)(n - 5), &bad);
        wr16(o + 1, bad); olen = 3;
        if (p[0] == MRP1_SPACE_FLASH || p[0] == MRP1_SPACE_MAPW) {   /* フラッシュ：止まったページの番地・合ったページ数・待ち直したページ数・止まったページの頭 8 バイト */
            const GbFlashDiag *d = gb_flash_diag();
            wr32(o + 3, d->failAddr); wr16(o + 7, d->ok); wr16(o + 9, d->late);
            for (uint8_t i = 0; i < 8; i++) o[11 + i] = d->head[i];
            olen = 19;
            if (p[0] == MRP1_SPACE_FLASH) {  /* W1 の見るだけの記録：記録したか・待った回数（2）・値の数・最初の 8 回の値・F0 の回数（2） */
                o[19] = d->wrec; wr16(o + 20, d->wpolls); o[22] = d->wnpoll;
                for (uint8_t i = 0; i < 8; i++) o[23 + i] = d->wpoll[i];
                wr16(o + 31, d->wf0);
                olen = 33;
            }
            if (p[0] == MRP1_SPACE_MAPW) {   /* 地図（W2）：変えた項目・その読み戻し 3 バイト・待った回数（2）・返した値の数・最初の 8 回の値（見るだけ） */
                const GbMapDiag *m = gb_map_diag();
                o[19] = m->entry; o[20] = m->rb[0]; o[21] = m->rb[1]; o[22] = m->rb[2];
                wr16(o + 23, m->polls); o[25] = m->npoll;
                for (uint8_t i = 0; i < 8; i++) o[26 + i] = m->poll[i];
                o[34] = m->pre7F; o[35] = m->pre104;
                for (uint8_t i = 0; i < 8; i++) o[36 + i] = m->alt[i];
                wr16(o + 44, m->f0);
                olen = 46;
            }
        }
        break;
    }
    case MRP1_BEGIN:
        if (selected != MRP1_SYS_GB && (n == 6 || n == 10)) { st = selected ? MRP1_E_UNSUPPORTED : MRP1_E_ORDER; break; }
        if (n == 10 && p[0] == MRP1_SPACE_FLASH && p[1] == MRP1_MODE_WRITE) { st = gb_begin_flash(rd32(p + 2), rd32(p + 6)); break; }
        if (n != 6) { st = MRP1_E_FORMAT; break; }
        st = gb_begin(p[0], p[1], rd32(p + 2));
        break;
    case MRP1_COMMIT: {
        if (n != 0) { st = MRP1_E_FORMAT; break; }
        uint16_t bad = 0;
        st = selected == MRP1_SYS_GB ? gb_commit(&bad) : MRP1_E_ORDER;
        wr16(o + 1, bad); olen = 3;
        break;
    }
    case MRP1_ABORT:   /* やめる、または終わり：カートを安全な状態と電圧に戻す。続けるには SELECT から */
        if (n != 0) { st = MRP1_E_FORMAT; break; }
        power_off();
        break;
    default:
        st = MRP1_E_UNKNOWN;
        break;
    }
    o[0] = st;
    reply(seq, cmd, olen);
    hal_led(0);
}

static void frame_done(void) {
    uint16_t plen = rd16(rx + 4);
    uint16_t crc = rd16(rx + MRP1_HEAD + plen);
    if (mrp1_crc16(rx + 2, 4u + plen, 0xFFFF) != crc) return;   /* 黙って捨てる */
    uint8_t seq = rx[2], cmd = rx[3];
    if (seq == 0 || (cmd & MRP1_REPLY)) return;                  /* PC からの枠ではない */
    lastCmdMs = rxLastMs;
    if (seq == lastSeq && cmd == lastCmd && txLen) {             /* 送り直し：同じ答えを返す */
        hal_uart_write(tx, txLen);
        return;
    }
    handle(seq, cmd, rx + MRP1_HEAD, plen);
}

/* 先頭の 'M' を捨てて、残りから次の 'M' 'R' を探し直す */
static void resync(void) {
    uint16_t i = 1;
    while (i < rxLen && rx[i] != MRP1_SYNC0) i++;
    uint16_t k = 0;
    for (; i < rxLen; i++) rx[k++] = rx[i];
    rxLen = k; rxNeed = 0;
}

void mrp1_feed(uint8_t b, uint32_t nowMs) {
    if (rxLen && nowMs - rxLastMs > MRP1_FRAME_GAP_MS) { rxLen = 0; rxNeed = 0; }
    rxLastMs = nowMs;
    if (rxLen == 0 && b != MRP1_SYNC0) return;
    rx[rxLen++] = b;
    for (;;) {
        if (rxLen >= 2 && rx[1] != MRP1_SYNC1) { resync(); continue; }
        if (rxNeed == 0 && rxLen >= MRP1_HEAD) {
            uint16_t plen = rd16(rx + 4);
            if (plen > MR_PAYLOAD) { resync(); continue; }
            rxNeed = (uint16_t)(MRP1_HEAD + plen + 2);
        }
        if (rxNeed && rxLen >= rxNeed) {
            uint16_t need = rxNeed;
            /* CRC が合わない枠の中に次の枠が隠れていることがあるので、合わなければ探し直す */
            uint16_t plen = rd16(rx + 4);
            uint16_t crc = rd16(rx + MRP1_HEAD + plen);
            if (mrp1_crc16(rx + 2, 4u + plen, 0xFFFF) != crc) { resync(); continue; }
            frame_done();
            uint16_t k = 0;
            for (uint16_t i = need; i < rxLen; i++) rx[k++] = rx[i];
            rxLen = k; rxNeed = 0;
            continue;
        }
        break;
    }
}

void mrp1_tick(uint32_t nowMs) {
    if (rxLen && nowMs - rxLastMs > MRP1_FRAME_GAP_MS) { rxLen = 0; rxNeed = 0; }
    if (selected && nowMs - lastCmdMs > MR_IDLE_OFF_MS) power_off();   /* 放っておかれたら 3.3 V に */
}

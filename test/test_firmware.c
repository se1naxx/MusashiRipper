/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 KuroiLoliko (MusashiGBProject)
 * MusashiRipper: MusashiGB の吸い出し機ファームウェア */
/* test_firmware.c — ファームウェア（通信層＋カート層）を、偽のカートと PC 側（mrp1_client）でつないで試す。
 * 実機も ROM も要らない。時計は偽物（待つと進む）なので一瞬で終わる。 */
#include "fake_cart.h"
#include "../firmware/src/mrp1.h"
#include "../firmware/src/mrp1_defs.h"
#include "../firmware/src/gb.h"
#include "../host/mrp1_client.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int npass, nfail;
#define CHECK(c, ...) do { if (c) npass++; else { nfail++; printf("  NG %s:%d: ", __func__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- PC と吸い出し機のあいだ ---- */
static uint32_t uartPos;
static uint32_t bootUntil;     /* この時刻までは吸い出し機が起動中（届いたバイトを聞いていない） */
static int corruptNext;        /* 次に PC が送る枠の中身を 1 バイト壊す */
static int garbageNext;        /* 次に PC が送る枠の前にゴミを付ける */
static int splitWrites;        /* 1 バイトずつ、時間をあけずに届ける */

static int io_write(void *u, const uint8_t *p, uint32_t n) {
    (void)u;
    if (garbageNext) {
        garbageNext = 0;
        static const uint8_t junk[] = { 0x00, 'M', 0x11, 'M', 'R', 0xFF, 0xAA, 0x10 };
        for (uint32_t i = 0; i < sizeof junk; i++) if (fk_now_ms >= bootUntil) mrp1_feed(junk[i], fk_now_ms);
    }
    for (uint32_t i = 0; i < n; i++) {
        uint8_t b = p[i];
        if (corruptNext && i == 7) { b ^= 0x40; corruptNext = 0; }
        if (fk_now_ms >= bootUntil) mrp1_feed(b, fk_now_ms);
        (void)splitWrites;
    }
    return 0;
}
static int io_read(void *u, uint8_t *p, uint32_t cap, uint32_t waitMs) {
    (void)u;
    if (uartPos >= fk_uart_len) {
        fk_now_ms += waitMs ? waitMs : 1;
        mrp1_tick(fk_now_ms);
        return 0;
    }
    uint32_t n = fk_uart_len - uartPos; if (n > cap) n = cap;
    memcpy(p, fk_uart + uartPos, n); uartPos += n;
    if (uartPos == fk_uart_len) { uartPos = 0; fk_uart_len = 0; }
    return (int)n;
}
static uint64_t io_now(void *u) { (void)u; return fk_now_ms; }

static Mrp1Client C;
static void connect(void) {
    Mrp1Io io = { 0, io_write, io_read, io_now };
    mrp1_init();
    mrp1c_init(&C, &io);
    uartPos = 0; fk_uart_len = 0; fk_drop_replies = 0; corruptNext = 0; garbageNext = 0; bootUntil = 0;
}
static void connect_gb(void) {
    connect();
    int rc = mrp1c_hello(&C, 0);
    if (rc == 0) rc = mrp1c_select(&C, MRP1_SYS_GB);
    if (rc) printf("  connect_gb failed %d\n", rc);
}

static uint8_t buf[8u << 20];

/* ---------------------------------------------------------------- テスト */

static void t_hello(void) {
    fk_make_rom(FK_NONE, 0x00, 0, 0, "TETRIS");
    connect();
    fk_now_ms = 0;
    bootUntil = 1500;   /* 起動に 1.5 秒かかる：その間の HELLO は聞こえない */
    int rc = mrp1c_hello(&C, 0);
    CHECK(rc == 0, "起動を待って HELLO が通る（%d）", rc);
    #ifdef MR_POCHI
    CHECK(C.info.proto == 1 && C.info.maxBlock == 64, "ポチ：proto %u maxBlock %u", C.info.proto, C.info.maxBlock);
#else
    CHECK(C.info.proto == 1 && C.info.maxBlock == MRP1_MAX_BLOCK, "proto %u maxBlock %u", C.info.proto, C.info.maxBlock);
#endif
    CHECK(strcmp(C.info.name, "MusashiRipper") == 0, "名前 %s", C.info.name);
    CHECK(C.info.systems == (1u << MRP1_SYS_GB), "対応機種のビット");
    CHECK(fk_now_ms >= 1500 && fk_now_ms < 2000, "送り直しで起動直後に通る（%u ms）", fk_now_ms);

    connect();
    bootUntil = 999999;   /* 答えない機械（古いファームウェアなど） */
    uint32_t t0 = fk_now_ms;
    rc = mrp1c_hello(&C, 0);
    CHECK(rc == MRP1C_E_TIMEOUT, "答えがなければ 3 秒で時間切れ（%d）", rc);
    CHECK(fk_now_ms - t0 >= 3000 && fk_now_ms - t0 < 3600, "3 秒で戻る（%u）", fk_now_ms - t0);
}

static void t_order(void) {
    fk_make_rom(FK_NONE, 0x00, 0, 0, "TETRIS");
    connect();
    mrp1c_hello(&C, 0);
    Mrp1GbInfo gi;
    CHECK(mrp1c_gb_info(&C, &gi) == MRP1_E_ORDER, "SELECT の前の CART_INFO は順番違い");
    CHECK(mrp1c_select(&C, MRP1_SYS_FC) == MRP1_E_UNSUPPORTED, "対応していない機種");
    CHECK(mrp1c_select(&C, 9) == MRP1_E_UNSUPPORTED, "ない機種");
    CHECK(mrp1c_select(&C, MRP1_SYS_GB) == MRP1_OK, "GB を選ぶ");
    CHECK(mrp1c_call(&C, 0x55, 0, 0, 500) == MRP1_E_UNKNOWN, "知らないコマンド");
    uint8_t bad[3] = { 1, 2, 3 };
    CHECK(mrp1c_call(&C, MRP1_READ, bad, 3, 500) == MRP1_E_FORMAT, "READ の長さが違う");
    fk.present = 0;
    CHECK(mrp1c_gb_info(&C, &gi) == MRP1_E_NO_CART, "カートがない");
}

typedef struct { const char *name; int kind; uint8_t type, romCode, ramCode, mapper; uint32_t saveSize; uint8_t flags; } Case;
static const Case cases[] = {
    { "ROM のみ（テトリス）",       FK_NONE,  0x00, 0x00, 0x00, MRP1_GB_NONE,  0,      0 },
    { "ROM+RAM",                     FK_NONE,  0x09, 0x00, 0x02, MRP1_GB_NONE,  8192,   MRP1_GBF_BATTERY },
    { "MBC1 512 KB",                 FK_MBC1,  0x03, 0x04, 0x03, MRP1_GB_MBC1,  32768,  MRP1_GBF_BATTERY },
    { "MBC1 1 MB（0x20/0x40/0x60）", FK_MBC1,  0x01, 0x05, 0x00, MRP1_GB_MBC1,  0,      0 },
    { "MBC1 2 MB",                   FK_MBC1,  0x03, 0x06, 0x02, MRP1_GB_MBC1,  8192,   MRP1_GBF_BATTERY },
    { "MBC1M（ボンバーマンコレクション）", FK_MBC1M, 0x01, 0x05, 0x00, MRP1_GB_MBC1M, 0, MRP1_GBF_MBC1M },
    { "MBC2",                        FK_MBC2,  0x06, 0x03, 0x00, MRP1_GB_MBC2,  512,    MRP1_GBF_BATTERY },
    { "MBC3＋時計",                  FK_MBC3,  0x10, 0x06, 0x03, MRP1_GB_MBC3,  32768,  MRP1_GBF_RTC | MRP1_GBF_BATTERY },
    { "MBC30（クリスタル）",         FK_MBC30, 0x10, 0x06, 0x05, MRP1_GB_MBC30, 65536,  MRP1_GBF_RTC | MRP1_GBF_BATTERY },
    { "MBC5 8 MB 128 KB",            FK_MBC5,  0x1B, 0x08, 0x04, MRP1_GB_MBC5,  131072, MRP1_GBF_BATTERY },
    { "MBC5＋振動（ピンボール）",    FK_MBC5,  0x1E, 0x05, 0x02, MRP1_GB_MBC5,  8192,   MRP1_GBF_RUMBLE | MRP1_GBF_BATTERY },
    { "MBC7（コロコロカービィ）",    FK_MBC7,  0x22, 0x05, 0x00, MRP1_GB_MBC7,  256,    MRP1_GBF_BATTERY },
};

static void expected_save(uint8_t *out) {
    if (fk.kind == FK_MBC7) { for (int i = 0; i < 128; i++) { out[2 * i] = (uint8_t)fk.ee[i]; out[2 * i + 1] = (uint8_t)(fk.ee[i] >> 8); } return; }
    for (uint32_t i = 0; i < fk.ramSize; i++) out[i] = fk.kind == FK_MBC2 ? (uint8_t)(0xF0 | fk.ram[i]) : fk.ram[i];
}

static void t_carts(void) {
    static uint8_t exp[131072], data[131072];
    for (unsigned ci = 0; ci < sizeof cases / sizeof cases[0]; ci++) {
        const Case *k = &cases[ci];
        fk_make_rom(k->kind, k->type, k->romCode, k->ramCode, "GAME");
        connect_gb();
        Mrp1GbInfo gi;
        int rc = mrp1c_gb_info(&C, &gi);
        CHECK(rc == 0, "%s：CART_INFO %d", k->name, rc);
        CHECK(gi.mapper == k->mapper, "%s：基板 %u（期待 %u）", k->name, gi.mapper, k->mapper);
        CHECK(gi.romSize == fk.romSize, "%s：ROM %u", k->name, gi.romSize);
        CHECK(gi.saveSize == k->saveSize, "%s：セーブ %u（期待 %u）", k->name, gi.saveSize, k->saveSize);
        CHECK(gi.flags == k->flags, "%s：印 %02X（期待 %02X）", k->name, gi.flags, k->flags);
        CHECK(memcmp(gi.header, fk.rom + 0x100, 80) == 0, "%s：ヘッダー", k->name);

        rc = mrp1c_read(&C, MRP1_SPACE_ROM, 0, gi.romSize, buf, 0);
        CHECK(rc == 0 && memcmp(buf, fk.rom, gi.romSize) == 0, "%s：ROM が 1 バイトも違わない（%d）", k->name, rc);
        rc = mrp1c_read(&C, MRP1_SPACE_ROM, gi.romSize - 10, 20, buf, 0);
        CHECK(rc == MRP1_E_RANGE, "%s：ROM の外は範囲外（%d）", k->name, rc);

        if (k->saveSize) {
            expected_save(exp);
            rc = mrp1c_read(&C, MRP1_SPACE_SAVE, 0, k->saveSize, buf, 0);
            CHECK(rc == 0 && memcmp(buf, exp, k->saveSize) == 0, "%s：セーブの吸い出し（%d）", k->name, rc);
            CHECK(!fk.ramEn, "%s：吸い出しのあと RAM は閉じている", k->name);
            /* 書き戻し：違う中身を書いて、吸い出し直して比べる */
            for (uint32_t i = 0; i < k->saveSize; i++) data[i] = (uint8_t)(i * 37 + ci);
            if (k->kind == FK_MBC2) for (uint32_t i = 0; i < 512; i++) data[i] |= 0xF0;
            uint32_t bad = 99;
            rc = mrp1c_write_save(&C, data, k->saveSize, &bad, 0);
            CHECK(rc == 0 && bad == 0, "%s：書き戻し（%d、違い %u）", k->name, rc, bad);
            rc = mrp1c_read(&C, MRP1_SPACE_SAVE, 0, k->saveSize, buf, 0);
            CHECK(rc == 0 && memcmp(buf, data, k->saveSize) == 0, "%s：書き戻したものが読める", k->name);
            CHECK(!fk.ramEn, "%s：書き戻しのあと RAM は閉じている", k->name);
        } else {
            rc = mrp1c_read(&C, MRP1_SPACE_SAVE, 0, 16, buf, 0);
            CHECK(rc == MRP1_E_UNSUPPORTED, "%s：セーブなし（%d）", k->name, rc);
        }
        if (k->flags & MRP1_GBF_RUMBLE) CHECK(fk.motorOn == 0, "%s：振動のモーターを一度も動かさない", k->name);
        CHECK(fk.csMisuse == 0, "%s：/CS を下げずに A000-BFFF を触っていない（%d）", k->name, fk.csMisuse);
    }
}

static void t_mbc1_banks(void) {
    /* 0x20・0x40・0x60 は 4000-7FFF からは読めない（0x21 などになる）ので、0000-3FFF から読む必要がある */
    fk_make_rom(FK_MBC1, 0x01, 0x06, 0x00, "BIG");
    connect_gb();
    Mrp1GbInfo gi; mrp1c_gb_info(&C, &gi);
    for (uint32_t b = 0x20; b <= 0x60; b += 0x20) {
        int rc = mrp1c_read(&C, MRP1_SPACE_ROM, b * 0x4000, 256, buf, 0);
        CHECK(rc == 0 && memcmp(buf, fk.rom + b * 0x4000, 256) == 0, "MBC1：バンク %02X", b);
    }
    int rc = mrp1c_read(&C, MRP1_SPACE_ROM, 0, 256, buf, 0);
    CHECK(rc == 0 && memcmp(buf, fk.rom, 256) == 0, "MBC1：そのあとバンク 0 に戻る");
    /* 1 MB のふつうの MBC1 を MBC1M と見間違えない */
    fk_make_rom(FK_MBC1, 0x01, 0x05, 0x00, "PLAIN");
    connect_gb();
    mrp1c_gb_info(&C, &gi);
    CHECK(gi.mapper == MRP1_GB_MBC1, "1 MB のふつうの MBC1 は MBC1 のまま");
}

static void t_rtc(void) {
    fk_make_rom(FK_MBC30, 0x10, 0x06, 0x05, "CRYSTAL");
    uint8_t live[5] = { 58, 51, 1, 0x01, 0x01 };
    memcpy(fk.rtcLive, live, 5);
    connect_gb();
    Mrp1GbInfo gi; mrp1c_gb_info(&C, &gi);
    fk.latchPrev = 1;   /* 前に誰かが 1 を書いたまま：0 を書かずに 1 を書いても写し取れない */
    uint8_t r[5];
    int rc = mrp1c_read(&C, MRP1_SPACE_RTC, 0, 5, r, 0);
    CHECK(rc == 0 && memcmp(r, live, 5) == 0, "時計の 5 バイト（%d）：%u %u %u %u %u", rc, r[0], r[1], r[2], r[3], r[4]);
    CHECK(fk.latches == 1, "0→1 で 1 回写し取る（%d）", fk.latches);
    CHECK(!fk.ramEn && fk.ramBank == 0, "読んだあと時計とバンクを閉じる");
    CHECK(fk.latchPrev == 0 && fk.clkPulses > 0, "CLK を動かし、0x6000 に 0 を残す（ゲームと同じ）");
    CHECK(fk.csMisuse == 0, "時計は /CS を下げて読む");
    CHECK(fk.rtcMissed == 0, "時計まわりは 4 µs 以上あけて触る（届かなかった %d 回）", fk.rtcMissed);

    /* 2026-12-07〜09 の実機：最初は 0:00:00、進み方がばらばら。時計が進んだら、読むたびに今の時刻が出ること */
    uint8_t live2[5] = { 13, 52, 1, 0x01, 0x01 };
    memcpy(fk.rtcLive, live2, 5);
    rc = mrp1c_read(&C, MRP1_SPACE_RTC, 0, 5, r, 0);
    CHECK(rc == 0 && memcmp(r, live2, 5) == 0, "2 回目も今の時刻（%u:%u:%u）", r[2], r[1], r[0]);
    CHECK(fk.latches == 2 && fk.rtcMissed == 0, "2 回目も写し取れた（%d 回、届かなかった %d 回）", fk.latches, fk.rtcMissed);
    rc = mrp1c_read(&C, MRP1_SPACE_RTC, 3, 3, r, 0);
    CHECK(rc == MRP1_E_RANGE, "時計の外は範囲外");
    fk_make_rom(FK_MBC5, 0x1B, 0x05, 0x02, "NOCLOCK");
    connect_gb(); mrp1c_gb_info(&C, &gi);
    CHECK(mrp1c_read(&C, MRP1_SPACE_RTC, 0, 5, r, 0) == MRP1_E_UNSUPPORTED, "時計のないカート");
}

static void t_verify(void) {
    static uint8_t data[32768];
    fk_make_rom(FK_MBC1, 0x03, 0x04, 0x03, "STUCK");
    fk.stuckBit = 3;
    connect_gb();
    Mrp1GbInfo gi; mrp1c_gb_info(&C, &gi);
    for (uint32_t i = 0; i < 32768; i++) data[i] = 0xFF;
    uint32_t bad = 0;
    int rc = mrp1c_write_save(&C, data, 32768, &bad, 0);
    CHECK(rc == MRP1_E_VERIFY && bad == 32768, "張り付いたビット：照合で違い（%d、%u）", rc, bad);

    fk_make_rom(FK_MBC7, 0x22, 0x05, 0x00, "KIRBY");
    fk.eeWriteProtect = 1;
    connect_gb(); mrp1c_gb_info(&C, &gi);
    for (int i = 0; i < 256; i++) data[i] = (uint8_t)i;
    rc = mrp1c_write_save(&C, data, 256, &bad, 0);
    CHECK(rc == MRP1_E_VERIFY && bad > 0, "書けない EEPROM：照合で違い（%d、%u）", rc, bad);
}

static void t_session_order(void) {
    fk_make_rom(FK_MBC5, 0x1B, 0x05, 0x02, "ORDER");
    connect_gb();
    Mrp1GbInfo gi; mrp1c_gb_info(&C, &gi);
    uint8_t p[16 + 5] = { MRP1_SPACE_SAVE, 0, 0, 0, 0 };
    CHECK(mrp1c_call(&C, MRP1_WRITE, p, 21, 500) == MRP1_E_ORDER, "BEGIN なしの WRITE");
    CHECK(mrp1c_call(&C, MRP1_COMMIT, 0, 0, 500) == MRP1_E_ORDER, "BEGIN なしの COMMIT");
    uint8_t b[6] = { MRP1_SPACE_SAVE, MRP1_MODE_WRITE, 0x00, 0x10, 0, 0 };   /* 4096：大きさ違い */
    CHECK(mrp1c_call(&C, MRP1_BEGIN, b, 6, 500) == MRP1_E_RANGE, "大きさの違う BEGIN");
    b[2] = 0x00; b[3] = 0x20;                                              /* 8192 */
    CHECK(mrp1c_call(&C, MRP1_BEGIN, b, 6, 500) == MRP1_OK, "BEGIN");
    CHECK(fk.ramEn, "BEGIN で RAM を開く");
    uint8_t r[7] = { MRP1_SPACE_SAVE, 0, 0, 0, 0, 16, 0 };
    CHECK(mrp1c_call(&C, MRP1_READ, r, 7, 500) == MRP1_E_ORDER, "書く途中の READ は順番違い");
    p[1] = 0x10;   /* 場所 16：飛ばした */
    CHECK(mrp1c_call(&C, MRP1_WRITE, p, 21, 500) == MRP1_E_ORDER, "とびとびの WRITE");
    p[1] = 0x00;
    CHECK(mrp1c_call(&C, MRP1_WRITE, p, 21, 500) == MRP1_OK, "最初の WRITE");
    CHECK(mrp1c_call(&C, MRP1_COMMIT, 0, 0, 500) == MRP1_E_ORDER, "全部書く前の COMMIT");
    CHECK(!fk.ramEn, "途中の COMMIT はやめて RAM を閉じる");
    CHECK(mrp1c_call(&C, MRP1_BEGIN, b, 6, 500) == MRP1_OK, "もう一度 BEGIN");
    CHECK(mrp1c_abort(&C) == MRP1_OK, "ABORT");
    CHECK(!fk.ramEn && fk.ramBank == 0 && fk.bank1 == 1 && fk.romHi == 0, "ABORT で安全な状態（RAM 閉、バンク 1 と 0）");
    CHECK(mrp1c_call(&C, MRP1_WRITE, p, 21, 500) == MRP1_E_ORDER, "ABORT のあとの WRITE");
}

static void t_protocol(void) {
    static uint8_t data[8192];
    fk_make_rom(FK_MBC5, 0x1B, 0x05, 0x02, "PROTO");
    connect_gb();
    Mrp1GbInfo gi; mrp1c_gb_info(&C, &gi);

    /* CRC の壊れた枠：吸い出し機は答えず、PC は同じ seq で送り直して通る */
    uint32_t before = C.resends;
    corruptNext = 1;
    int rc = mrp1c_read(&C, MRP1_SPACE_ROM, 0x4000, 512, buf, 0);
    CHECK(rc == 0 && memcmp(buf, fk.rom + 0x4000, 512) == 0, "壊れた枠のあとも読める（%d）", rc);
    CHECK(C.resends == before + 1, "1 回送り直した（%u）", C.resends - before);

    /* ゴミのあとの枠 */
    garbageNext = 1;
    rc = mrp1c_read(&C, MRP1_SPACE_ROM, 0, 64, buf, 0);
    CHECK(rc == 0 && memcmp(buf, fk.rom, 64) == 0, "前にゴミがあっても読める");

    /* 答えが届かなかった WRITE：送り直しても 2 回書かない */
    for (int i = 0; i < 8192; i++) data[i] = (uint8_t)(i ^ 0x5A);
    uint8_t b[6] = { MRP1_SPACE_SAVE, MRP1_MODE_WRITE, 0x00, 0x20, 0, 0 };
    mrp1c_call(&C, MRP1_BEGIN, b, 6, 500);
    static uint8_t p[5 + 1016];
    uint16_t blk = C.info.maxBlock;
    p[0] = MRP1_SPACE_SAVE; p[1] = p[2] = p[3] = p[4] = 0;
    memcpy(p + 5, data, blk);
    fk.ramWrites = 0;
    before = C.resends;
    fk_drop_replies = 1;
    rc = mrp1c_call(&C, MRP1_WRITE, p, (uint16_t)(5 + blk), 500);
    CHECK(rc == MRP1_OK, "答えが落ちた WRITE も送り直しで成功（%d）", rc);
    CHECK(C.resends == before + 1, "送り直しは 1 回");
    CHECK(fk.ramWrites == blk, "RAM に書いたのは 1 回分だけ（%u）", fk.ramWrites);
    uint8_t over[7] = { MRP1_SPACE_ROM, 0, 0, 0, 0, 0, 0 };
    over[5] = (uint8_t)(blk + 1); over[6] = (uint8_t)((blk + 1) >> 8);
    mrp1c_abort(&C);
    CHECK(mrp1c_call(&C, MRP1_READ, over, 7, 500) == MRP1_E_RANGE, "1 回の最大量を超える READ は範囲外");
    mrp1c_abort(&C);

    /* 枠の途中で黙ったら捨てる */
    connect_gb();
    uint8_t half[4] = { 'M', 'R', 5, MRP1_HELLO };
    for (int i = 0; i < 4; i++) mrp1_feed(half[i], fk_now_ms);
    fk_now_ms += 500; mrp1_tick(fk_now_ms);
    rc = mrp1c_gb_info(&C, &gi);
    CHECK(rc == 0, "途中で止まった枠のあとも通る（%d）", rc);

    /* 長すぎる len は捨てる */
    uint8_t big[6] = { 'M', 'R', 7, MRP1_READ, 0xFF, 0xFF };
    for (int i = 0; i < 6; i++) mrp1_feed(big[i], fk_now_ms);
    rc = mrp1c_gb_info(&C, &gi);
    CHECK(rc == 0, "長すぎる枠のあとも通る（%d）", rc);

    /* seq は 1〜255 を回り、0 を使わない */
    for (int i = 0; i < 300; i++) mrp1c_call(&C, MRP1_ABORT, 0, 0, 500);
    CHECK(C.seq >= 1, "seq は 0 にならない");
    mrp1c_select(&C, MRP1_SYS_GB);   /* ABORT で終わったので、選び直す */
    rc = mrp1c_gb_info(&C, &gi);
    CHECK(rc == 0, "seq が一周しても通る");
}

static void t_unsupported(void) {
    fk_make_rom(FK_NONE, 0xFC, 0x05, 0x04, "CAMERA");   /* ポケットカメラ：まだ */
    connect_gb();
    Mrp1GbInfo gi;
    CHECK(mrp1c_gb_info(&C, &gi) == 0 && gi.mapper == MRP1_GB_UNSUPPORTED, "カメラは見分けるが未対応");
    CHECK(mrp1c_read(&C, MRP1_SPACE_ROM, 0, 16, buf, 0) == MRP1_E_UNSUPPORTED, "未対応の ROM は読まない");

    /* MBC6（0x20）：見分けるだけで、カートには何も書かない */
    fk_make_rom(FK_NONE, 0x20, 0x04, 0x02, "MBC6");
    connect_gb();
    CHECK(mrp1c_gb_info(&C, &gi) == 0 && gi.mapper == MRP1_GB_UNSUPPORTED, "MBC6 は見分けるが未対応");
    CHECK(mrp1c_read(&C, MRP1_SPACE_SAVE, 0, 16, buf, 0) == MRP1_E_UNSUPPORTED, "未対応のセーブは読まない");
    mrp1c_abort(&C);                                   /* やめる */
    mrp1c_select(&C, MRP1_SYS_GB);
    mrp1c_gb_info(&C, &gi);
    fk_now_ms += 3100; mrp1_tick(fk_now_ms);           /* 放っておかれて 3.3 V に */
    CHECK(fk.busWrites == 0, "未対応のカートには一度も書かない（%u 回書いた）", fk.busWrites);
}

/* カートの電圧：普段は 3.3 V。GB を選んだときだけ 5 V、終わったら 3.3 V（ポチの安全の決まり） */
static void t_power(void) {
    fk_make_rom(FK_MBC5, 0x1B, 0x05, 0x02, "POWER");
    Mrp1GbInfo gi;
    fk_vcc5 = 1;                 /* 前のテストの状態がどうでも */
    connect();
    CHECK(fk_vcc5 == 0, "起動したら 3.3 V");
    CHECK(mrp1c_hello(&C, 0) == 0 && fk_vcc5 == 0, "HELLO では 3.3 V のまま");
    int v0 = fk_power_violations;
    CHECK(mrp1c_gb_info(&C, &gi) == MRP1_E_ORDER && fk_vcc5 == 0, "選ぶ前の CART_INFO は順番違い、3.3 V のまま");
    CHECK(mrp1c_read(&C, MRP1_SPACE_ROM, 0, 16, buf, 0) == MRP1_E_ORDER, "選ぶ前の READ は順番違い");
    CHECK(fk_power_violations == v0, "選ぶ前はカートに触らない");

    int ons = fk_power_ons, offs = fk_power_offs;
    uint32_t r0 = fk.resets;
    CHECK(mrp1c_select(&C, MRP1_SYS_GB) == 0 && fk_vcc5 == 1 && fk_power_ons == ons + 1, "GB を選ぶと 5 V");
    CHECK(mrp1c_gb_info(&C, &gi) == 0 && mrp1c_read(&C, MRP1_SPACE_ROM, 0, 32768, buf, 0) == 0
          && memcmp(buf, fk.rom, 32768) == 0, "5 V で読める");
    CHECK(mrp1c_select(&C, MRP1_SYS_GB) == 0 && fk_vcc5 == 1 && fk_power_offs == offs, "選び直しても 5 V のまま（切らない）");
    CHECK(fk.resets == r0, "MBC5 のカートには /RES を入れない（%u）", fk.resets - r0);

    CHECK(mrp1c_abort(&C) == 0 && fk_vcc5 == 0 && fk_power_offs == offs + 1, "ABORT（終わり）で 3.3 V");
    CHECK(!fk.ramEn && fk.bank1 == 1, "3.3 V にする前に、カートを安全な状態に戻した");
    CHECK(mrp1c_gb_info(&C, &gi) == MRP1_E_ORDER && fk_vcc5 == 0, "ABORT のあとは選び直すまで触らない");

    mrp1c_select(&C, MRP1_SYS_GB);
    CHECK(fk_vcc5 == 1, "もう一度選ぶと 5 V");
    fk_now_ms += 2500; mrp1_tick(fk_now_ms);
    CHECK(fk_vcc5 == 1, "2.5 秒ではまだ 5 V");
    CHECK(mrp1c_gb_info(&C, &gi) == 0, "続けて使える");
    fk_now_ms += 3100; mrp1_tick(fk_now_ms);
    CHECK(fk_vcc5 == 0, "3 秒なにも来なければ 3.3 V");
    CHECK(mrp1c_read(&C, MRP1_SPACE_ROM, 0, 16, buf, 0) == MRP1_E_ORDER, "放っておかれたあとは選び直しが要る");

    mrp1c_select(&C, MRP1_SYS_GB);
    connect();                   /* PC がつなぎ直した（mrp1_init は呼ばない形も試す） */
    CHECK(fk_vcc5 == 0, "初期化で 3.3 V");
    mrp1c_hello(&C, 0); mrp1c_select(&C, MRP1_SYS_GB);
    C.seq = 0;                   /* 新しい PC 側：HELLO で前の続きをやめる */
    CHECK(mrp1c_hello(&C, 0) == 0 && fk_vcc5 == 0, "つなぎ直しの HELLO で 3.3 V");

    CHECK(mrp1c_call(&C, MRP1_SELECT, (const uint8_t[]){ MRP1_SYS_FC }, 1, 500) == MRP1_E_UNSUPPORTED && fk_vcc5 == 0,
          "対応していない機種では 5 V にしない");
}

/* たまごっち（TAMA5）：ROM と 32 バイトの内部 RAM を読むだけ。書く命令・時計の命令は出さない */
/* ヘッダーが読めないカート：失敗でも、読んだ 80 バイトを返す（空っぽのカートか、接触かを見分けるため） */
static void t_header_diag(void) {
    fk_make_rom(FK_MBC5, 0x19, 0x02, 0x00, "BLANK");
    memset(fk.rom, 0xFF, fk.romSize);
    connect_gb();
    int rc = mrp1c_call(&C, MRP1_CART_INFO, 0, 0, 500);
    CHECK(rc == MRP1_E_NO_CART && C.respLen == 81 && C.resp[1] == 0xFF && C.resp[80] == 0xFF,
          "読めないときも、ヘッダー 80 バイトを返す（%d、%u）", rc, C.respLen);
    /* 合計だけ合う、ほとんど 0xFF のヘッダー（種類 0xFF・ROM の大きさ 0xFF）は読めていないとみなす */
    fk.rom[0x14D] = 0x00;   /* 0xFF が並ぶと合計は 0 になる */
    rc = mrp1c_call(&C, MRP1_CART_INFO, 0, 0, 500);
    CHECK(rc == MRP1_E_NO_CART, "合計だけ合うでたらめなヘッダーは、HuC1 などと見なさない（%d）", rc);
}

/* GB メモリ（G-MMC1）：メニューのヘッダーで見分け、隠し窓で全部を見せて 1 MB とセーブ 128 KB を読む */

/* GB メモリ：空きブロックに本体を書く（W1）。ファームが自分で守ることを確かめる */
static void gbmem_fresh(void) {
    fk_make_rom(FK_GBMEM, 0x19, 0x05, 0x00, "NP M-MENU  MENU");
    memset(fk.rom + 0x60000, 0xFF, 0xA0000);   /* ブロック 3〜7 は空き */
    fk.gbTrigAny = 1;                          /* 今の仮説：同じ位置への 2 回目で書き始める（7F だけのチップは別に試す） */
    connect_gb();
}
static void t_gbmem_w1(void) {
    Mrp1GbInfo gi; uint32_t wr = 0, bad = 0; int rc;
    static uint8_t img[0x100000], data[0x8000];
    for (int i = 0; i < 0x8000; i++) data[i] = (uint8_t)(i * 7 + (i >> 8) + 1);
    data[5] = 0xFF; data[0x7F] = 0x00;

    gbmem_fresh(); mrp1c_gb_info(&C, &gi);
    memcpy(img, fk.rom, 0x100000);
#ifdef MR_POCHI
    rc = mrp1c_write_flash(&C, 0x60000, data, 0x8000, &wr, &bad, 0);
    CHECK(rc == MRP1_E_UNSUPPORTED && fk.gbTriggers == 0 && memcmp(img, fk.rom, 0x100000) == 0, "W1：ポチは断る（%d）", rc);
    return;
#endif
    rc = mrp1c_write_flash(&C, 0x60000, data, 0x8000, &wr, &bad, 0);
    CHECK(rc == 0 && wr == 0x8000 && bad == 0, "W1：32 KB をブロック 3 に書く（%d、%u、%u）", rc, wr, bad);
    CHECK(C.flash.wrec && C.flash.wnpoll >= 1 && C.flash.wpolls < 4000, "W1 記録：最初に書いたページの待ち（回数 %u、値 %u 個、F0 %u）が答えに入る", C.flash.wpolls, C.flash.wnpoll, C.flash.wf0);
    CHECK(memcmp(fk.rom + 0x60000, data, 0x8000) == 0, "W1：書いた中身が合う（偶数のバンクも）");
    CHECK(memcmp(fk.rom, img, 0x60000) == 0 && memcmp(fk.rom + 0x68000, img + 0x68000, 0x98000) == 0, "W1：ほかの場所は 1 バイトも変わらない");
    CHECK(fk.gbProgPages == 256 && fk.gbTriggers == 256, "W1：128 バイト × 256 回（%u）", fk.gbProgPages);
    CHECK(fk.gbProgLow == 0 && fk.gbProtHit == 0 && fk.gbProgOverwrite == 0, "W1：ブロック 3 より前・保護・FF でないところには書かない");
    CHECK(fk.gbBadCmds == 0, "W1：書き込み保護を外す命令（0A・02）は送らない");
    CHECK(fk.gbFlashBad == 0 && fk.gb77 == 0 && fk.gb60 == 0 && fk.gbMapErase == 0 && fk.gbUnprot == 0, "W1：消す・保護を変える・地図の命令は送らない");
    CHECK(fk.gbFlashMode == 0 && !fk.gbMbcOff && !fk.gbAll && !fk.gbMmcOn, "W1：終わったら元どおり");
    rc = mrp1c_read(&C, MRP1_SPACE_ROM, 0, 0x8000, buf, 0);
    CHECK(rc == 0 && memcmp(buf, fk.rom, 0x8000) == 0, "W1：そのあとも ROM がふつうに読める");

    /* 書き終わりの待ち方：最後のバイトのビット 7 が 0 でも、1 でも、どちらの答え方でも成功する */
    for (int mode = 0; mode < 2; mode++) for (int last = 0; last < 2; last++) {
        uint8_t pg[128]; for (int i = 0; i < 128; i++) pg[i] = (uint8_t)(i + 3);
        pg[127] = last ? 0xC5 : 0x45;
        gbmem_fresh(); fk.gbDataPoll = mode;
        rc = mrp1c_write_flash(&C, 0x64000, pg, 0x80, &wr, &bad, 0);
        CHECK(rc == 0 && memcmp(fk.rom + 0x64000, pg, 128) == 0, "W1：書き終わりを待てる（%s、最後のビット 7 = %d）", mode ? "標準品" : "仮説", last);
        fk.gbDataPoll = 0;
    }
    gbmem_fresh(); mrp1c_write_flash(&C, 0x60000, data, 0x8000, &wr, &bad, 0);
    /* もう一度同じ場所・同じ中身：書かずに成功（命令も送らない） */
    uint32_t pages = fk.gbProgPages, trig = fk.gbTriggers;
    memcpy(img, fk.rom, 0x100000);
    rc = mrp1c_write_flash(&C, 0x60000, data, 0x8000, &wr, &bad, 0);
    CHECK(rc == 0 && wr == 0x8000 && fk.gbTriggers == trig && memcmp(img, fk.rom, 0x100000) == 0, "W1：同じ中身なら書かずに済ませる（%d）", rc);
    /* 同じ場所・違う中身：FF でも同じでもないので書かない */
    uint8_t other[0x80]; memset(other, 0x5A, sizeof other);
    rc = mrp1c_write_flash(&C, 0x60000, other, 0x80, &wr, &bad, 0);
    CHECK(rc == MRP1_E_RANGE && wr == 0 && fk.gbProgPages == pages && memcmp(img, fk.rom, 0x100000) == 0, "W1：空きでも同じでもないところには書かない（%d）", rc);
    /* 試し書き 1・2 のあとに全部：書いてあるページは飛ばし、残りだけ書く */
    gbmem_fresh();
    CHECK(mrp1c_write_flash(&C, 0x64000, data + 0x4000, 0x80, &wr, &bad, 0) == 0, "試し書き 1（奇数のバンク）");
    CHECK(mrp1c_write_flash(&C, 0x60000, data, 0x80, &wr, &bad, 0) == 0, "試し書き 2（偶数のバンク）");
    rc = mrp1c_write_flash(&C, 0x60000, data, 0x8000, &wr, &bad, 0);
    CHECK(rc == 0 && memcmp(fk.rom + 0x60000, data, 0x8000) == 0 && fk.gbTriggers == 256 && fk.gbProgOverwrite == 0, "試し書きのあと全部：残り 254 ページだけ書く（%d、%u）", rc, fk.gbTriggers);

    /* W1a：奇数のバンクに 128 バイトだけ（バンクを切り替えない道） */
    gbmem_fresh(); memcpy(img, fk.rom, 0x100000);
    rc = mrp1c_write_flash(&C, 0x64000, data + 0x4000, 0x80, &wr, &bad, 0);
    CHECK(rc == 0 && fk.gbProgPages == 1 && memcmp(fk.rom + 0x64000, data + 0x4000, 0x80) == 0, "W1a：奇数のバンクに 128 バイト（%d）", rc);
    memcpy(img + 0x64000, data + 0x4000, 0x80);
    CHECK(memcmp(img, fk.rom, 0x100000) == 0, "W1a：その 128 バイトのほかは変わらない");

    /* 範囲の外は、パソコン側が頼んでも断る */
    gbmem_fresh(); memcpy(img, fk.rom, 0x100000);
    CHECK(mrp1c_write_flash(&C, 0x40000, data, 0x80, &wr, &bad, 0) == MRP1_E_RANGE, "W1：ブロック 2 には書かない");
    CHECK(mrp1c_write_flash(&C, 0x00000, data, 0x80, &wr, &bad, 0) == MRP1_E_RANGE, "W1：ブロック 0 には書かない");
    CHECK(mrp1c_write_flash(&C, 0x5FF80, data, 0x100, &wr, &bad, 0) == MRP1_E_RANGE, "W1：ブロック 3 の手前にまたがるのも断る");
    CHECK(mrp1c_write_flash(&C, 0x60001, data, 0x80, &wr, &bad, 0) == MRP1_E_RANGE, "W1：128 の倍数でない番地は断る");
    CHECK(mrp1c_write_flash(&C, 0x60000, data, 100, &wr, &bad, 0) == MRP1_E_RANGE, "W1：128 の倍数でない長さは断る");
    CHECK(mrp1c_write_flash(&C, 0xFFF80, data, 0x100, &wr, &bad, 0) == MRP1_E_RANGE, "W1：1 MB を超えるのは断る");
    CHECK(fk.gbTriggers == 0 && memcmp(img, fk.rom, 0x100000) == 0, "W1：断ったときは何も書かない");

    /* 書いても中身が変わらない（照合が合わない）：最初の 128 バイトで止める */
    gbmem_fresh(); fk.gbProgFail = 1;
    rc = mrp1c_write_flash(&C, 0x60000, data, 0x8000, &wr, &bad, 0);
    CHECK(rc == MRP1_E_VERIFY && bad > 0 && wr == 0 && fk.gbTriggers == 1, "W1：照合が合わなければ、その場で止める（%d、%u、%u）", rc, bad, fk.gbTriggers);
    CHECK(fk.gbFlashMode == 0 && !fk.gbMbcOff && !fk.gbAll && !fk.gbMmcOn, "W1：止めたあとも元どおり");
    fk.gbProgFail = 0;

    /* ヘッダーは GB メモリでも、窓のしるしや ID が違えば書かない（見分けがつかなければ書かない側） */
    gbmem_fresh(); memcpy(img, fk.rom, 0x100000); fk.gbNoSig = 1;
    CHECK(mrp1c_write_flash(&C, 0x60000, data, 0x80, &wr, &bad, 0) == MRP1_E_UNSUPPORTED && fk.gbTriggers == 0, "W1：窓のしるしが見えなければ書かない");
    gbmem_fresh(); fk.gbDevice = 0x88;
    CHECK(mrp1c_write_flash(&C, 0x60000, data, 0x80, &wr, &bad, 0) == MRP1_E_UNSUPPORTED && fk.gbTriggers == 0, "W1：品番が 89 でなければ書かない");
    gbmem_fresh(); fk.gbMaker = 0x01;
    CHECK(mrp1c_write_flash(&C, 0x60000, data, 0x80, &wr, &bad, 0) == MRP1_E_UNSUPPORTED && fk.gbTriggers == 0, "W1：メーカーが C2 でなければ書かない");
    CHECK(memcmp(img, fk.rom, 0x100000) == 0 && fk.gbFlashMode == 0 && !fk.gbMbcOff && !fk.gbMmcOn, "W1：断ったときは何も書かず、元どおり");
    /* 遅いチップ：書き終わりの知らせのあと、中身が入るのが遅い（2026-12-12 実機の止まり方）。待ち直して成功にする */
    gbmem_fresh(); fk.gbLateReads = 8500;
    rc = mrp1c_write_flash(&C, 0x64000, data + 0x4000, 0x80, &wr, &bad, 0);
    CHECK(rc == 0 && wr == 0x80 && memcmp(fk.rom + 0x64000, data + 0x4000, 0x80) == 0 && C.flash.late == 1, "遅いチップ：待ち直して照合が合えば成功（%d、待ち直し %u）", rc, C.flash.late);
    fk.gbLateReads = 0;
    /* 止まったときの手がかり：4 ページの 3 枚目で止まる → 合ったのは 2 枚、止まった番地と頭 8 バイトが分かる */
    gbmem_fresh(); fk.gbFailFrom = 2;
    rc = mrp1c_write_flash(&C, 0x60000, data, 0x8000, &wr, &bad, 0);
    CHECK(rc == MRP1_E_VERIFY && wr == 0x100 && C.flash.failAddr == 0x60100 && C.flash.head[0] == 0xFF, "止まったページ（0x%05X）と、合った大きさ（%u）が分かる", C.flash.failAddr, wr);
    CHECK(memcmp(fk.rom + 0x60000, data, 0x100) == 0 && fk.rom[0x60100] == 0xFF, "止まったページより前は書けていて、止まったページは FF のまま");
    fk.gbFailFrom = 0; connect_gb();   /* 止まったあとは ABORT で電源が切れている（ダンパーは毎回 SELECT からやり直す） */
    rc = mrp1c_write_flash(&C, 0x60000, data, 0x8000, &wr, &bad, 0);
    CHECK(rc == 0 && memcmp(fk.rom + 0x60000, data, 0x8000) == 0, "止まったあと、もう一度「全部」：書いたページは飛ばして続きから書ける（%d）", rc);
    /* 最後のバイトによって合図の位置を変える */
    {
        static uint8_t f0[0x200];
        for (int i = 0; i < 0x200; i++) f0[i] = (uint8_t)(i * 5 + 2);
        f0[0x7F] = 0xF0;                                   /* 1 枚目：最後が F0 */
        f0[0x80 + 0x7F] = 0xF0; f0[0x80 + 0x7E] = 0xF0;    /* 2 枚目：最後の 2 つが F0 */
        f0[0x100 + 0x40] = 0xF0;                           /* 3 枚目：途中に F0（今までどおり） */
        for (int any = 0; any < 2; any++) {
            gbmem_fresh(); fk.gbTrigAny = any; memcpy(img, fk.rom, 0x100000);
            rc = mrp1c_write_flash(&C, 0x60000, f0, 0x200, &wr, &bad, 0);
            if (any) {
                CHECK(rc == 0 && wr == 0x200 && memcmp(fk.rom + 0x60000, f0, 0x200) == 0 && fk.gbF0Abort == 0,
                      "最後が F0 のページ：F0 でない位置で合図して書ける（%d、%u）", rc, wr);
                memcpy(img + 0x60000, f0, 0x200);
                CHECK(memcmp(img, fk.rom, 0x100000) == 0 && fk.gbProgOverwrite == 0, "最後が F0 のページ：ほかは 1 バイトも変わらない");
            } else {
                CHECK(rc == MRP1_E_VERIFY && wr == 0 && C.flash.failAddr == 0x60000 && fk.gbF0Abort == 0 && fk.gbTriggers == 0,
                      "合図が 7F でなければならないチップなら：書き始まらず、その場で止まる（%d）", rc);
                CHECK(memcmp(img, fk.rom, 0x100000) == 0, "そのときも何も変わらない（FF のまま）");
                connect_gb();
            }
            CHECK(fk.gbFlashBad == 0 && fk.gbBadCmds == 0 && fk.gb77 == 0, "最後が F0 のページ：ほかの命令は送らない");
            fk.gbTrigAny = 0;
        }
        /* ふつうのページ（最後が F0 でない）は、どちらのチップでも今までどおり */
        static uint8_t nf0[0x400];
        for (int i = 0; i < 0x400; i++) nf0[i] = (uint8_t)(i * 3 + 1);
        for (int pg = 0; pg < 8; pg++) if (nf0[pg * 0x80 + 0x7F] == 0xF0) nf0[pg * 0x80 + 0x7F] = 0x0F;
        gbmem_fresh(); fk.gbTrigAny = 0;
        rc = mrp1c_write_flash(&C, 0x60000, nf0, 0x400, &wr, &bad, 0);
        CHECK(rc == 0 && memcmp(fk.rom + 0x60000, nf0, 0x400) == 0 && fk.gbTriggers == 8, "ふつうのページは今までどおり 7F で合図（7F だけのチップでも書ける）（%d）", rc);
        /* 全部 F0 のページ：合図が出せないので書かない */
        static uint8_t allf0[0x80]; memset(allf0, 0xF0, sizeof allf0);
        gbmem_fresh(); memcpy(img, fk.rom, 0x100000);
        rc = mrp1c_write_flash(&C, 0x60000, allf0, 0x80, &wr, &bad, 0);
        CHECK(rc == MRP1_E_UNSUPPORTED && fk.gbTriggers == 0 && memcmp(img, fk.rom, 0x100000) == 0, "全部 F0 のページは書かない（%d）", rc);
        connect_gb();
    }
    /* GB メモリ以外には書かない */
    fk_make_rom(FK_MBC5, 0x19, 0x04, 0x00, "SOME GAME"); connect_gb();
    CHECK(mrp1c_write_flash(&C, 0x60000, data, 0x80, &wr, &bad, 0) == MRP1_E_UNSUPPORTED, "W1：GB メモリ以外には書かない");
}

/* W2：隠れた地図の FF の項目に足す（仮想空間。書き方は nocash の報告の仮説） */
static void gbmem_map_like_rico(void) {
    static const uint8_t ten[10] = { 0x01, 0x00, 0x30, 0x40, 0x00, 0x03, 0x24, 0x09, 0x10, 0x58 };
    memset(fk.gbMap, 0xFF, 256);
    fk.gbMap[0] = 0xA8; fk.gbMap[1] = 0x00; fk.gbMap[2] = 0x00;   /* 項目 0：メニュー */
    fk.gbMap[3] = 0x2C; fk.gbMap[4] = 0x04; fk.gbMap[5] = 0x00;   /* 項目 1：カービィ */
    memcpy(fk.gbMap + 0x6E, ten, 10);
    fk.gbMap[0x7E] = 0x00; fk.gbMap[0x7F] = 0x00;
}
static void t_gbmem_w2(void) {
    uint8_t want[128], before[256], img[0x400]; uint32_t bad = 0; int rc;
    gbmem_fresh(); gbmem_map_like_rico(); fk.gbProt = 0x0003;
    memcpy(want, fk.gbMap, 128); want[6] = 0x00; want[7] = 0x0C; want[8] = 0x00;   /* 項目 2：テトリス（MBC なし、32 KB、ブロック 3） */
    memcpy(before, fk.gbMap, 256);
#ifdef MR_POCHI
    rc = mrp1c_write_map(&C, want, &bad);
    CHECK(rc == MRP1_E_UNSUPPORTED && fk.gb60 == 0 && memcmp(before, fk.gbMap, 256) == 0, "W2：ポチは断る（%d）", rc);
    return;
#endif
    for (int i = 0; i < 0x400; i++) img[i] = fk.rom[i * 0x400];
    rc = mrp1c_write_map(&C, want, &bad);
    CHECK(rc == 0 && bad == 0 && memcmp(fk.gbMap, want, 128) == 0, "W2：項目 2 にテトリスを足す（%d、%u）", rc, bad);
    CHECK(memcmp(fk.gbMap + 128, before + 128, 128) == 0, "W2：地図の後半は変わらない");
    int chg = 0; for (int i = 0; i < 128; i++) if (fk.gbMap[i] != before[i]) chg++;
    CHECK(chg == 3 && fk.gbMap[0x6E] == 0x01 && fk.gbMap[0x77] == 0x58 && fk.gbMap[0x7F] == 0x00, "W2：変わったのは項目 2 の 3 バイトだけ（%d）。10 バイトと終わりはそのまま", chg);
    CHECK(fk.gbMapWrites == 1 && fk.gb60 == 1, "W2：地図に 1 回書いた");
    CHECK(C.map.valid && C.map.entry == 2 && C.map.rb[0] == 0x00 && C.map.rb[1] == 0x0C && C.map.rb[2] == 0x00,
          "W2 記録：変えた項目 2 と、その読み戻し 3 バイトが答えに入る（%u）", C.map.entry);
    CHECK(C.map.npoll >= 1 && C.map.npoll <= 8, "W2 記録：待つあいだの値を記録した（%u 回）", C.map.npoll);
    CHECK(fk.gbMapErase == 0, "W2：地図を消す命令（60 のあと 04）は 0 回");
    CHECK(fk.gbUnprot == 0 && fk.gbProt == 0x0003, "W2：ブロック 0 の保護を外す命令（60 のあと 40）は 0 回。保護はそのまま");
    CHECK(fk.gbBadCmds == 0 && fk.gbFlashBad == 0 && fk.gbTriggers == 0, "W2：保護の窓（0A・02）・本体を書く・ほかの命令は 0 回");
    int same = 1; for (int i = 0; i < 0x400; i++) if (img[i] != fk.rom[i * 0x400]) same = 0;
    CHECK(same, "W2：本体（1 MB）は変わらない");
    CHECK(fk.gbFlashMode == 0 && !fk.gbMbcOff && !fk.gbAll && !fk.gbMmcOn, "W2：終わったら元どおり");
    rc = mrp1c_read(&C, MRP1_SPACE_MAP, 0, 128, buf, 0);
    CHECK(rc == 0 && memcmp(buf, want, 128) == 0, "W2：そのあと地図をふつうに読める");
    /* もう同じ地図：命令を送らずに済ませる */
    rc = mrp1c_write_map(&C, want, &bad);
    CHECK(rc == 0 && fk.gb60 == 1 && fk.gbMapWrites == 1, "W2：同じ地図なら書かずに済ませる（%d）", rc);
    CHECK(C.map.valid && C.map.entry == 0xFF && C.map.npoll == 0, "W2 記録：書かなかったときは、項目なし・値なし");
    /* 断る：FF でない項目・項目 0・10 バイト・終わり・項目のあと */
    static const struct { int at; uint8_t v; const char *why; } ng[] = {
        { 4, 0x08, "カービィの項目（FF でない）" }, { 0, 0x28, "メニューの項目 0" }, { 0x70, 0x20, "10 バイト" },
        { 0x7F, 0x01, "終わりの値" }, { 0x7E, 0x01, "終わりの前" }, { 0x40, 0x00, "項目 7 のあと（FF の場所）" } };
    for (unsigned n = 0; n < sizeof ng / sizeof ng[0]; n++) {
        uint8_t w2[128]; memcpy(w2, want, 128); w2[ng[n].at] = ng[n].v;
        memcpy(before, fk.gbMap, 256); int g = fk.gb60;
        rc = mrp1c_write_map(&C, w2, &bad);
        CHECK(rc == MRP1_E_RANGE && fk.gb60 == g && memcmp(before, fk.gbMap, 256) == 0, "W2：%s を変えるなら書かない（%d）", ng[n].why, rc);
    }
    /* 2 本目（項目 3）も足せる */
    { uint8_t w3[128]; memcpy(w3, want, 128); w3[9] = 0x2C; w3[10] = 0x10; w3[11] = 0x00;
      rc = mrp1c_write_map(&C, w3, &bad);
      CHECK(rc == 0 && memcmp(fk.gbMap, w3, 128) == 0 && fk.gbMapErase == 0, "W2：次の FF の項目（項目 3）にも足せる（%d）", rc); }
    /* 地図の形がおかしい（7F が 00 でない）なら書かない */
    gbmem_fresh(); gbmem_map_like_rico(); fk.gbMap[0x7F] = 0x01; memcpy(before, fk.gbMap, 256);
    { uint8_t w4[128]; memcpy(w4, fk.gbMap, 128); w4[6] = 0; w4[7] = 0x0C; w4[8] = 0;
      CHECK(mrp1c_write_map(&C, w4, &bad) == MRP1_E_RANGE && fk.gb60 == 0 && memcmp(before, fk.gbMap, 256) == 0, "W2：地図の形がおかしければ書かない"); }
    /* 書いても変わらないチップ：照合で止める */
    gbmem_fresh(); gbmem_map_like_rico(); fk.gbMapFail = 1; memcpy(before, fk.gbMap, 256);
    rc = mrp1c_write_map(&C, want, &bad);
    CHECK(rc == MRP1_E_VERIFY && bad == 3 && memcmp(before, fk.gbMap, 256) == 0 && C.flash.failAddr == 0, "W2：照合が合わなければ止める（%d、%u）", rc, bad);
    CHECK(C.map.valid && C.map.entry == 2 && C.map.rb[0] == 0xFF && C.map.rb[1] == 0xFF && C.map.rb[2] == 0xFF,
          "W2 記録：効かなかったときは、項目 2 の読み戻しが FF のままと分かる");
    CHECK(C.map.ext && C.map.npoll >= 1 && C.map.f0 <= C.map.polls + 1, "W2 記録：直前の読み・0104・F0 の回数も答えに入る（待ち %u、F0 %u、直前 %02X %02X）", C.map.polls, C.map.f0, C.map.pre7F, C.map.pre104);
    CHECK(fk.gbFlashMode == 0 && !fk.gbMbcOff && !fk.gbMmcOn && fk.gbMapErase == 0, "W2：止めたあとも元どおり。消さない");
    fk.gbMapFail = 0;
    /* 一部だけ変わるチップ：照合で止め、読み戻しで一部だけと分かる */
    gbmem_fresh(); gbmem_map_like_rico(); fk.gbMapOnly = 7 + 1;
    rc = mrp1c_write_map(&C, want, &bad);
    CHECK(rc == MRP1_E_VERIFY && bad == 2 && C.map.valid && C.map.entry == 2 && C.map.rb[0] == 0xFF && C.map.rb[1] == 0x0C && C.map.rb[2] == 0xFF,
          "W2 記録：一部だけ変わった形が読み戻しで分かる（%d、%u）", rc, bad);
    fk.gbMapOnly = 0;
    /* ステップ 1 の非破壊観測：書かない・消さない・保護を変えない。対照（地図を読む命令）は地図の値が見え、戻したあとはふだんに戻る */
    gbmem_fresh(); gbmem_map_like_rico(); memcpy(before, fk.gbMap, 256);
    { uint8_t ob[34]; uint8_t img2[0x400];
      for (int i = 0; i < 0x400; i++) img2[i] = fk.rom[i * 0x400];
      rc = mrp1c_read(&C, MRP1_SPACE_MAPOBS, 0, 34, ob, 0);
      CHECK(rc == 0 && ob[33] == 1 && ob[32] == 1, "観測：読めて、戻したあとはふだんと同じ（%d、%u）", rc, ob[32]);
      CHECK(ob[8] == 0xA8 && ob[9] == 0x00 && ob[11] == 0x2C && ob[12] == 0x00, "観測：対照（地図を読む命令）のあとは地図の値が見える（%02X %02X %02X）", ob[8], ob[9], ob[11]);
      CHECK(memcmp(ob + 16, ob, 8) == 0, "観測：状態を見せないチップでは、前置きのあともふだんの中身");
      CHECK(memcmp(before, fk.gbMap, 256) == 0 && fk.gbMapWrites == 0 && fk.gbMapErase == 0 && fk.gbUnprot == 0 && fk.gbFlashBad == 0 && fk.gbTriggers == 0,
            "観測：地図は変わらない。書く・消す・保護を外す・ほかの命令は 0 回");
      int same = 1; for (int i = 0; i < 0x400; i++) if (img2[i] != fk.rom[i * 0x400]) same = 0;
      CHECK(same, "観測：本体（1 MB）も変わらない");
      CHECK(fk.gbFlashMode == 0 && !fk.gbFlashStep && !fk.gbPre60 && !fk.gbMbcOff && !fk.gbMmcOn, "観測：終わったら元どおり"); }
    /* 前置きで状態を見せるチップ：段 2 だけ違う値が見える */
    gbmem_fresh(); gbmem_map_like_rico(); fk.gbPre60Show = 1;
    { uint8_t ob[34];
      rc = mrp1c_read(&C, MRP1_SPACE_MAPOBS, 0, 34, ob, 0);
      CHECK(rc == 0 && ob[16] == 0x80 && ob[21] == 0x80 && ob[32] == 1, "観測：前置きを受け付けて状態を見せるチップなら、段 2 で違う値が見える（%02X）", ob[16]); }
    fk.gbPre60Show = 0;
    /* 版 2（ステップ 2）：前置きのあとの ID 読み。書く・消す・保護を外す・保護をかけるは送らない。保護は変わらない */
    gbmem_fresh(); gbmem_map_like_rico(); fk.gbProt = 0x0003; memcpy(before, fk.gbMap, 256);
    { uint8_t ob[76]; uint8_t img2[0x400];
      for (int i = 0; i < 0x400; i++) img2[i] = fk.rom[i * 0x400];
      int bad0 = fk.gbFlashBad;
      rc = mrp1c_read(&C, MRP1_SPACE_MAPOBS, 0, 76, ob, 0);
      CHECK(rc == 0 && ob[33] == 2 && ob[74] == 1 && ob[75] == 1, "観測 2：読めて、戻ったあとはふだん、2 回の ID 読みは同じ（%d、%u、%u）", rc, ob[74], ob[75]);
      CHECK(ob[42] == 0xC2 && ob[43] == 0x89, "観測 2：対照の ID 読みでメーカー・品番が見える");
      CHECK(memcmp(ob + 50, ob + 34, 8) == 0, "観測 2：前置きのあとの 90 を知らないチップでは、ふだんの中身のまま");
      CHECK(memcmp(before, fk.gbMap, 256) == 0 && fk.gbMapWrites == 0 && fk.gbMapErase == 0 && fk.gbUnprot == 0 && fk.gbTriggers == 0 && fk.gbProt == 0x0003,
            "観測 2：地図・保護は変わらない。書く・消す・保護を外す命令は 0 回");
      CHECK(fk.gbFlashBad - bad0 == 1, "観測 2：偽カートが知らない命令として数えたのは、前置きのあとの 90 の 1 回だけ（%d）", fk.gbFlashBad - bad0);
      int same = 1; for (int i = 0; i < 0x400; i++) if (img2[i] != fk.rom[i * 0x400]) same = 0;
      CHECK(same, "観測 2：本体も変わらない");
      CHECK(fk.gbFlashMode == 0 && !fk.gbPre60 && !fk.gbMbcOff && !fk.gbMmcOn, "観測 2：終わったら元どおり"); }
    /* 前置きのあとの ID 読みで地図の保護を見せるチップ：保護ありなら C2、なしなら 00 が見える */
    for (int mp = 0; mp < 2; mp++) {
        gbmem_fresh(); gbmem_map_like_rico(); fk.gbPre60Id = 1; fk.gbMapProt = mp;
        uint8_t ob[76];
        rc = mrp1c_read(&C, MRP1_SPACE_MAPOBS, 0, 76, ob, 0);
        CHECK(rc == 0 && ob[52] == (mp ? 0xC2 : 0x00) && ob[50] == 0xC2 && ob[74] == 1 && ob[75] == 1, "観測 2：地図の保護 %s が前置きのあとの ID 読みで見える（%02X）", mp ? "あり" : "なし", ob[52]);
    }
    fk.gbPre60Id = 0; fk.gbMapProt = 0;
    /* 版 3（観測 3）：偶数バンクでの ID 読み。A14 を見るチップでは読めず、見ないチップでは読める。どちらも何も変わらない */
    for (int low = 0; low < 2; low++) {
        gbmem_fresh(); gbmem_map_like_rico(); fk.gbLowDecode = low; fk.gbProt = 0x0003; memcpy(before, fk.gbMap, 256);
        uint8_t ob[101];
        rc = mrp1c_read(&C, MRP1_SPACE_MAPOBS, 0, 101, ob, 0);
        CHECK(rc == 0 && ob[33] == 3 && ob[100] == 1 && ob[76] == 0xC2 && ob[77] == 0x89, "観測 3：バンク 1 の ID 読み（対照）は 2 回とも同じ（%d）", rc);
        if (low) CHECK(ob[84] == 0xC2 && ob[85] == 0x89, "観測 3：A14 を見ないチップでは、バンク 2 でも ID が読める（%02X %02X）", ob[84], ob[85]);
        else     CHECK(ob[84] != 0xC2 && ob[84] == ob[34], "観測 3：A14 を見るチップでは、バンク 2 では ID 読みに入らない（%02X）", ob[84]);
        CHECK(memcmp(before, fk.gbMap, 256) == 0 && fk.gbProt == 0x0003 && fk.gbMapWrites == 0 && fk.gbMapErase == 0 && fk.gbUnprot == 0 && fk.gbTriggers == 0,
              "観測 3：地図・保護は変わらない。書く・消す・保護を外す命令は 0 回（%s）", low ? "A14 を見ない" : "A14 を見る");
        CHECK(fk.gbFlashMode == 0 && !fk.gbMbcOff && !fk.gbMmcOn && fk.bank1 == 1, "観測 3：終わったら元どおり（バンク 1）");
    }
    fk.gbLowDecode = 0;
    /* 版 4（観測 4）：前置きの並びを 1 点ずつ変えた ID 読み。ふつうのチップでは 4 つとも対照と同じ。何も変わらない */
    gbmem_fresh(); gbmem_map_like_rico(); fk.gbProt = 0x0003; memcpy(before, fk.gbMap, 256);
    { uint8_t ob[142]; uint8_t img2[0x400];
      for (int i = 0; i < 0x400; i++) img2[i] = fk.rom[i * 0x400];
      rc = mrp1c_read(&C, MRP1_SPACE_MAPOBS, 0, 142, ob, 0);
      CHECK(rc == 0 && ob[33] == 4 && ob[141] == 1 && ob[100] == 1 && ob[75] == 1, "観測 4：読めて、最後の対照は最初の対照と同じ（%d）", rc);
      /* 偽カートは「前置きのあとの 90 は知らない命令」として扱うので、並びによって ふだん か 対照 のどちらかになる。
         どちらでもない値が出ないこと（＝何か新しい状態に入っていないこと）を確かめる */
      int ok4 = 1; for (int v = 0; v < 4; v++) if (memcmp(ob + 101 + v * 8, ob + 42, 8) != 0 && memcmp(ob + 101 + v * 8, ob + 34, 8) != 0) ok4 = 0;
      CHECK(ok4, "観測 4：ふつうのチップでは、4 つの並びとも ふだん か 対照の ID 読み のどちらか");
      CHECK(memcmp(before, fk.gbMap, 256) == 0 && fk.gbProt == 0x0003 && fk.gbMapWrites == 0 && fk.gbMapErase == 0 && fk.gbUnprot == 0 && fk.gbTriggers == 0,
            "観測 4：地図・保護は変わらない。書く・消す・保護を外す命令は 0 回");
      int same = 1; for (int i = 0; i < 0x400; i++) if (img2[i] != fk.rom[i * 0x400]) same = 0;
      CHECK(same, "観測 4：本体も変わらない");
      CHECK(fk.gbFlashMode == 0 && !fk.gbPre60 && !fk.gbMbcOff && !fk.gbMmcOn && fk.bank1 == 1, "観測 4：終わったら元どおり"); }
    /* 前置き 2 回で何か見せるチップなら、並び 1 だけ違う値が見える */
    gbmem_fresh(); gbmem_map_like_rico(); fk.gbPre60Twice = 1; fk.gbMapProt = 1;
    { uint8_t ob[142];
      rc = mrp1c_read(&C, MRP1_SPACE_MAPOBS, 0, 142, ob, 0);
      CHECK(rc == 0 && memcmp(ob + 101, ob + 42, 8) != 0 && memcmp(ob + 101, ob + 34, 8) != 0 && ob[141] == 1, "観測 4：前置き 2 回で違う答えをするチップなら、並び 1 が ふだん とも 対照 とも違って見える"); }
    fk.gbPre60Twice = 0; fk.gbMapProt = 0;
    /* /WP の観測：窓の手順（0A・02）だけ。フラッシュに書く・消す・保護を変える命令は 0 回。地図・保護・本体は変わらない */
    gbmem_fresh(); gbmem_map_like_rico(); fk.gbProt = 0x0003; memcpy(before, fk.gbMap, 256);
    { uint8_t ob[129]; uint8_t img2[0x400];
      for (int i = 0; i < 0x400; i++) img2[i] = fk.rom[i * 0x400];
      rc = mrp1c_read(&C, MRP1_SPACE_WPOBS, 0, 129, ob, 0);
      CHECK(rc == 0 && ob[128] == 1 && ob[0] == 0x21 && ob[32] == 0xC2 && ob[33] == 0x89, "WP 観測：読めた（%d）", rc);
      CHECK(fk.gbWp == 1 && fk.gbWpCmds == 2 && fk.gbBadCmds == 0, "WP 観測：窓の手順 0A・02 を 1 回ずつ（偽カートでは /WP が上がった）");
      CHECK(memcmp(before, fk.gbMap, 256) == 0 && fk.gbProt == 0x0003 && fk.gbMapWrites == 0 && fk.gbMapErase == 0 && fk.gbUnprot == 0 && fk.gbTriggers == 0,
            "WP 観測：地図・保護は変わらない。書く・消す・保護を外す命令は 0 回");
      int same = 1; for (int i = 0; i < 0x400; i++) if (img2[i] != fk.rom[i * 0x400]) same = 0;
      CHECK(same, "WP 観測：本体も変わらない");
      CHECK(ob[88] == 0xA8 && ob[96] == 0x21, "WP 観測：/WP のあとも地図を読む命令が効き、窓のしるしも見える");
      CHECK(fk.gbFlashMode == 0 && !fk.gbMbcOff && !fk.gbMmcOn, "WP 観測：窓は閉じて、元どおり"); }
    /* 品番が違えば、窓の手順は送らない */
    gbmem_fresh(); gbmem_map_like_rico(); fk.gbDevice = 0x88;
    { uint8_t ob[129]; rc = mrp1c_read(&C, MRP1_SPACE_WPOBS, 0, 129, ob, 0);
      CHECK(rc == MRP1_E_VERIFY && fk.gbWpCmds == 0, "WP 観測：品番が違えば窓の手順は送らない（%d）", rc); }
    /* 版 5（観測 5）：窓の 32 バイトを前と後に読む（読むだけ）。窓のしるしが見え、何も変わらず、窓は閉じて終わる */
    gbmem_fresh(); gbmem_map_like_rico(); fk.gbProt = 0x0003; memcpy(before, fk.gbMap, 256);
    { uint8_t ob[206];
      rc = mrp1c_read(&C, MRP1_SPACE_MAPOBS, 0, 206, ob, 0);
      CHECK(rc == 0 && ob[33] == 5 && ob[141] == 1, "観測 5：読めた（%d、版 %u）", rc, ob[33]);
      CHECK(ob[142] == 0x21 && ob[147] == 0x87 && ob[148] == 0x78 && ob[149] == 0x5A && ob[174] == 0x21, "観測 5：前と後の窓で、窓のしるしが見える");
      CHECK(memcmp(ob + 142, ob + 174, 32) == 0, "観測 5：ふつうのチップでは、前と後の窓は同じ");
      CHECK(memcmp(before, fk.gbMap, 256) == 0 && fk.gbProt == 0x0003 && fk.gbMapWrites == 0 && fk.gbMapErase == 0 && fk.gbUnprot == 0 && fk.gbTriggers == 0,
            "観測 5：地図・保護は変わらない");
      CHECK(fk.gbFlashMode == 0 && !fk.gbMbcOff && !fk.gbMmcOn, "観測 5：窓は閉じて、元どおり"); }
    /* GB メモリ以外・ID が違うカートでは命令を送らない */
    gbmem_fresh(); gbmem_map_like_rico(); fk.gbDevice = 0x88;
    { uint8_t ob[34]; rc = mrp1c_read(&C, MRP1_SPACE_MAPOBS, 0, 34, ob, 0);
      CHECK(rc == MRP1_E_VERIFY && fk.gb60 == 0 && fk.gb77 == 0, "観測：品番が違えば地図の命令は送らない（%d）", rc); }
    /* 窓のしるし・ID が違えば書かない */
    gbmem_fresh(); gbmem_map_like_rico(); fk.gbNoSig = 1;
    CHECK(mrp1c_write_map(&C, want, &bad) == MRP1_E_UNSUPPORTED && fk.gb60 == 0, "W2：窓のしるしが見えなければ書かない");
    gbmem_fresh(); gbmem_map_like_rico(); fk.gbDevice = 0x88;
    CHECK(mrp1c_write_map(&C, want, &bad) == MRP1_E_UNSUPPORTED && fk.gb60 == 0, "W2：品番が 89 でなければ書かない");
    /* 地図の準備のときに、本体の書き込み（番地 0）を頼まれても書かない（準備の印を取り違えない） */
    gbmem_fresh(); gbmem_map_like_rico();
    { uint16_t m = 0; uint8_t z[128]; memset(z, 0, sizeof z);
      for (int i = 0; i < 0x400; i++) img[i] = fk.rom[i * 0x400];
      CHECK(gb_begin(MRP1_SPACE_MAPW, MRP1_MODE_WRITE, 128) == MRP1_OK, "W2：地図の準備");
      CHECK(gb_write(MRP1_SPACE_FLASH, 0, z, 128, &m) == MRP1_E_ORDER && fk.gbTriggers == 0 && fk.gb60 == 0, "W2：地図の準備のまま本体（ブロック 0）を頼まれても書かない");
      int s2 = 1; for (int i = 0; i < 0x400; i++) if (img[i] != fk.rom[i * 0x400]) s2 = 0;
      CHECK(s2, "W2：そのとき本体は変わらない");
      gb_abort(); }
    /* GB メモリ以外には書かない */
    fk_make_rom(FK_MBC5, 0x19, 0x04, 0x00, "SOME GAME"); connect_gb();
    CHECK(mrp1c_write_map(&C, want, &bad) == MRP1_E_UNSUPPORTED, "W2：GB メモリ以外には書かない");
}

static void t_gbmem(void) {
    fk_make_rom(FK_GBMEM, 0x19, 0x05, 0x00, "NP M-MENU  MENU");   /* フラッシュ 1 MB（ヘッダーはメニュー：128 KB） */
    connect_gb();
    Mrp1GbInfo gi;
    CHECK(mrp1c_gb_info(&C, &gi) == 0 && gi.mapper == MRP1_GB_GBMEM, "GB メモリを見分ける（%u）", gi.mapper);
    CHECK(gi.romSize == 0x100000 && gi.saveSize == 0x20000 && (gi.flags & MRP1_GBF_BATTERY), "1 MB・セーブ 128 KB・電池あり（%u、%u）", gi.romSize, gi.saveSize);
    CHECK(fk.gbEnters == 0 && fk.busWrites == 0, "見分けるときは何も書かない（%u）", fk.busWrites);
    int rc = mrp1c_read(&C, MRP1_SPACE_ROM, 0, gi.romSize, buf, 0);
    { uint32_t k = 0; while (k < 0x100000 && buf[k] == fk.rom[k]) k++;
      CHECK(rc == 0 && k == 0x100000, "フラッシュ 1 MB を 1 バイトも違わずに読む（%d、最初の違い %X）", rc, k); }
    rc = mrp1c_read(&C, MRP1_SPACE_SAVE, 0, gi.saveSize, buf, 0);
    CHECK(rc == 0 && memcmp(buf, fk.ram, 0x20000) == 0, "セーブ 128 KB（16 バンク）を読む（%d）", rc);
    CHECK(fk.gbBadCmds == 0 && fk.ramWrites == 0, "書く命令・地図を切り替える命令は一度も出さない（%u、%u）", fk.gbBadCmds, fk.ramWrites);
    CHECK(!fk.gbAll && !fk.gbMmcOn, "終わったらメニューの地図に戻し、隠し窓を閉じる");
    rc = mrp1c_read(&C, MRP1_SPACE_ROM, 0x4000, 16, buf, 0);
    CHECK(rc == 0 && memcmp(buf, fk.rom + 0x4000, 16) == 0, "続けて読んでも読める");
    uint8_t b[6] = { MRP1_SPACE_SAVE, MRP1_MODE_WRITE, 0x00, 0x00, 0x02, 0 };
    CHECK(mrp1c_call(&C, MRP1_BEGIN, b, 6, 500) == MRP1_E_UNSUPPORTED, "セーブの書き戻しは断る");
    mrp1c_abort(&C);
    connect_gb(); mrp1c_gb_info(&C, &gi);
    /* 隠れた地図：ID が Macronix なら AA 55 77 を 2 回で読む。書く・消す命令は出さない */
    rc = mrp1c_read(&C, MRP1_SPACE_MAP, 0, 256, buf, 0);
    CHECK(rc == 0 && memcmp(buf, fk.gbMap, 256) == 0, "隠れた地図 256 バイトを読む（%d）", rc);
    CHECK(fk.gb77 >= 2 && fk.gb77 % 2 == 0 && fk.gbFlashBad == 0 && fk.gbBadCmds == 0, "地図の命令は 2 回ずつ（ポチは 64 バイトずつ読むので 8 回）、書く・消す命令は 0（%u、%u）", fk.gb77, fk.gbFlashBad);
    CHECK(fk.gbFlashMode == 0 && !fk.gbMbcOff && !fk.gbAll && !fk.gbMmcOn, "終わったら読む状態・MBC あり・メニューの地図・窓を閉じる");
    rc = mrp1c_read(&C, MRP1_SPACE_ROM, 0, 0x8000, buf, 0);
    CHECK(rc == 0 && memcmp(buf, fk.rom, 0x8000) == 0, "地図のあとも ROM がふつうに読める");
    fk.gbMaker = 0x01; fk.gb77 = 0;
    CHECK(mrp1c_read(&C, MRP1_SPACE_MAP, 0, 256, buf, 0) == MRP1_E_VERIFY && fk.gb77 == 0, "ID が Macronix でなければ、地図の命令は送らない");
    fk.gbMaker = 0xC2;
    CHECK(mrp1c_read(&C, MRP1_SPACE_MAP, 0x80, 0x81, buf, 0) == MRP1_E_RANGE, "地図は 256 バイトまで");
    /* フラッシュの ID とセクター保護（読むだけ） */
    {
        uint8_t id[MRP1_FLASHID_LEN];
        fk.gbFlashBad = 0; fk.gbProt = 0x0003;
        rc = mrp1c_read(&C, MRP1_SPACE_FLASHID, 0, MRP1_FLASHID_LEN, id, 0);
        CHECK(rc == 0 && id[0] == 0xC2 && id[1] == 0x89, "ID：メーカー C2・品番（%d）", rc);
        int ok = 1; for (int n = 0; n < 16; n++) if (id[2 + n] != (n < 2 ? 1 : 0)) ok = 0;
        CHECK(ok, "ID：ブロック 0 の 2 セクターだけ保護（前半・後半）");
        CHECK(fk.gbFlashBad == 0 && fk.gbBadCmds == 0, "ID：書く・消す・保護を変える命令は 0");
        CHECK(fk.gbFlashMode == 0 && !fk.gbMbcOff && !fk.gbAll && !fk.gbMmcOn, "ID：終わったら元どおり");
        fk.gbProt = 0x0400;   /* ブロック 5 の前半だけ */
        CHECK(mrp1c_read(&C, MRP1_SPACE_FLASHID, 0, MRP1_FLASHID_LEN, id, 0) == 0 && id[2] == 0 && id[3] == 0 && id[12] == 1 && id[13] == 0, "ID：保護の場所をブロックごとに読み分ける");
        fk.gbProt = 0x0003; fk.gbIdA14Only = 1;   /* 上の番地ビットを無視しないチップ */
        memset(fk.rom + 0x24000, 0x01, 4);             /* ブロック 1 前半の 4000〜4003 がたまたま 01 */
        CHECK(mrp1c_read(&C, MRP1_SPACE_FLASHID, 0, MRP1_FLASHID_LEN, id, 0) == 0 && id[2] == 1 && id[4] == 0xEE && id[17] == 0xEE, "ID：ID 読みに入れないブロックは EE（ふつうのデータを保護と読まない）");
        fk.gbIdA14Only = 0;
        rc = mrp1c_read(&C, MRP1_SPACE_ROM, 0, 0x8000, buf, 0);
        CHECK(rc == 0 && memcmp(buf, fk.rom, 0x8000) == 0, "ID のあとも ROM がふつうに読める");
        fk.gbMaker = 0x01;
        CHECK(mrp1c_read(&C, MRP1_SPACE_FLASHID, 0, MRP1_FLASHID_LEN, id, 0) == MRP1_E_VERIFY && fk.gbFlashBad == 0, "ID：Macronix でなければ止める");
        fk.gbMaker = 0xC2;
        CHECK(mrp1c_read(&C, MRP1_SPACE_FLASHID, 0, 4, id, 0) == MRP1_E_RANGE, "ID：長さは 18 バイトだけ");
        /* 保護の読み比べ（読むだけ）：16 か所で +0〜+3 */
        {
            static const uint32_t at[MRP1_PROBE_COUNT] = MRP1_PROBE_ADDRS;
            uint8_t pr[MRP1_FLASHPROBE_LEN]; uint8_t before[0x100000 / 64];
            for (unsigned i = 0; i < sizeof before; i++) before[i] = fk.rom[i * 64];
            fk.gbFlashBad = 0; fk.gbBadCmds = 0; fk.gbProt = 0x0001;   /* 前半 64 KB だけ保護 */
            rc = mrp1c_read(&C, MRP1_SPACE_FLASHID, 1, MRP1_FLASHPROBE_LEN, pr, 0);
            int good = rc == 0;
            for (int n = 0; n < MRP1_PROBE_COUNT; n++) {
                uint8_t want = (uint8_t)((0x0001 >> (at[n] >> 16)) & 1);
                if (pr[n * 4] != 0xC2 || pr[n * 4 + 1] != 0x89 || pr[n * 4 + 2] != want) good = 0;
            }
            CHECK(good, "読み比べ：16 か所とも ID 読みに入り、保護の値を場所ごとに読み分ける（%d）", rc);
            int same = 1; for (unsigned i = 0; i < sizeof before; i++) if (before[i] != fk.rom[i * 64]) same = 0;
            CHECK(same && fk.gbFlashBad == 0 && fk.gbBadCmds == 0 && fk.gbTriggers == 0, "読み比べ：書く・消す・保護を変える命令は 0。中身は変わらない");
            CHECK(fk.gbFlashMode == 0 && !fk.gbMbcOff && !fk.gbAll && !fk.gbMmcOn, "読み比べ：終わったら元どおり");
            CHECK(mrp1c_read(&C, MRP1_SPACE_FLASHID, 1, 32, pr, 0) == MRP1_E_RANGE, "読み比べ：長さは 64 バイトだけ");
            CHECK(mrp1c_read(&C, MRP1_SPACE_FLASHID, 2, MRP1_FLASHPROBE_LEN, pr, 0) == MRP1_E_RANGE, "読み比べ：番地は 1 だけ");
            fk.gbProt = 0x0003;
        }
    }
    /* ふつうの MBC5 の 128 KB のゲーム（タイトルが違う）には、隠し窓の命令を送らない */
    fk_make_rom(FK_MBC5, 0x19, 0x02, 0x00, "SOME GAME");
    connect_gb();
    CHECK(mrp1c_gb_info(&C, &gi) == 0 && gi.mapper == MRP1_GB_MBC5 && gi.romSize == 0x20000, "ふつうの MBC5 は MBC5 のまま");
    CHECK(mrp1c_read(&C, MRP1_SPACE_MAP, 0, 16, buf, 0) == MRP1_E_UNSUPPORTED, "GB メモリ以外では地図は読まない");
}

static void t_tama5(void) {
    fk_make_rom(FK_TAMA5, 0xFD, 0x04, 0x00, "GB TAMAGOTCHI 3");   /* 512 KB */
    connect_gb();
    Mrp1GbInfo gi;
    CHECK(mrp1c_gb_info(&C, &gi) == 0 && gi.mapper == MRP1_GB_TAMA5, "TAMA5 を見分ける（%u）", gi.mapper);
    CHECK(gi.romSize == 524288 && gi.saveSize == 32 && (gi.flags & MRP1_GBF_BATTERY) && (gi.flags & MRP1_GBF_RTC),
          "512 KB、セーブ 32 バイト、電池あり、時計あり");
    CHECK(mrp1c_read(&C, MRP1_SPACE_ROM, 0, gi.romSize, buf, 0) == 0 && memcmp(buf, fk.rom, gi.romSize) == 0,
          "ROM 512 KB をバンク 0〜31 まで正しく読む");
    CHECK(mrp1c_read(&C, MRP1_SPACE_SAVE, 0, 32, buf, 0) == 0 && memcmp(buf, fk.t5Ram, 32) == 0,
          "内部 RAM 32 バイトを読む（忙しいあいだは待つ）");
    CHECK(fk.t5RamWrites == 0 && fk.t5RtcCmds == 0, "書く命令も時計の命令も出していない（%u、%u）", fk.t5RamWrites, fk.t5RtcCmds);
    CHECK(fk.romAreaWrites == 0, "0000-7FFF には一度も書かない（%u）", fk.romAreaWrites);
    /* 時計（TC8521）：4 ページ × 16 レジスタ。13〜15 は触らず 0 */
    for (int pg = 0; pg < 4; pg++) for (int r = 0; r < 16; r++) fk.t5Pages[pg][r] = (uint8_t)((pg * 5 + r * 3 + 1) & 0x0F);
    CHECK(mrp1c_read(&C, MRP1_SPACE_RTC, 0, 64, buf, 0) == 0, "時計 64 ニブルを読む");
    int same = 1;
    for (int pg = 0; pg < 4; pg++) for (int r = 0; r < 16; r++) if (buf[pg * 16 + r] != (r < 13 ? fk.t5Pages[pg][r] : 0)) same = 0;
    CHECK(same, "時計：4 ページとも正しい並び（13〜15 は 0）");
    CHECK(fk.t5RtcReads == 52, "時計を読む命令は 4 × 13 回だけ（%u）", fk.t5RtcReads);
    CHECK(mrp1c_read(&C, MRP1_SPACE_RTC, 16, 8, buf, 0) == 0 && buf[0] == fk.t5Pages[1][0] && buf[7] == fk.t5Pages[1][7], "時計：途中から読む");
    CHECK(mrp1c_read(&C, MRP1_SPACE_RTC, 60, 5, buf, 0) == MRP1_E_RANGE, "時計：64 を超えると範囲外");
    CHECK(fk.t5RamWrites == 0 && fk.t5RtcCmds == 0, "時計を読んでも、書く命令もほかの時計の命令も出さない（%u、%u）", fk.t5RamWrites, fk.t5RtcCmds);
    CHECK(mrp1c_read(&C, MRP1_SPACE_SAVE, 0, 32, buf, 0) == 0 && memcmp(buf, fk.t5Ram, 32) == 0, "そのあと内部 RAM も正しく読める");
    uint8_t b[6] = { MRP1_SPACE_SAVE, MRP1_MODE_WRITE, 32, 0, 0, 0 };
    CHECK(mrp1c_call(&C, MRP1_BEGIN, b, 6, 500) == MRP1_E_UNSUPPORTED, "セーブの書き戻しは断る");
    uint32_t w = fk.busWrites;
    mrp1c_abort(&C);
    fk_now_ms += 3100; mrp1_tick(fk_now_ms);
    CHECK(fk.busWrites == w, "やめる・放置で 3.3 V にするときも書かない");
    CHECK(fk.t5RamWrites == 0, "最後まで内部 RAM に書いていない");

    /* 答えないカート：いつまでも用意ができなくても、止まらずに失敗を返す */
    fk_make_rom(FK_TAMA5, 0xFD, 0x04, 0x00, "GB TAMAGOTCHI 3");
    fk.t5Dead = 1;
    connect_gb();
    mrp1c_gb_info(&C, &gi);
    CHECK(mrp1c_read(&C, MRP1_SPACE_SAVE, 0, 1, buf, 0) == MRP1_E_NO_CART, "答えないときはセーブ読みが失敗で返る");
    CHECK(mrp1c_read(&C, MRP1_SPACE_ROM, 0x4000, 16, buf, 0) == MRP1_E_NO_CART, "答えないときは ROM のバンク切り替えも失敗で返る");
    CHECK(mrp1c_read(&C, MRP1_SPACE_RTC, 0, 8, buf, 0) == MRP1_E_NO_CART, "答えないときは時計も失敗で返る");
}

/* HuC1（ポケモンカードGB）・HuC3（ロボットポンコッツ）：ROM とセーブを読む。
   0x0000 は A000-BFFF の行き先を選ぶので、赤外線（0x0E）と HuC3 の時計（0xB-0xD）は一度も選ばない。
   HuC3 は「読むだけ」（0x0）で開き、読み書き（0xA）も選ばない。 */
static void t_huc(void) {
    static const struct { const char *name; int kind; uint8_t type, romCode, mapper; } hc[] = {
        { "HuC1（ポケモンカードGB）",     FK_HUC1, 0xFF, 0x05, MRP1_GB_HUC1 },
        { "HuC3（ロボットポンコッツ）",   FK_HUC3, 0xFE, 0x05, MRP1_GB_HUC3 },
        { "HuC3 2 MB",                    FK_HUC3, 0xFE, 0x06, MRP1_GB_HUC3 },
    };
    for (unsigned i = 0; i < sizeof hc / sizeof hc[0]; i++) {
        fk_make_rom(hc[i].kind, hc[i].type, hc[i].romCode, 0x03, "HUC");   /* セーブ 32 KB（4 バンク） */
        connect_gb();
        Mrp1GbInfo gi;
        CHECK(mrp1c_gb_info(&C, &gi) == 0 && gi.mapper == hc[i].mapper, "%s：見分ける（%u）", hc[i].name, gi.mapper);
        uint8_t wantFlags = (uint8_t)(MRP1_GBF_BATTERY | (hc[i].kind == FK_HUC3 ? MRP1_GBF_RTC : 0));
        CHECK(gi.romSize == fk.romSize && gi.saveSize == 32768 && gi.flags == wantFlags,
              "%s：ROM %u、セーブ 32 KB、電池あり、時計は HuC3 だけ（%u、%02X）", hc[i].name, gi.romSize, gi.saveSize, gi.flags);
        int rc = mrp1c_read(&C, MRP1_SPACE_ROM, 0, gi.romSize, buf, 0);
        CHECK(rc == 0 && memcmp(buf, fk.rom, gi.romSize) == 0, "%s：ROM が 1 バイトも違わない（%d）", hc[i].name, rc);
        rc = mrp1c_read(&C, MRP1_SPACE_SAVE, 0, 32768, buf, 0);
        CHECK(rc == 0 && memcmp(buf, fk.ram, 32768) == 0, "%s：セーブ 4 バンクを正しく読む（%d）", hc[i].name, rc);
        rc = mrp1c_read(&C, MRP1_SPACE_SAVE, 0x5FF0, 32, buf, 0);
        CHECK(rc == 0 && memcmp(buf, fk.ram + 0x5FF0, 32) == 0, "%s：バンクの境目をまたいで読む", hc[i].name);
        if (hc[i].kind == FK_HUC1) CHECK(mrp1c_read(&C, MRP1_SPACE_RTC, 0, 5, buf, 0) == MRP1_E_UNSUPPORTED, "%s：時計はない", hc[i].name);
        if (hc[i].kind == FK_HUC1) {
            uint8_t b[6] = { MRP1_SPACE_SAVE, MRP1_MODE_WRITE, 0x00, 0x80, 0, 0 };
            CHECK(mrp1c_call(&C, MRP1_BEGIN, b, 6, 500) == MRP1_E_UNSUPPORTED, "%s：セーブの書き戻しはまだ断る", hc[i].name);
        }
        mrp1c_abort(&C);
        fk_now_ms += 3100; mrp1_tick(fk_now_ms);
        CHECK(fk.irSelects == 0, "%s：赤外線を一度も選ばない（%u）", hc[i].name, fk.irSelects);
        CHECK(fk.hucRtcSelects == 0 && fk.hucRwSelects == 0, "%s：時計も読み書きも選ばない（%u、%u）", hc[i].name, fk.hucRtcSelects, fk.hucRwSelects);
        CHECK(fk.ramWrites == 0 && fk.hucIgnoredWrites == 0, "%s：セーブに一度も書かない（%u、%u）", hc[i].name, fk.ramWrites, fk.hucIgnoredWrites);
        CHECK(fk.csMisuse == 0, "%s：/CS を下げずに A000-BFFF を触っていない", hc[i].name);
    }
}

/* HuC3 のセーブの書き戻し：0x0000 ← 0xA（読み書き）のときだけ書き、時計・赤外線は選ばない。終わったら 0x0 に戻す */
static void t_huc3_save_write(void) {
    fk_make_rom(FK_HUC3, 0xFE, 0x05, 0x03, "ROBOPON");
    connect_gb();
    static uint8_t data[32768];
    for (int i = 0; i < 32768; i++) data[i] = (uint8_t)(i * 13 + (i >> 9) + 5);
    uint32_t bad = 99;
    uint8_t nib[256]; memcpy(nib, fk.h3Nib, 256);
    int rc = mrp1c_write_save(&C, data, 32768, &bad, 0);
    CHECK(rc == 0 && bad == 0 && memcmp(fk.ram, data, 32768) == 0, "HuC3：セーブ 32 KB を書き戻す（%d、%u）", rc, bad);
    CHECK(fk.hucRwSelects > 0 && fk.irSelects == 0 && fk.hucRtcSelects == 0, "HuC3：読み書きだけを選ぶ（時計・赤外線は選ばない）");
    CHECK(fk.h3TimeWrites == 0 && memcmp(nib, fk.h3Nib, 256) == 0, "HuC3：時計には触らない");
    CHECK(fk.hucMode == 0x00, "HuC3：終わったら「読むだけ」に戻す（%X）", fk.hucMode);
    CHECK(fk.csMisuse == 0, "HuC3：/CS を下げずに A000-BFFF を触っていない");
    rc = mrp1c_read(&C, MRP1_SPACE_SAVE, 0, 32768, buf, 0);
    CHECK(rc == 0 && memcmp(buf, data, 32768) == 0, "HuC3：読み戻すと同じ");
    rc = mrp1c_read(&C, MRP1_SPACE_RTC, 0, 256, buf, 0);
    CHECK(rc == 0, "HuC3：書き戻したあとも時計が読める（%d）", rc);
    /* 大きさが違うのは断る */
    uint8_t b[6] = { MRP1_SPACE_SAVE, MRP1_MODE_WRITE, 0x00, 0x40, 0, 0 };
    CHECK(mrp1c_call(&C, MRP1_BEGIN, b, 6, 500) == MRP1_E_RANGE, "HuC3：大きさが違えば断る");
    mrp1c_abort(&C);
}

/* HuC3 の時計：命令 0x60 で時刻を $00〜$05 に写し、場所 0 から 256 ニブルを読む。時計を変える命令は送らない */
static void t_huc3_rtc(void) {
    fk_make_rom(FK_HUC3, 0xFE, 0x05, 0x03, "ROBOPON");
    for (int i = 0; i < 256; i++) fk.h3Nib[i] = (uint8_t)((i * 7 + 3) & 0x0F);
    fk.h3Min = 0x2A5; fk.h3Day = 0x123;       /* 11:17・291 日目 */
    connect_gb();
    Mrp1GbInfo gi;
    CHECK(mrp1c_gb_info(&C, &gi) == 0 && (gi.flags & MRP1_GBF_RTC), "HuC3 の時計：時計ありと知らせる（%02X）", gi.flags);
    int rc = mrp1c_read(&C, MRP1_SPACE_RTC, 0, 256, buf, 0);
    int same = 1;
    for (int i = 6; i < 256; i++) if (buf[i] != fk.h3Nib[i]) same = 0;
    CHECK(rc == 0 && same, "HuC3 の時計：256 ニブルを読む（%d）", rc);
    CHECK(buf[0] == 5 && buf[1] == 0xA && buf[2] == 2 && buf[3] == 3 && buf[4] == 2 && buf[5] == 1,
          "HuC3 の時計：$00〜$05 は今の時刻（%X %X %X %X %X %X）", buf[0], buf[1], buf[2], buf[3], buf[4], buf[5]);
    fk.h3Min = 0x2A6;
    rc = mrp1c_read(&C, MRP1_SPACE_RTC, 0, 3, buf, 0);
    CHECK(rc == 0 && buf[0] == 6 && buf[1] == 0xA && buf[2] == 2, "HuC3 の時計：もう一度読むと、進んだ時刻");
    rc = mrp1c_read(&C, MRP1_SPACE_RTC, 0xF0, 16, buf, 0);
    CHECK(rc == 0 && memcmp(buf, fk.h3Nib + 0xF0, 16) == 0, "HuC3 の時計：途中の場所から読む");
    CHECK(mrp1c_read(&C, MRP1_SPACE_RTC, 0xF0, 17, buf, 0) == MRP1_E_RANGE, "HuC3 の時計：256 を超えると範囲外");
    CHECK(fk.h3TimeWrites == 0, "HuC3 の時計：時計を変える命令を一度も送らない（%u）", fk.h3TimeWrites);
    CHECK(fk.hucMode == 0x00, "HuC3 の時計：終わったら「RAM を読むだけ」に戻す（%X）", fk.hucMode);
    CHECK(fk.irSelects == 0 && fk.hucRwSelects == 0 && fk.ramWrites == 0, "HuC3 の時計：赤外線・RAM の読み書きは選ばない");
    rc = mrp1c_read(&C, MRP1_SPACE_SAVE, 0, 32768, buf, 0);
    CHECK(rc == 0 && memcmp(buf, fk.ram, 32768) == 0, "HuC3 の時計：そのあとセーブも正しく読める");
    CHECK(fk.csMisuse == 0, "HuC3 の時計：/CS を下げずに A000-BFFF を触っていない");
    fk.h3Busy = 15000;   /* とても忙しい（実機で 10 ms 以上かかった）ときも、待って読める */
    rc = mrp1c_read(&C, MRP1_SPACE_RTC, 0, 3, buf, 0);
    CHECK(rc == 0 && buf[0] == 6, "HuC3 の時計：忙しくても待って読む（%d）", rc);
    fk.h3Dead = 1;
    CHECK(mrp1c_read(&C, MRP1_SPACE_RTC, 0, 6, buf, 0) == MRP1_E_NO_CART, "HuC3 の時計：答えない時計では止まらずに失敗で返る");
    CHECK(fk.hucMode == 0x00, "HuC3 の時計：失敗しても「RAM を読むだけ」に戻す");
}

/* MMM01（桃太郎コレクション2）：/RES のあとメニューが見える。読むたびに /RES してから切り替える */
static void t_mmm01(void) {
    static const struct { const char *name; uint8_t type, romCode, ramCode; uint32_t save; } mc[] = {
        { "MMM01 1 MB＋32 KB（桃太郎コレクション2 の形）", 0x0D, 0x05, 0x03, 32768 },
        { "MMM01 2 MB、セーブなし",                        0x0B, 0x06, 0x00, 0 },
        { "MMM01 512 KB＋8 KB",                            0x0D, 0x04, 0x02, 8192 },
    };
    for (unsigned i = 0; i < sizeof mc / sizeof mc[0]; i++) {
        fk_make_rom(FK_MMM01, mc[i].type, mc[i].romCode, mc[i].ramCode, "MENU");   /* 挿したときは 1 本目のゲーム */
        connect_gb();
        Mrp1GbInfo gi;
        CHECK(mrp1c_gb_info(&C, &gi) == 0 && gi.mapper == MRP1_GB_MMM01, "%s：見分ける（%u）", mc[i].name, gi.mapper);
        CHECK(memcmp(gi.header, fk.rom + fk.romSize - 0x8000 + 0x100, 80) == 0, "%s：メニューのヘッダーを返す", mc[i].name);
        CHECK(gi.romSize == fk.romSize && gi.saveSize == mc[i].save, "%s：ROM %u、セーブ %u", mc[i].name, gi.romSize, gi.saveSize);
        int rc = mrp1c_read(&C, MRP1_SPACE_ROM, 0, gi.romSize, buf, 0);
        CHECK(rc == 0 && memcmp(buf, fk.rom, gi.romSize) == 0, "%s：ROM 全部が 1 バイトも違わない（%d）", mc[i].name, rc);
        if (mc[i].save) {
            rc = mrp1c_read(&C, MRP1_SPACE_SAVE, 0, mc[i].save, buf, 0);
            CHECK(rc == 0 && memcmp(buf, fk.ram, mc[i].save) == 0, "%s：セーブを全部読む（%d）", mc[i].name, rc);
            rc = mrp1c_read(&C, MRP1_SPACE_ROM, 0x8000, 0x8000, buf, 0);
            CHECK(rc == 0 && memcmp(buf, fk.rom + 0x8000, 0x8000) == 0, "%s：セーブのあとでも ROM を読める", mc[i].name);
        } else {
            CHECK(mrp1c_read(&C, MRP1_SPACE_SAVE, 0, 16, buf, 0) == MRP1_E_UNSUPPORTED, "%s：セーブなし", mc[i].name);
        }
        CHECK(mrp1c_gb_info(&C, &gi) == 0 && gi.mapper == MRP1_GB_MMM01, "%s：切り替えたあとの CART_INFO も MMM01", mc[i].name);
        uint8_t b[6] = { MRP1_SPACE_SAVE, MRP1_MODE_WRITE, 0, 0, 0, 0 };
        CHECK(mrp1c_call(&C, MRP1_BEGIN, b, 6, 500) == MRP1_E_UNSUPPORTED, "%s：セーブの書き戻しはまだ断る", mc[i].name);
        CHECK(fk.mmLockedWrites == 0, "%s：切り替えたあと、書けない線に書こうとしない（%u）", mc[i].name, fk.mmLockedWrites);
        CHECK(fk.ramWrites == 0, "%s：セーブに一度も書かない", mc[i].name);
        mrp1c_abort(&C);
    }
    /* マルチプレクスが効かないカート：メニューと比べて気づき、まちがった ROM を返さない */
    fk_make_rom(FK_MMM01, 0x0D, 0x05, 0x03, "MENU");
    fk.mmNoMux = 1;
    connect_gb();
    Mrp1GbInfo gi;
    mrp1c_gb_info(&C, &gi);
    CHECK(mrp1c_read(&C, MRP1_SPACE_ROM, 0, 0x4000, buf, 0) == MRP1_E_VERIFY, "思った通りに切り替わらないときは失敗を返す");
}

/* /RES は、MBC1 に見えるカートとヘッダーが読めないときだけ。時計つきのカートには入れない */
static void t_reset(void) {
    Mrp1GbInfo gi;
    fk_make_rom(FK_MBC3, 0x10, 0x06, 0x03, "CLOCK");
    connect_gb();
    CHECK(mrp1c_gb_info(&C, &gi) == 0 && mrp1c_read(&C, MRP1_SPACE_RTC, 0, 5, buf, 0) == 0, "時計つきのカートを読む");
    mrp1c_read(&C, MRP1_SPACE_SAVE, 0, 32768, buf, 0);
    CHECK(fk.resets == 0, "時計つきのカートには /RES を入れない（%u）", fk.resets);
    fk_make_rom(FK_MBC1, 0x03, 0x04, 0x03, "MBC1");
    fk.mode = 1; fk.bank2 = 1;        /* 挿したときのレジスタがでたらめ */
    connect_gb();
    CHECK(mrp1c_gb_info(&C, &gi) == 0 && fk.resets == 1 && fk_power_violations == 0, "MBC1 に見えるカートには 5 V で /RES を 1 回入れる");
    CHECK(memcmp(gi.header, fk.rom + 0x100, 80) == 0, "/RES のあと、本当のヘッダーを読む");
}

int main(void) {
    printf("MusashiRipper ファームウェアのテスト\n");
    t_hello();
    t_order();
    t_carts();
    t_mbc1_banks();
    t_rtc();
    t_verify();
    t_session_order();
    t_protocol();
    t_unsupported();
    t_header_diag();
    t_gbmem();
    t_gbmem_w1();
    t_gbmem_w2();
    t_tama5();
    t_huc();
    t_huc3_save_write();
    t_huc3_rtc();
    t_mmm01();
    t_power();
    t_reset();
    CHECK(fk_power_violations == 0, "全部のテストで、5 V でないのにカートに触ったことはない（%d 回）", fk_power_violations);
    printf("%d 項目 OK、%d 項目 NG\n", npass, nfail);
    return nfail ? 1 : 0;
}

/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 KuroiLoliko (MusashiGBProject)
 * MusashiRipper: MusashiGB の吸い出し機ファームウェア */
/* fake_cart.c — 偽のカート。動きは Pan Docs の各 MBC と 93LC56 の説明から、ファームウェアとは別に書いた。 */
#include "fake_cart.h"
#include "../firmware/src/hal.h"
#include "../firmware/src/mrp1_defs.h"
#include <stdlib.h>
#include <string.h>

FakeCart fk;
uint32_t fk_now_ms;
uint8_t fk_uart[1 << 22]; uint32_t fk_uart_len;
int fk_drop_replies;
uint64_t fk_us = 1000;
int fk_vcc5, fk_power_ons, fk_power_offs, fk_power_violations;

void fk_reset(void) {
    uint8_t *rom = fk.rom;
    memset(&fk, 0, sizeof fk);
    fk.rom = rom;
    fk.stuckBit = -1;
    fk.bank1 = 1;
    fk.eeDo = 1;
    for (int i = 0; i < 128; i++) fk.ee[i] = 0xFFFF;
}

void fk_fix_header(uint8_t *h) {
    uint8_t x = 0;
    for (int i = 0x34; i <= 0x4C; i++) x = (uint8_t)(x - h[i] - 1);
    h[0x4D] = x;
}

static uint32_t mix(uint32_t a) { a ^= a >> 16; a *= 0x7FEB352Du; a ^= a >> 15; a *= 0x846CA68Bu; a ^= a >> 16; return a; }

void fk_make_rom(int kind, uint8_t type, uint8_t romCode, uint8_t ramCode, const char *title) {
    uint32_t size = 32768u << romCode;
    free(fk.rom);
    fk_reset();
    fk.rom = malloc(size); fk.romSize = size; fk.kind = kind; fk.present = 1;
    fk.rumble = type >= 0x1C && type <= 0x1E;
    for (uint32_t i = 0; i < size; i++) fk.rom[i] = (uint8_t)mix(i * 2654435761u + type);
    uint8_t *h = fk.rom + 0x100;
    for (int i = 0; i < 0x30; i++) h[4 + i] = (uint8_t)(0x30 + i * 7);   /* ロゴの場所（中身はテスト用の並び） */
    memset(h + 0x34, 0, 16);
    for (int i = 0; title[i] && i < 15; i++) h[0x34 + i] = (uint8_t)title[i];
    h[0x47] = type; h[0x48] = romCode; h[0x49] = ramCode;
    fk_fix_header(h);
    if (kind == FK_MMM01) {            /* 本当のヘッダーは最後の 32 KB（メニュー）に。先頭は 1 本目のゲーム（MBC1） */
        uint8_t *hm = fk.rom + size - 0x8000 + 0x100;
        memcpy(hm, h, 0x50);
        memset(h + 0x34, 0, 16); memcpy(h + 0x34, "FIRSTGAME", 9);
        h[0x47] = 0x01; h[0x48] = 0x04; h[0x49] = 0;
        fk_fix_header(h);
        /* 挿したばかりで /RES が入っていない：1 本目のゲームに切り替わったままのことがある（2026-12-11 の実機） */
        fk.mmMapped = 1; fk.mmMask = 0x10;
    }
    if (kind == FK_GBMEM) {            /* 1 MB のフラッシュ。先頭 128 KB がメニュー（MBC5・128 KB）。セーブ 128 KB */
        h[0x48] = 0x02; fk_fix_header(h);
    }
    if (kind == FK_MBC1M) {            /* 2 本目のゲームの頭（バンク 0x10）にもヘッダー */
        uint8_t *h2 = fk.rom + 0x10 * 0x4000 + 0x100;
        memcpy(h2 + 4, h + 4, 0x30);
        memset(h2 + 0x34, 0, 16); memcpy(h2 + 0x34, "SECOND", 6);
        h2[0x47] = 0x01; h2[0x48] = 0x03; h2[0x49] = 0;
        fk_fix_header(h2);
    }
    static const uint32_t ramSizes[] = { 0, 2048, 8192, 32768, 131072, 65536 };
    fk.ramSize = ramCode < 6 ? ramSizes[ramCode] : 0;
    if (kind == FK_MBC2) fk.ramSize = 512;
    if (kind == FK_TAMA5) { fk.ramSize = 0; for (int k = 0; k < 32; k++) fk.t5Ram[k] = (uint8_t)mix((uint32_t)k + 991); }
    if (kind == FK_MBC7) fk.ramSize = 0;
    if (kind == FK_GBMEM) {
        fk.ramSize = 131072; fk.gbMaker = 0xC2; fk.gbDevice = 0x89; fk.gbProt = 0x0003;
        for (int k = 0; k < 256; k++) fk.gbMap[k] = (uint8_t)mix((uint32_t)k + 4242);
        fk.gbMap[0] = 0xA8; fk.gbMap[1] = 0; fk.gbMap[2] = 0; fk.gbMap[0x7F] = 0;
    }
    if (kind == FK_HUC1 || kind == FK_HUC3) fk.hucMode = 0x0E;   /* 電源を入れたときの状態は当てにしない */
    if (kind == FK_NONE && fk.ramSize) fk.ramAlways = 1;
    for (uint32_t i = 0; i < fk.ramSize; i++) fk.ram[i] = (uint8_t)mix(i + 77);
    if (kind == FK_MBC2) for (uint32_t i = 0; i < 512; i++) fk.ram[i] &= 0x0F;
    for (int i = 0; i < 128; i++) fk.ee[i] = (uint16_t)mix((uint32_t)i + 999);
}

static uint32_t banks(void) { return fk.romSize / 0x4000; }

static uint32_t rom_bank_hi(void) {   /* 4000-7FFF のバンク */
    uint32_t b1 = fk.bank1;
    switch (fk.kind) {
    case FK_MBC1:  if ((b1 & 0x1F) == 0) b1 = 1; return (fk.bank2 << 5) | (b1 & 0x1F);
    case FK_MBC1M: if ((b1 & 0x1F) == 0) b1 = 1; return (fk.bank2 << 4) | (b1 & 0x0F);
    case FK_MBC5:  return (fk.romHi << 8) | (fk.bank1 & 0xFF);
    case FK_GBMEM: if (!fk.gbAll) return b1 & 7 ? (b1 & 7) : 1; return (b1 & 0x3F) ? (b1 & 0x3F) : 1;   /* メニューは 128 KB だけ */
    case FK_NONE:  return 1;
    default:       return b1 == 0 ? 1 : b1;   /* MBC2・MBC3・MBC30・MBC7 */
    }
}
static uint32_t rom_bank_lo(void) {   /* 0000-3FFF のバンク */
    if (fk.kind == FK_MBC1 && fk.mode) return fk.bank2 << 5;
    if (fk.kind == FK_MBC1M && fk.mode) return fk.bank2 << 4;
    return 0;
}

/* ---- hal.h ---- */

void hal_gb_idle(void) {}

void hal_gb_reset(void) {   /* MBC のレジスタを電源を入れたときの状態に。RAM・時計・EEPROM は残る */
    if (!fk_vcc5) fk_power_violations++;
    fk.resets++;
    fk.ramEn = 0; fk.ram2 = 0; fk.mode = 0;
    fk.bank1 = 1; fk.bank2 = 0; fk.romHi = 0; fk.ramBank = 0;
    fk.mmMapped = fk.mmMux = fk.mmModeLock = 0;
    fk.mmRomLow = fk.mmRomMid = fk.mmRomHigh = fk.mmRamLow = fk.mmRamHigh = fk.mmMask = fk.mmRamMask = 0;
}

/* MMM01 のバンク（Pan Docs の図のとおり） */
static uint32_t mm_lock(void) { return (uint32_t)(fk.mmMask & 0x1E); }   /* bit0 はいつも書ける */
static uint32_t mm_rom_bank(int hiHalf) {
    uint32_t nb = banks();
    if (!fk.mmMapped) return nb - 2 + (hiHalf ? 1u : 0u);   /* 上の線は全部 1：最後の 32 KB */
    uint32_t mid = fk.mmMux ? fk.mmRamLow : fk.mmRomMid;
    uint32_t low = fk.mmRomLow & 0x1F;
    if (hiHalf) { if ((low & ~mm_lock() & 0x1F) == 0) low |= 1; }
    else low &= mm_lock();
    if (!hiHalf && !fk.mode) mid = fk.mmMux ? 0 : fk.mmRomMid;
    return ((uint32_t)fk.mmRomHigh << 7 | mid << 5 | low) % nb;
}

void hal_gb_clock(uint16_t n) {
    if (!fk_vcc5) fk_power_violations++;
    fk.clkPulses += n;
    fk_us += n;                               /* 約 1 MHz */
    if (fk.latchPending && n >= 4) { memcpy(fk.rtcLatched, fk.rtcLive, 5); fk.latches++; fk.latchPending = 0; }
}

void hal_gb_power(int on) {
    if (on && !fk_vcc5) fk_power_ons++;
    if (!on && fk_vcc5) fk_power_offs++;
    fk_vcc5 = on ? 1 : 0;
}

uint8_t hal_gb_read(uint16_t a) {
    if (!fk_vcc5) fk_power_violations++;
    if (!fk.present) return 0xFF;
    if (a >= 0x8000) { fk.csMisuse++; return 0xFF; }
    if (fk.kind == FK_MMM01) return fk.rom[mm_rom_bank(a >= 0x4000) * 0x4000 + (a & 0x3FFF)];
    if (fk.kind == FK_GBMEM && fk.gbPending && --fk.gbPending == 0)   /* 遅いチップ：やっと中身が入る */
        for (int i = 0; i < 128; i++) fk.rom[fk.gbPendingBase + i] &= fk.gbPendingBuf[i];
    if (fk.kind == FK_GBMEM && fk.gbFlashMode == 1) {   /* ID を読む：下 2 ビットで メーカー・品番・保護 */
        uint32_t fa = a < 0x4000 ? a : ((fk.bank1 & 0x3F) * 0x4000u + (a - 0x4000u));
        switch (fa & 3) { case 0: return fk.gbMaker; case 1: return fk.gbDevice; case 2: return (fk.gbProt >> (fa >> 16)) & 1; default: return 0; }
    }
    if (fk.kind == FK_GBMEM && fk.gbFlashMode == 2) return fk.gbMap[a & 0xFF];
    if (fk.kind == FK_GBMEM && fk.gbFlashMode == 4) {   /* 仮説の答え方：状態（途中は 00、終わると 80） */
        if (fk.gbBusy) { fk.gbBusy--; return 0x00; }
        return 0x80;
    }
    if (fk.kind == FK_GBMEM && fk.gbFlashMode == 5) {   /* 標準品の答え方：途中はビット 7 が反対、終わると値そのもの */
        if (fk.gbBusy) { fk.gbBusy--; return (uint8_t)((fk.gbBusyVal ^ 0x80) & 0x80); }
        fk.gbFlashMode = 0;
    }
    if (fk.kind == FK_GBMEM && fk.gbFlashMode == 3) return 0x00;   /* バッファの途中 */
    if (fk.kind == FK_GBMEM && fk.gbMmcOn && !fk.gbNoSig && a >= 0x0120 && a <= 0x013F) {
        static const uint8_t fixed[8] = { 0x21, 0, 0, 0, 0, 0x87, 0x78, 0x5A };
        return a < 0x0128 ? fixed[a - 0x0120] : (a == 0x013F ? 0xA5 : 0x00);
    }
    if (fk.kind == FK_TAMA5) {   /* バンク = (レジスタ 1 の bit0 << 4) | レジスタ 0 */
        uint32_t b = a < 0x4000 ? 0 : (uint32_t)(((fk.t5Regs[1] & 1) << 4) | (fk.t5Regs[0] & 0x0F));
        return fk.rom[(b % banks()) * 0x4000 + (a & 0x3FFF)];
    }
    uint32_t b = a < 0x4000 ? rom_bank_lo() : rom_bank_hi();
    b %= banks();
    return fk.rom[b * 0x4000 + (a & 0x3FFF)];
}

static void mbc7_ee_clock(void);

void hal_gb_write(uint16_t a, uint8_t v) {
    if (!fk_vcc5) fk_power_violations++;
    fk.busWrites++;
    if (a < 0x8000) fk.romAreaWrites++;
    if (!fk.present) return;
    if (a >= 0x8000) { fk.csMisuse++; return; }
    switch (fk.kind) {
    case FK_NONE: return;
    case FK_MBC1: case FK_MBC1M:
        if (a < 0x2000) fk.ramEn = (v & 0x0F) == 0x0A;
        else if (a < 0x4000) fk.bank1 = v & 0x1F;
        else if (a < 0x6000) fk.bank2 = v & 3;
        else fk.mode = v & 1;
        return;
    case FK_MBC2:
        if (a < 0x4000) {
            if (a & 0x100) fk.bank1 = v & 0x0F;
            else fk.ramEn = (v & 0x0F) == 0x0A;
        }
        return;
    case FK_MBC3: case FK_MBC30:
        if (a < 0x2000) { fk.ramEn = (v & 0x0F) == 0x0A; fk.rtcLastUs = fk_us; }
        else if (a < 0x4000) fk.bank1 = v & (fk.kind == FK_MBC30 ? 0xFF : 0x7F);
        else if (a < 0x6000) { fk.ramBank = v; if (v >= 0x08) fk.rtcLastUs = fk_us; }
        else {
            if (fk_us - fk.rtcLastUs < 4) { fk.rtcMissed++; fk.rtcLastUs = fk_us; return; }   /* 速すぎて届かない */
            fk.rtcLastUs = fk_us;
            if (fk.latchPrev == 0 && v == 1) fk.latchPending = 1;   /* CLK が来るまで写し取らない */
            fk.latchPrev = v;
        }
        return;
    case FK_GBMEM:
        if (a >= 0x0120 && a <= 0x013F) {
            fk.gbRegs[a - 0x0120] = v;
            if (a == 0x013F && v == 0xA5) {
                uint8_t c = fk.gbRegs[0];
                if (c == 0x09 && fk.gbRegs[1] == 0xAA && fk.gbRegs[2] == 0x55) fk.gbMmcOn = 1;
                else if (!fk.gbMmcOn) { /* 窓が閉じているときは何も起きない */ }
                else if (c == 0x04) { fk.gbAll = 1; fk.gbEnters++; fk.bank1 = 1; fk.ramBank = 0; fk.ramEn = 0; }
                else if (c == 0x05) { fk.gbAll = 0; fk.bank1 = 1; }
                else if (c == 0x08) fk.gbMmcOn = 0;
                else if (c == 0x10) fk.gbMbcOff = 1;
                else if (c == 0x11) fk.gbMbcOff = 0;
                else fk.gbBadCmds++;
            }
        }
        if (fk.gbMbcOff) {                 /* MBC が切れているあいだ：書き込みはフラッシュの命令 */
            if (a >= 0x0120 && a <= 0x013F) {   /* 窓への書き込み：書くバッファの途中なら、バッファにも入る（悪いほうに考える） */
                if (fk.gbFlashMode == 3) { fk.gbBuf[a & 0x7F] = v; fk.gbBufCnt[a & 0x7F]++; if ((a & 0x7F) == 0x7F) fk.gbBuf7F++; }
                return;
            }
            uint32_t fa = a < 0x4000 ? a : ((fk.bank1 & 0x3F) * 0x4000u + (a - 0x4000u));
            if (v == 0xF0 && fk.gbFlashMode != 3 && fk.gbFlashMode != 6) { fk.gbFlashStep = 0; fk.gbFlashMode = 0; fk.gbHidden77 = 0; fk.gbPre60 = 0; return; }
            if (fk.gbFlashMode == 6) {     /* 地図のバッファ（0000〜007F）。同じ位置への 2 回目で書き始める（W1 と同じ仮説）。F0 では書かない */
                if (fa >= (fk.gbMapBuf256 ? 0x100u : 0x80u)) { fk.gbFlashBad++; return; }
                if (fa >= 0x80) {          /* 256 バイトのチップの後半 */
                    if (fk.gbBufCnt2[fa - 0x80] >= 1 && fa == 0xFF) {
                        if (v == 0xF0) { fk.gbF0Abort++; fk.gbFlashMode = 0; return; }
                        if (fk.gbMapOnly) fk.gbMap[fk.gbMapOnly - 1] &= fk.gbBuf[fk.gbMapOnly - 1];
                        else if (!fk.gbMapFail) for (int i = 0; i < 128; i++) { fk.gbMap[i] &= fk.gbBuf[i]; fk.gbMap[128 + i] &= fk.gbBuf2[i]; }
                        fk.gbMapWrites++;
                        fk.gbFlashMode = 4; fk.gbBusy = 5; fk.gbBusyAddr = fa; fk.gbBusyVal = v;
                        return;
                    }
                    fk.gbBuf2[fa - 0x80] = v; fk.gbBufCnt2[fa - 0x80]++;
                    return;
                }
                if (fk.gbBufCnt[fa] >= 1 && fk.gbMapBuf256) {   /* 256 バイトのチップ：前半への 2 回目では書き始めない */
                    if (v == 0xF0) { fk.gbF0Abort++; fk.gbFlashMode = 0; return; }
                    fk.gbBuf[fa] = v; return;
                }
                if (fk.gbBufCnt[fa] >= 1) {
                    if (v == 0xF0) { fk.gbF0Abort++; fk.gbFlashMode = 0; return; }
                    if (fk.gbMapOnly) fk.gbMap[fk.gbMapOnly - 1] &= fk.gbBuf[fk.gbMapOnly - 1];
                    else if (!fk.gbMapFail) for (int i = 0; i < 128; i++) fk.gbMap[i] &= fk.gbBuf[i];
                    fk.gbMapWrites++;
                    fk.gbFlashMode = 4; fk.gbBusy = 5; fk.gbBusyAddr = fa; fk.gbBusyVal = v;
                    return;
                }
                fk.gbBuf[fa] = v; fk.gbBufCnt[fa]++;
                return;
            }
            if (fk.gbFlashMode == 3) {     /* 書くバッファに入れる。最後の位置（7F）への 2 回目で書き始める */
                uint32_t base = fa & ~0x7Fu;
                int rep = fk.gbTrigAny ? fk.gbBufCnt[fa & 0x7F] >= 1 : ((fa & 0x7F) == 0x7F && fk.gbBuf7F >= 1);
                if (rep && base == fk.gbBufBase && v == 0xF0) {   /* この値では合図にならない */
                    fk.gbF0Abort++; fk.gbFlashMode = 0; fk.gbFlashStep = 0; return;
                }
                if (rep && base == fk.gbBufBase) {
                    fk.gbTriggers++;
                    if (base < 0x60000) fk.gbProgLow++;
                    if ((fk.gbProt >> (base >> 16)) & 1) fk.gbProtHit++;
                    else if (!fk.gbProgFail && !(fk.gbFailFrom && fk.gbTriggers > fk.gbFailFrom)) {
                        for (int i = 0; i < 128; i++) if (fk.rom[base + i] != 0xFF) fk.gbProgOverwrite++;
                        if (fk.gbLateReads) { fk.gbPending = fk.gbLateReads; fk.gbPendingBase = base; memcpy(fk.gbPendingBuf, fk.gbBuf, 128); }
                        else for (int i = 0; i < 128; i++) fk.rom[base + i] &= fk.gbBuf[i];
                        fk.gbProgPages++;
                    }
                    fk.gbFlashMode = 4;    /* 終わった：読むとビット 7 が 1 */
                    fk.gbBusy = 5; fk.gbBusyAddr = fa; fk.gbBusyVal = v;   /* 5 回読むまでは書いている途中 */
                    if (fk.gbDataPoll) fk.gbFlashMode = 5;
                    return;
                }
                if (base != fk.gbBufBase) memset(fk.gbBufCnt, 0, 128);
                fk.gbBuf[fa & 0x7F] = v; fk.gbBufBase = base; fk.gbBufCnt[fa & 0x7F]++;
                if ((fa & 0x7F) == 0x7F) fk.gbBuf7F++;
                return;
            }
            if (fk.gbFlashMode == 4) { if (v == 0xF0 && fk.gbBusy == 0) { fk.gbFlashMode = 0; fk.gbFlashStep = 0; } return; }
            if (fk.gbFlashMode == 5) { if (fk.gbBusy == 0) { fk.gbFlashMode = 0; fk.gbFlashStep = 0; } return; }   /* 途中の書き込みは無視 */
            if (fk.gbIdA14Only && fa > 0x7FFF) { fk.gbFlashStep = 0; return; }   /* 上のビットも見るチップ：命令にならない */
            if (fk.gbFlashStep == 0 && (fa & 0x7FFF) == 0x5555 && v == 0xAA) { fk.gbFlashStep = 1; return; }
            if (fk.gbFlashStep == 1 && (fa & 0x7FFF) == 0x2AAA && v == 0x55) { fk.gbFlashStep = 2; return; }
            if (fk.gbFlashStep == 2 && (fa & 0x7FFF) == 0x5555) {
                fk.gbFlashStep = 0;
                if (fk.gbPre60) {          /* AA 55 60 のあとの 2 つ目 */
                    fk.gbPre60 = 0;
                    if (v == 0xE0) { fk.gbFlashMode = 6; memset(fk.gbBuf, 0xFF, 128); memset(fk.gbBufCnt, 0, 128); memset(fk.gbBuf2, 0xFF, 128); memset(fk.gbBufCnt2, 0, 128); return; }
                    if (v == 0x04) { fk.gbMapErase++; memset(fk.gbMap, 0xFF, 256); return; }
                    if (v == 0x40) { fk.gbUnprot++; fk.gbProt &= ~0x0003u; return; }
                    fk.gbFlashBad++; return;
                }
                if (v == 0x60) { fk.gb60++; fk.gbPre60 = 1; return; }
                if (v == 0x90) { fk.gbFlashMode = 1; return; }
                if (v == 0xA0) { fk.gbFlashMode = 3; memset(fk.gbBuf, 0xFF, 128); memset(fk.gbBufCnt, 0, 128); fk.gbBufBase = 0xFFFFFFFFu; fk.gbBuf7F = 0; return; }
                if (v == 0x77) { fk.gb77++; if (++fk.gbHidden77 == 2) fk.gbFlashMode = 2; return; }
                fk.gbFlashBad++; return;      /* 90・77 以外（書く・消す・保護を変える…）はすべて数える */
            }
            fk.gbFlashStep = 0;            /* 順番が違えば読む状態に戻る */
            return;
        }
        if (a < 0x2000) fk.ramEn = v == 0x0A;   /* 隠し窓に書くと RAM も閉じる（資料のとおり） */
        else if (a < 0x3000) fk.bank1 = v;
        else if (a >= 0x4000 && a < 0x6000) fk.ramBank = v & 0x0F;
        return;
    case FK_MBC5:
        if (a < 0x2000) fk.ramEn = v == 0x0A;
        else if (a < 0x3000) fk.bank1 = v;
        else if (a < 0x4000) fk.romHi = v & 1;
        else if (a < 0x6000) { fk.ramBank = v & 0x0F; if (fk.rumble && (v & 0x08)) fk.motorOn++; }
        return;
    case FK_MMM01:
        if (a < 0x2000) {
            fk.ramEn = (v & 0x0F) == 0x0A;
            if (!fk.mmMapped) { fk.mmRamMask = (v >> 4) & 3; if (v & 0x40) fk.mmMapped = 1; }
            else if (v & 0x70) fk.mmLockedWrites++;
        } else if (a < 0x4000) {
            uint8_t lk = (uint8_t)mm_lock();
            fk.mmRomLow = (uint8_t)((fk.mmRomLow & lk) | (v & 0x1F & ~lk));
            if (!fk.mmMapped) fk.mmRomMid = (v >> 5) & 3; else if (v & 0x60) fk.mmLockedWrites++;
        } else if (a < 0x6000) {
            fk.mmRamLow = v & 3;
            if (!fk.mmMapped) { fk.mmRamHigh = (v >> 2) & 3; fk.mmRomHigh = (v >> 4) & 3; fk.mmModeLock = (v >> 6) & 1; }
            else if (v & 0x7C) fk.mmLockedWrites++;
        } else {
            if (!(fk.mmMapped && fk.mmModeLock)) fk.mode = v & 1;
            if (!fk.mmMapped) { fk.mmMask = (v >> 1) & 0x1F; fk.mmMux = fk.mmNoMux ? 0 : (v >> 6) & 1; }
            else if (v & 0x7E) fk.mmLockedWrites++;
        }
        return;
    case FK_HUC1: case FK_HUC3:
        if (a < 0x2000) {
            fk.hucMode = v & 0x0F;
            if (fk.hucMode == 0x0E) fk.irSelects++;
            if (fk.kind == FK_HUC3 && fk.hucMode >= 0x0B && fk.hucMode <= 0x0D) fk.hucRtcSelects++;
            if (fk.kind == FK_HUC3 && fk.hucMode == 0x0A) fk.hucRwSelects++;
        }
        else if (a < 0x4000) fk.bank1 = v & (fk.kind == FK_HUC1 ? 0x3F : 0x7F);
        else if (a < 0x6000) fk.ramBank = v & 3;
        return;
    case FK_MBC7:
        if (a < 0x2000) fk.ramEn = v == 0x0A;
        else if (a < 0x4000) fk.bank1 = v & 0x7F;
        else if (a < 0x6000) fk.ram2 = v == 0x40;
        return;
    }
}

static uint8_t *ram_ptr(uint16_t a) {
    if (!fk.ramSize) return 0;
    uint32_t off;
    if (fk.kind == FK_MBC2) off = a & 0x1FF;
    else {
        uint32_t bank = 0;
        if (fk.kind == FK_MBC1 || fk.kind == FK_MBC1M) bank = fk.mode ? fk.bank2 : 0;
        else if (fk.kind == FK_HUC1 || fk.kind == FK_HUC3) bank = fk.ramBank;
        else if (fk.kind == FK_MMM01) bank = (uint32_t)fk.mmRamHigh << 2 | (fk.mmMux ? fk.mmRomMid : fk.mmRamLow);
        else if (fk.kind == FK_GBMEM) bank = fk.ramBank & 0x0F;
        else if (fk.kind == FK_MBC3 || fk.kind == FK_MBC30 || fk.kind == FK_MBC5) bank = fk.ramBank & ((fk.kind == FK_MBC5 && !fk.rumble) ? 0x0F : 0x07);
        off = bank * 0x2000 + (a & 0x1FFF);
    }
    return fk.ram + (off % fk.ramSize);
}

uint8_t hal_gb_read_ram(uint16_t a) {
    if (!fk_vcc5) fk_power_violations++;
    if (!fk.present) return 0xFF;
    if (a < 0xA000 || a >= 0xC000) return 0xFF;
    if (fk.kind == FK_TAMA5) {
        uint8_t r = fk.t5Reg, n;
        if (r == 0x0A) { n = (fk.t5Dead || fk.t5Busy) ? 0x00 : 0x01; if (fk.t5Busy) fk.t5Busy--; }
        else if (r == 0x0C) n = fk.t5Busy ? 0x0F : (fk.t5Data & 0x0F);         /* 忙しいあいだは中身がまだない */
        else if (r == 0x0D) n = fk.t5Busy ? 0x0F : (uint8_t)(fk.t5Data >> 4);
        else n = fk.t5Regs[r] & 0x0F;
        return (uint8_t)(0xF0 | n);   /* 上の 4 ビットは浮いている */
    }
    if (fk.kind == FK_MBC7) {
        if (!fk.ramEn || !fk.ram2 || a >= 0xB000) return 0xFF;
        if (((a >> 4) & 0xF) == 8) {
            if (fk.eeBusy && --fk.eeBusy == 0) fk.eeDo = 1;
            return (uint8_t)((fk.eeCs ? 0x80 : 0) | (fk.eeClk ? 0x40 : 0) | (fk.eeDi ? 2 : 0) | (fk.eeDo ? 1 : 0));
        }
        return 0xFF;
    }
    if (fk.kind == FK_HUC1 || fk.kind == FK_HUC3) {
        uint8_t md = fk.hucMode;
        int ram = fk.kind == FK_HUC1 ? md != 0x0E : (md == 0x00 || md == 0x0A);
        if (md == 0x0E) return 0xC0;            /* 赤外線：光なし */
        if (fk.kind == FK_HUC3 && md == 0x0D) {        /* 用意ができたか */
            if (fk.h3Dead) return 0xFE;
            if (fk.h3Busy) { fk.h3Busy--; return 0xFE; }
            return 0xFF;
        }
        if (fk.kind == FK_HUC3 && md == 0x0C) return (uint8_t)(0xA0 | fk.h3Resp);   /* 上の 4 ビットは当てにしない */
        if (!ram) return 0xFF;
        uint8_t *p = ram_ptr(a);
        return p ? *p : 0xFF;
    }
    if (fk.kind == FK_MMM01 && !fk.mmMapped) return 0xFF;   /* 切り替え前の RAM は分からない */
    if (fk.kind == FK_GBMEM && !fk.gbAll) return 0xFF;      /* メニューの地図にはセーブがない */
    if (!fk.ramAlways && !fk.ramEn) return 0xFF;
    if ((fk.kind == FK_MBC3 || fk.kind == FK_MBC30) && fk.ramBank >= 0x08) {
        if (fk_us - fk.rtcLastUs < 4) { fk.rtcMissed++; fk.rtcLastUs = fk_us; return 0xFF; }   /* 速すぎて読めない */
        fk.rtcLastUs = fk_us;
        if (fk.ramBank <= 0x0C) return fk.rtcLatched[fk.ramBank - 0x08];
        return 0xFF;
    }
    uint8_t *p = ram_ptr(a);
    if (!p) return 0xFF;
    if (fk.kind == FK_MBC2) return (uint8_t)(0xA0 | (*p & 0x0F));   /* 上の 4 ビットはでたらめ */
    return *p;
}

void hal_gb_write_ram(uint16_t a, uint8_t v) {
    if (!fk_vcc5) fk_power_violations++;
    fk.busWrites++;
    if (!fk.present) return;
    if (a < 0xA000 || a >= 0xC000) return;
    if (fk.kind == FK_TAMA5) {
        if (a & 1) { fk.t5Reg = v & 0x0F; return; }   /* A001：レジスタを選ぶ */
        fk.t5Regs[fk.t5Reg] = v & 0x0F;                /* A000：4 ビットを書く */
        if (fk.t5Reg == 0x07) {                        /* 命令が動く */
            uint8_t addr = (uint8_t)(((fk.t5Regs[6] & 1) << 4) | fk.t5Regs[7]);
            uint8_t cmd = (uint8_t)(fk.t5Regs[6] >> 1);
            if (cmd == 0) { fk.t5Ram[addr] = (uint8_t)((fk.t5Regs[5] << 4) | fk.t5Regs[4]); fk.t5RamWrites++; }
            else if (cmd == 1) fk.t5Data = fk.t5Ram[addr];
            else if (cmd == 4 && (addr & 1) && !(addr & 0x10)) {   /* 時計のページを読む（7 ← 1・3・5・7） */
                uint8_t r = fk.t5Regs[4] & 0x0F;
                fk.t5Data = r < 13 ? fk.t5Pages[(addr >> 1) & 3][r] : 0;
                fk.t5RtcReads++;
            }
            else fk.t5RtcCmds++;
            fk.t5Busy = 3;                             /* 実物のマイコンのように、少し忙しい */
        }
        return;
    }
    if (fk.kind == FK_MBC7) {
        if (!fk.ramEn || !fk.ram2 || a >= 0xB000) return;
        if (((a >> 4) & 0xF) != 8) return;
        int cs = (v & 0x80) != 0, clk = (v & 0x40) != 0, di = (v & 2) != 0;
        if (!cs) { fk.eeState = 0; fk.eeDo = fk.eeBusy ? 0 : 1; }
        else {
            if (!fk.eeCs) fk.eeDo = fk.eeBusy ? 0 : 1;
            fk.eeDi = di;
            if (clk && !fk.eeClk) mbc7_ee_clock();
        }
        fk.eeCs = cs; fk.eeClk = clk; fk.eeDi = di;
        return;
    }
    if (fk.kind == FK_HUC1 || fk.kind == FK_HUC3) {
        uint8_t md = fk.hucMode;
        int rw = fk.kind == FK_HUC1 ? md != 0x0E : md == 0x0A;
        if (fk.kind == FK_HUC3 && md == 0x0B) { fk.h3Mail = v; return; }
        if (fk.kind == FK_HUC3 && md == 0x0D) {
            if (v & 1) return;
            uint8_t c = fk.h3Mail >> 4, n = fk.h3Mail & 0x0F;
            fk.h3Cmds++; fk.h3Busy = 2;
            if (c == 1) { fk.h3Resp = fk.h3Nib[fk.h3Addr] & 0x0F; fk.h3Addr++; }
            else if (c == 4) fk.h3Addr = (uint8_t)((fk.h3Addr & 0xF0) | n);
            else if (c == 5) fk.h3Addr = (uint8_t)((fk.h3Addr & 0x0F) | n << 4);
            else if (c == 6 && n == 0) {
                for (int i = 0; i < 3; i++) fk.h3Nib[i] = (fk.h3Min >> (4 * i)) & 0x0F;
                for (int i = 0; i < 3; i++) fk.h3Nib[3 + i] = (fk.h3Day >> (4 * i)) & 0x0F;
            }
            else if (c == 6 && n == 2) fk.h3Resp = 1;
            else fk.h3TimeWrites++;
            return;
        }
        if (!rw) { fk.hucIgnoredWrites++; return; }
        uint8_t *p = ram_ptr(a);
        if (!p) return;
        *p = v; fk.ramWrites++;
        return;
    }
    if (fk.kind == FK_MMM01 && !fk.mmMapped) return;
    if (fk.kind == FK_GBMEM) { fk.ramWrites++; return; }   /* 書いてはいけない（数えるだけ） */
    if (!fk.ramAlways && !fk.ramEn) return;
    if ((fk.kind == FK_MBC3 || fk.kind == FK_MBC30) && fk.ramBank >= 0x08) return;   /* 時計の書き込みは試さない */
    uint8_t *p = ram_ptr(a);
    if (!p) return;
    if (fk.kind == FK_MBC2) v &= 0x0F;
    if (fk.stuckBit >= 0) v &= (uint8_t)~(1u << fk.stuckBit);
    *p = v;
    fk.ramWrites++;
}

/* 93LC56：開始の 1、命令 2 ビット + 場所 8 ビット（上の 1 ビットは使わない）、データ 16 ビット、上位から。
   READ は最後の場所のビットのあと DO が 0（ダミー）、その後の立ち上がりごとに 1 ビットずつ出る。
   書き込みのあとは、しばらく DO が 0（忙しい）、終われば 1。 */
static void ee_program(int op, uint16_t data) {
    if (!fk.eeWen || fk.eeWriteProtect) { fk.eeBusy = 6; fk.eeDo = 0; return; }
    if (op == 1) fk.ee[fk.eeAddr] = data;
    else if (op == 4) for (int i = 0; i < 128; i++) fk.ee[i] = 0xFFFF;
    fk.eeBusy = 6; fk.eeDo = 0;
}
static void mbc7_ee_clock(void) {
    if (fk.eeBusy) { if (--fk.eeBusy == 0) fk.eeDo = 1; return; }
    switch (fk.eeState) {
    case 0: if (fk.eeDi) { fk.eeState = 1; fk.eeBits = 0; fk.eeShift = 0; } return;
    case 1:
        fk.eeShift = (fk.eeShift << 1) | (uint32_t)fk.eeDi;
        if (++fk.eeBits < 10) return;
        {
            int op = (int)(fk.eeShift >> 8) & 3;
            fk.eeAddr = (int)(fk.eeShift & 0x7F);
            fk.eeState = 0;
            if (op == 2) { fk.eeState = 3; fk.eeBits = 16; fk.eeShift = fk.ee[fk.eeAddr]; fk.eeDo = 0; }
            else if (op == 1) { fk.eeOp = 1; fk.eeState = 2; fk.eeBits = 0; fk.eeShift = 0; }
            else if (op == 0) {
                int sub = (int)(fk.eeShift >> 6) & 3;
                if (sub == 3) fk.eeWen = 1;
                else if (sub == 0) fk.eeWen = 0;
                else if (sub == 2) ee_program(4, 0);
            }
        }
        return;
    case 2:
        fk.eeShift = (fk.eeShift << 1) | (uint32_t)fk.eeDi;
        if (++fk.eeBits == 16) { fk.eeState = 0; ee_program(1, (uint16_t)fk.eeShift); }
        return;
    case 3:
        fk.eeDo = (int)(fk.eeShift >> 15) & 1;
        fk.eeShift = (fk.eeShift << 1) & 0xFFFF;
        if (--fk.eeBits == 0) { fk.eeAddr = (fk.eeAddr + 1) & 0x7F; fk.eeShift = fk.ee[fk.eeAddr]; fk.eeBits = 16; }
        return;
    }
}

uint32_t hal_millis(void) { return fk_now_ms; }
void hal_delay_us(uint16_t us) { fk_us += us; }
void hal_led(int on) { (void)on; }
void hal_uart_write(const uint8_t *p, uint16_t n) {
    if (fk_drop_replies > 0) { fk_drop_replies--; return; }
    if (fk_uart_len + n > sizeof fk_uart) return;
    memcpy(fk_uart + fk_uart_len, p, n); fk_uart_len += n;
}
uint8_t hal_board_id(void) { return MRP1_BOARD_FAKE; }
uint8_t hal_systems(void) { return (uint8_t)(1u << MRP1_SYS_GB); }

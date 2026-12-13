/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 KuroiLoliko (MusashiGBProject)
 * MusashiRipper: MusashiGB の吸い出し機ファームウェア */
/* fake_cart.h — PC 上のテスト用の偽のカート（hal.h の関数を、偽のゲームボーイのスロットとして用意する）
 * 実物と同じように、/CS を下げずに A000-BFFF を読むと 0xFF（浮いたバス）になる。 */
#ifndef FAKE_CART_H
#define FAKE_CART_H
#include <stdint.h>

enum { FK_NONE, FK_MBC1, FK_MBC1M, FK_MBC2, FK_MBC3, FK_MBC30, FK_MBC5, FK_MBC7, FK_TAMA5, FK_HUC1, FK_HUC3, FK_MMM01, FK_GBMEM };

typedef struct FakeCart {
    int present;
    int kind;
    uint8_t *rom; uint32_t romSize;
    uint8_t ram[131072]; uint32_t ramSize;
    int ramAlways;            /* ROM+RAM：有効化なしで読める */
    int rumble;               /* MBC5 の振動つき：RAM バンクの bit3 がモーター */
    /* レジスタ */
    int ramEn, ram2, mode;
    uint32_t bank1, bank2, romHi, ramBank;
    /* 時計（MBC3） */
    uint8_t rtcLive[5], rtcLatched[5]; int latchPrev; int latches;
    int latchPending;         /* 0→1 を書いた：CLK が 4 回動いたら写し取る（実物の MBC3 の考え） */
    uint32_t clkPulses;       /* CLK を動かした回数 */
    /* MBC3 の時計は遅い：時計まわりの読み書きは、前の読み書きから 4 µs あけないと受け付けない（Pan Docs） */
    uint64_t rtcLastUs; int rtcMissed;   /* 受け付けなかった回数 */
    /* MBC7 の EEPROM */
    uint16_t ee[128];
    int eeCs, eeClk, eeDi, eeDo, eeState, eeBits, eeOp, eeAddr, eeWen, eeBusy;
    uint32_t eeShift;
    int eeWriteProtect;       /* 壊れた EEPROM：書いても変わらない */
    /* 記録と故障 */
    int stuckBit;             /* >=0 なら RAM のこのビットが 0 に張り付く */
    uint32_t ramWrites;       /* RAM に書いた回数 */
    uint32_t busWrites;       /* カートに書いた回数（レジスタも RAM も全部） */
    uint32_t romAreaWrites;   /* 0000-7FFF に書いた回数 */
    /* TAMA5（たまごっち）：A001 でレジスタを選び、A000 で 4 ビットを読み書き。命令のあとしばらく忙しい */
    uint8_t t5Reg, t5Regs[16], t5Ram[32], t5Data, t5Busy;
    int t5Dead;               /* 1 なら、いつまでも用意ができない（壊れたカート） */
    uint32_t t5RamWrites;     /* 内部 RAM に書く命令が動いた回数（0 でなければいけない） */
    uint32_t t5RtcCmds;       /* 時計を読む命令以外の時計の命令が動いた回数（0 でなければいけない） */
    uint8_t t5Pages[4][16];   /* TC8521：タイマー・アラーム・フリー 0・フリー 1 */
    uint32_t t5RtcReads;      /* 時計を読んだ回数 */
    /* HuC1・HuC3：0x0000 に書いた値で、A000-BFFF に何がつながるかが決まる */
    uint8_t hucMode;          /* 最後に 0x0000 に書いた値（下 4 ビット） */
    uint32_t irSelects;       /* 赤外線を選んだ回数（0 でなければいけない） */
    uint32_t hucRtcSelects;   /* HuC3 の時計を選んだ回数（0 でなければいけない） */
    uint32_t hucRwSelects;    /* HuC3 の RAM 読み書きを選んだ回数（読むだけなら 0） */
    uint32_t hucIgnoredWrites;   /* 書けない状態で A000-BFFF に書いた回数 */
    /* HuC3 の時計（Pan Docs）：0xB に命令、0xD に 0xFE で動く、0xC で答え、0xD の bit0 = 用意 */
    uint8_t h3Nib[256], h3Addr, h3Mail, h3Resp; uint16_t h3Busy;
    uint16_t h3Min, h3Day;    /* 動いている時刻（分・日） */
    uint32_t h3Cmds;          /* 動いた命令の数 */
    uint32_t h3TimeWrites;    /* 時計を変える命令（0x3n・0x61）や知らない命令が動いた回数（0 でなければいけない） */
    int h3Dead;               /* 1 なら、いつまでも用意ができない */
    /* MMM01：Pan Docs のレジスタ。mmMapped = 1 のあいだ、上のほうの線は書けない */
    int mmMapped, mmMux, mmModeLock;
    uint8_t mmRomLow, mmRomMid, mmRomHigh, mmRamLow, mmRamHigh, mmMask, mmRamMask;
    int mmNoMux;              /* 1 なら、マルチプレクスが効かない（思った通りに動かないカート） */
    uint32_t mmLockedWrites;  /* 切り替えたあとで、書けない線に書こうとした回数 */
    /* GB メモリ（G-MMC1）：0x0120〜0x013F の隠し窓。0x013F ← 0xA5 で 0x0120 の命令が動く */
    uint8_t gbRegs[32]; int gbMmcOn, gbAll;   /* 隠し窓が開いている・全部を見せている */
    uint32_t gbBadCmds;       /* 読むため以外の命令（書く・地図の切り替え）が動いた回数（0 でなければいけない） */
    uint32_t gbEnters;        /* 全部を見せた回数 */
    int gbMbcOff;             /* 10：MBC のレジスタを切った（書き込みがフラッシュの命令になる） */
    int gbFlashStep, gbFlashMode, gbHidden77;   /* フラッシュの命令の途中・0 読む 1 ID 2 隠れた地図 */
    uint8_t gbMap[256];       /* 隠れた地図 */
    uint8_t gbDevice;         /* ID の品番（実機は 0x89） */
    uint8_t gbNoSig;          /* 1：窓のしるしが見えない（G-MMC1 ではないカート） */
    uint8_t gbMaker;          /* ID のメーカー（Macronix = 0xC2） */
    uint8_t gbIdA14Only;      /* 1：命令の番地を A0〜A14 だけでなく全部見る（上のビットが 0 でないと ID 読みに入らない） */
    uint16_t gbProt;
    uint8_t gbBuf[128]; uint32_t gbBufBase; uint8_t gbBuf7F;   /* 書くバッファ（仮説のモデル） */
    uint8_t gbBufCnt[128];          /* 位置ごとに何回書かれたか */
    int gbTrigAny;                  /* 1：どの位置でも 2 回目の書き込みで書き始めるチップ（0：7F だけ） */
    int gbF0Abort;                  /* 合図が受け付けられなかった回数 */
    uint32_t gbTriggers;      /* 書き始めた回数 */
    uint32_t gbProgPages;     /* 書けた 128 バイトの数 */
    uint32_t gbProgLow;       /* ブロック 3 より前に書こうとした数（0 でなければいけない） */
    uint32_t gbProtHit;       /* 保護されたセクターに書こうとした数 */
    uint32_t gbProgOverwrite; /* FF でないところに書いた数（0 でなければいけない） */
    int gbProgFail;
    uint32_t gbFailFrom;      /* 0 でなければ、この回数より後の書き始めは失敗（中身が変わらない） */
    uint32_t gbLateReads;     /* 0 でなければ、書き終わりの知らせのあと、この回数読むまで中身が入らない（遅いチップ） */
    uint32_t gbPending, gbPendingBase; uint8_t gbPendingBuf[128];
    int gbDataPoll;           /* 1：標準品の答え方（書いているあいだビット 7 は反対、終わると値。途中の F0 は受け付けない） */
    int gbBusy;               /* 書き終わるまでの読み出し回数 */
    uint32_t gbBusyAddr; uint8_t gbBusyVal;           /* 1：書いても中身が変わらない（壊れたチップ） */          /* セクター（64 KB）ごとの保護（ビット n = セクター n） */
    uint32_t gbFlashBad;      /* 書く・消す命令（AA 55 A0 / 80）が来た回数（0 でなければいけない） */
    /* 地図を書く仮説（nocash 2016-01-24、実機で確かめる前の仮説）：AA 55 60 のあと AA 55 E0 で地図に書く（128 バイト）、
       AA 55 60 のあと AA 55 04 で地図を消す、AA 55 60 のあと AA 55 40 でセクター 0（ブロック 0）の保護を外す */
    int gb60;                 /* AA 55 60 が来た回数 */
    int gbPre60;              /* 1：直前に AA 55 60 が来た */
    int gbMapWrites;          /* 地図に書いた回数 */
    int gbMapErase;           /* 地図を消した回数（0 でなければいけない） */
    int gbUnprot;             /* ブロック 0 の保護を外した回数（W2 では 0 でなければいけない） */
    int gbPre60Twice;         /* 1：前置きを 2 回続けたあとの ID 読み（90）で、地図の場所の保護を見せるチップ（観測 4 の確かめ用） */
    int gbPre60Seen;
    int gbWp, gbWpStep, gbWpCmds;   /* 窓の /WP の手順（仮説）：受け付けた回数と、/WP が上がったか */
    int gbLowDecode;          /* 1：命令の番地を下 11 ビット（555・2AA）だけで見るチップ（A14 を見ない） */
    int gbPre60Id;            /* 1：地図の前置きのあとの ID 読み（90）で、地図の場所の保護（gbMapProt）を見せるチップ */
    int gbMapProt;
    int gbPre60Show;          /* 1：地図の前置きを受け付けたあと、読むと状態らしい値（0x80）を見せるチップ */
    int gbMapOnly;            /* 1 以上：地図のその位置（1 を足した値）の 1 バイトだけ書けるチップ（一部だけ変わる形） */
    int gbMapFail;            /* 1：地図に書いても中身が変わらないチップ */
    uint32_t gb77;            /* 地図の命令が来た回数 */
    uint32_t resets;          /* /RES を入れた回数 */
    int motorOn;              /* MBC5 の振動が動いた回数 */
    int csMisuse;             /* /CS を下げずに A000-BFFF を触った回数 */
} FakeCart;

extern FakeCart fk;
extern uint32_t fk_now_ms;   /* 偽の時計 */
extern uint8_t fk_uart[1 << 22]; extern uint32_t fk_uart_len;   /* 吸い出し機が送ったバイト */
extern int fk_drop_replies;
extern uint64_t fk_us;        /* 偽の µs の時計（hal_delay_us で進む。バスの読み書きでは進まない＝いちばん厳しく見る） */
/* カートの電圧（基板の状態なので、カートを替えても残る） */
extern int fk_vcc5;              /* 1 = 5 V、0 = 3.3 V */
extern int fk_power_ons, fk_power_offs;   /* 3.3→5 V、5→3.3 V に切り替えた回数 */
extern int fk_power_violations;  /* 5 V でないのにカートのバスを動かした回数（0 でなければいけない） */  /* >0 ならこの数だけ吸い出し機の答えを捨てる（届かなかった） */

void fk_reset(void);
void fk_make_rom(int kind, uint8_t type, uint8_t romCode, uint8_t ramCode, const char *title);
void fk_fix_header(uint8_t *h0100);   /* ヘッダーの合計を入れる */

#endif

/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 KuroiLoliko (MusashiGBProject)
 * MusashiRipper: MusashiGB の吸い出し機ファームウェア */
/* gb.c — ゲームボーイのカート層
 *
 * 出典：Pan Docs（The Cartridge Header、MBC1、MBC2、MBC3、MBC5、MBC7）と、
 * MusashiGB のこれまでの記録（MBC1M の見分け方、MBC3 の時計は /CS を下げて読む、
 * MBC7 の .sav は 16 ビットの語をリトルエンディアンで並べる）。
 * ほかの吸い出し機のファームウェアのコードは使っていない。
 */
#include "gb.h"
#include "hal.h"
#include "mrp1_defs.h"

GbCart gb_cart;

/* セーブを書く途中の状態 */
static struct {
    uint8_t  active;
    uint32_t next, total;
    uint16_t mism;
    uint8_t  flash;      /* 1：GB メモリのフラッシュに書いている（W1） */
} ws;
#ifndef MR_POCHI
static uint8_t ee_buf[256];   /* MBC7 の EEPROM（COMMIT までためる） */
#else
/* ポチは RAM が足りないので、MBC7 は BEGIN で消して、WRITE のたびに語ごとに書いて照合する。
   途中でやめると EEPROM は消えたまま（書き戻しを最初からやり直せば直る）。 */
static uint8_t ee_half;       /* 語の下位バイトを待っている（1 = 下位を持っている） */
static uint8_t ee_lo;
static uint8_t ee_ok;
#endif

#define W(a, v) hal_gb_write((a), (v))

/* ------------------------------------------------------------------ ヘッダー */

static uint8_t header_sum_ok(const uint8_t *h) {   /* h = 0x0100 からの 80 バイト */
    uint8_t x = 0;
    for (uint8_t i = 0x34; i <= 0x4C; i++) x = (uint8_t)(x - h[i] - 1);
    return x == h[0x4D];
}

static uint32_t save_size_code(uint8_t c) {
    switch (c) {
    case 0x01: return 2048;
    case 0x02: return 8192;
    case 0x03: return 32768;
    case 0x04: return 131072;
    case 0x05: return 65536;
    default:   return 0;
    }
}

/* MMM01：電源を入れたとき（/RES のあと）は「切り替え前」で、ROM の最後の 32 KB（メニュー）だけが 0000-7FFF に見える。
   0x0000 の bit6 で「切り替え」ると、上のほうのバンクの線は /RES まで変えられなくなる（Pan Docs）。
   そこで、読むたびに /RES で最初の状態に戻してから、目的に合わせて切り替える。
     ROM を読む：マルチプレクス（0x6000 bit6）を入れてから切り替える。RAM バンクの線が ROM バンクの
                 bit5-6 になるので、MBC1 と同じやり方で 2 MB まで全部読める。
                 切り替える前にメニュー 32 KB の合計を取り、切り替えたあと最後の 2 バンクと比べて確かめる。
     セーブを読む：マルチプレクスなし、RAM の大きさ 32 KB（0x0000 bit4-5 = 0）で切り替える。
   書く順番は Pan Docs のすすめ（0x2000、0x6000、0x4000、最後に 0x0000）。 */
static uint8_t mm_state;   /* 0：切り替え前、1：ROM 用に切り替えた、2：セーブ用に切り替えた */
static uint32_t mm_sum(uint16_t base) {
    uint32_t x = 0;
    for (uint16_t i = 0; i < 0x4000; i++) x = x * 31u + hal_gb_read((uint16_t)(base + i));
    return x;
}

/* GB を選び直した：カートが差し替えられたかもしれないので、前のカートの覚えを捨てる。
   （切り替えたままの MMM01 なら、gb_detect で MBC1 に見えて /RES が入る） */
void gb_forget(void) { mm_state = 0; gb_cart.valid = 0; }

static void reset_regs(void) {
    /* RAM を閉じ、MBC1 の切り替えを 0 に（ほかの基板でも害のない書き込み） */
    W(0x0000, 0x00);
    W(0x6000, 0x00);
    W(0x4000, 0x00);
}

uint8_t gb_detect(void) {
    ws.active = 0;
    gb_cart.valid = 0;
    hal_gb_idle();
    if (mm_state) { hal_gb_reset(); mm_state = 0; }   /* MMM01 を切り替えたあと：メニューの見える状態に戻す */
    /* まず何も書かずに読む。まだ対応していない特殊なカート（TAMA5 など）には、一度も書かないため。
       ヘッダーが読めないときと、MBC1 の仲間（モード 1 のままだと 0000-3FFF に別のバンクが見える）だけ、
       レジスタを戻して読み直す。 */
    for (uint8_t i = 0; i < 80; i++) gb_cart.header[i] = hal_gb_read((uint16_t)(0x0100 + i));
    const uint8_t *h = gb_cart.header;
    if (!header_sum_ok(h) || (h[0x47] >= 0x01 && h[0x47] <= 0x03)) {
        /* /RES も入れる。MMM01 は /RES がないと電源を入れたときの状態に戻らず、メニューではなく
           1 本目のゲーム（MBC1 に見える）が見えることがある（2026-12-11、桃太郎コレクション2 で電撃2 が見えた）。
           時計つきのカート（MBC3 など）には入れない：クリスタルで、/RES のたびに時計が 0 に戻った（2026-12-11）。 */
        hal_gb_reset();
        reset_regs();
        for (uint8_t i = 0; i < 80; i++) gb_cart.header[i] = hal_gb_read((uint16_t)(0x0100 + i));
    }
    if (!header_sum_ok(h)) return MRP1_E_NO_CART;
    /* 合計がたまたま合っても、ROM の大きさ（0x0148）がありえない値なら読めていない（浮いたバスなど）。
       2026-12-11：G-MMC1 で、ほとんど 0xFF のヘッダーが「HuC1・ROM 0 KB」と見えた。違う種類として
       レジスタに書かないように、ここで止める。 */
    if (h[0x48] > 8) return MRP1_E_NO_CART;

    uint8_t t = h[0x47], romCode = h[0x48], ramCode = h[0x49];
    gb_cart.type = t;
    gb_cart.flags = 0;
    gb_cart.romSize = romCode <= 8 ? (32768ul << romCode) : 0;
    gb_cart.saveSize = 0;
    uint8_t m = MRP1_GB_UNSUPPORTED;
    switch (t) {
    case 0x00: m = MRP1_GB_NONE; break;
    case 0x08: case 0x09: m = MRP1_GB_NONE; gb_cart.saveSize = save_size_code(ramCode); break;
    case 0x01: case 0x02: case 0x03: m = MRP1_GB_MBC1; break;
    case 0x05: case 0x06: m = MRP1_GB_MBC2; gb_cart.saveSize = 512; break;
    case 0x0F: case 0x10: case 0x11: case 0x12: case 0x13: m = MRP1_GB_MBC3; break;
    case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: m = MRP1_GB_MBC5; break;
    case 0x22: m = MRP1_GB_MBC7; gb_cart.saveSize = 256; break;
    case 0xFD: m = MRP1_GB_TAMA5; gb_cart.saveSize = 32; gb_cart.flags |= MRP1_GBF_RTC; break;   /* 時計は TC8521 */
    case 0xFE: m = MRP1_GB_HUC3; gb_cart.saveSize = save_size_code(ramCode); gb_cart.flags |= MRP1_GBF_RTC; break;
    case 0xFF: m = MRP1_GB_HUC1; gb_cart.saveSize = save_size_code(ramCode); break;
    case 0x0B: case 0x0C: case 0x0D:
        m = MRP1_GB_MMM01;
        if (t != 0x0B) gb_cart.saveSize = save_size_code(ramCode);
        if (gb_cart.saveSize > 32768ul) gb_cart.saveSize = 32768ul;   /* RAM バンクの上の 2 ビットは使わない */
        if (gb_cart.romSize > 0x200000ul) m = MRP1_GB_UNSUPPORTED;    /* 2 MB より大きいものは、まだ */
        break;
    default: break;   /* MBC6・カメラは、まだ */
    }
    if (m == MRP1_GB_MBC1 || m == MRP1_GB_MBC3 || m == MRP1_GB_MBC5)
        if (t != 0x01 && t != 0x0F && t != 0x11 && t != 0x19 && t != 0x1C) gb_cart.saveSize = save_size_code(ramCode);
    if (t == 0x0F || t == 0x10) gb_cart.flags |= MRP1_GBF_RTC;
    if (t >= 0x1C && t <= 0x1E) gb_cart.flags |= MRP1_GBF_RUMBLE;
    switch (t) {
    case 0x03: case 0x06: case 0x09: case 0x0D: case 0x0F: case 0x10: case 0x13:
    case 0x1B: case 0x1E: case 0x22: case 0xFD: case 0xFE: case 0xFF: gb_cart.flags |= MRP1_GBF_BATTERY; break;
    }
    /* GB メモリカートリッジ（G-MMC1）：電源を入れるとメニュー（タイトル「NP M-MENU」、MBC5、128 KB）が見える。
       ヘッダーのタイトルだけで見分け、カートには何も書かずに決める（ほかのカートに隠し窓の命令を送らないため）。
       読むときだけ、メニュー自身と同じ手順で全部を見せる（gbm_enter）。 */
    if (t == 0x19 && romCode == 0x02) {
        static const char np[] = "NP M-MENU";
        uint8_t same = 1;
        for (uint8_t i = 0; np[i]; i++) if (h[0x34 + i] != (uint8_t)np[i]) same = 0;
        if (same) { m = MRP1_GB_GBMEM; gb_cart.romSize = 0x100000ul; gb_cart.saveSize = 0x20000ul; gb_cart.flags |= MRP1_GBF_BATTERY; }
    }
    /* MBC30：MBC3 で、セーブ 64 KB か ROM 4 MB */
    if (m == MRP1_GB_MBC3 && (ramCode == 0x05 || romCode >= 0x07)) m = MRP1_GB_MBC30;
    /* MBC1M：1 MB の MBC1 で、バンク 0x10 にもヘッダーがある（上位を 4 ビットずらす配線）。
       モード 1 で上位に 1 を入れると、0000-3FFF に MBC1M ならバンク 0x10、ふつうの MBC1 なら 0x20 が見える。 */
    if (m == MRP1_GB_MBC1 && gb_cart.romSize == 0x100000ul) {
        uint8_t h2[80];
        W(0x6000, 0x01); W(0x4000, 0x01);
        for (uint8_t i = 0; i < 80; i++) h2[i] = hal_gb_read((uint16_t)(0x0100 + i));
        W(0x4000, 0x00); W(0x6000, 0x00);
        uint8_t same = 1;
        for (uint8_t i = 0x04; i < 0x34; i++) if (h2[i] != h[i]) { same = 0; break; }
        if (same && header_sum_ok(h2)) { m = MRP1_GB_MBC1M; gb_cart.flags |= MRP1_GBF_MBC1M; }
    }
    if (m == MRP1_GB_NONE && gb_cart.romSize > 32768ul) gb_cart.romSize = 32768ul;
    gb_cart.mapper = m;
    gb_cart.valid = 1;
    hal_gb_idle();
    return MRP1_OK;
}

static uint8_t need_cart(void) {
    if (!gb_cart.valid) { uint8_t rc = gb_detect(); if (rc) return rc; }
    return gb_cart.mapper == MRP1_GB_UNSUPPORTED ? MRP1_E_UNSUPPORTED : MRP1_OK;
}

/* ------------------------------------------------------------------ ROM */

/* ------------------------------------------------------------------ TAMA5（たまごっち） */
/* 手順は、リコが実機で吸い出した「GB TAMAGOTCHI 3」の ROM の中のゲーム自身の手順（バンク 0 の
   $1A7D・$1A8C・$1AEA）と、MusashiGB のたまごっちの記録から。A000-BFFF は /CS を下げて触る。
     A001 = レジスタを選ぶ、A000 = 選んだレジスタに 4 ビットを書く／読む（上の 4 ビットは浮いている）
     用意（$1A7D）：A001←0x0A、A000 を読んで (値 & 3) == 1 になるまで待つ
     ROM バンク（$1A8C）：用意 → レジスタ 0 ← 下 4 ビット、レジスタ 1 ← 上 1 ビット
     内部 RAM を読む（$1AEA）：用意 → レジスタ 6 ← (場所の bit4) | 2、レジスタ 7 ← 場所の下 4 ビット
       → 用意 → レジスタ 0x0D を読む（上 4 ビット）、レジスタ 0x0C を読む（下 4 ビット）
   時計（TC8521）を読む（$1B56＝タイマー、$1BB9＝アラーム、$1C1C＝フリー 0、同じ形でフリー 1）：
       用意 → レジスタ 4 ← 時計のレジスタ番号、レジスタ 6 ← 8、レジスタ 7 ← 1・3・5・7（ここで命令が動く）
       → 用意 → レジスタ 0x0C を読む（下 4 ビット）
   内部 RAM へ書く命令（レジスタ 6 の bit1 = 0）、時計へ書く命令（レジスタ 7 ← 0・2・4・6）、
   ほかの時計の命令（レジスタ 6 ← 4・5）は使わない。 */
static void t5_set(uint8_t reg, uint8_t v) { hal_gb_write_ram(0xA001, reg); hal_gb_write_ram(0xA000, v); }
static uint8_t t5_get(uint8_t reg) { hal_gb_write_ram(0xA001, reg); return (uint8_t)(hal_gb_read_ram(0xA000) & 0x0F); }
static uint8_t t5_ready(void) {            /* 用意ができたら 1。300 ms 以上見てもだめなら 0（止まらない） */
    for (uint16_t tries = 0; tries < 20000u; tries++) {   /* HuC3 と同じく、時間で数えて、待つあいだ CLK を動かす */
        if ((t5_get(0x0A) & 3) == 1) return 1;
        hal_gb_clock(16);
    }
    return 0;
}
static uint8_t t5_bank(uint8_t n) {
    if (!t5_ready()) return 0;
    t5_set(0x00, (uint8_t)(n & 0x0F));
    t5_set(0x01, (uint8_t)((n >> 4) & 1));
    return 1;
}
static uint8_t t5_read_ram(uint8_t a, uint8_t *v) {
    if (!t5_ready()) return 0;
    t5_set(0x06, (uint8_t)(((a >> 4) & 1) | 2));   /* bit1 = 1：読む命令 */
    t5_set(0x07, (uint8_t)(a & 0x0F));             /* ここで命令が動く */
    if (!t5_ready()) return 0;
    uint8_t hi = t5_get(0x0D), lo = t5_get(0x0C);
    *v = (uint8_t)((hi << 4) | lo);
    return 1;
}

/* バンク n を見えるようにして、読む場所（0x0000 か 0x4000）を返す */
static uint16_t rom_map(uint16_t n) {
    uint8_t m = gb_cart.mapper;
    if (n == 0) {
        if (m == MRP1_GB_MBC1 || m == MRP1_GB_MBC1M || m == MRP1_GB_MMM01) W(0x6000, 0x00);
        return 0x0000;
    }
    switch (m) {
    case MRP1_GB_MBC1: case MRP1_GB_MBC1M: case MRP1_GB_MMM01: {
        uint8_t s = m == MRP1_GB_MBC1M ? 4 : 5;
        uint8_t mask = (uint8_t)((1u << s) - 1u);
        if ((n & mask) == 0) {            /* 0x20・0x40・0x60（MBC1M は 0x10・0x20・0x30）は 0000-3FFF から */
            W(0x6000, 0x01); W(0x4000, (uint8_t)((n >> s) & 3));
            return 0x0000;
        }
        W(0x6000, 0x00); W(0x2000, (uint8_t)(n & mask)); W(0x4000, (uint8_t)((n >> s) & 3));
        return 0x4000;
    }
    case MRP1_GB_MBC2:  W(0x2100, (uint8_t)(n & 0x0F)); return 0x4000;
    case MRP1_GB_MBC3:  W(0x2000, (uint8_t)(n & 0x7F)); return 0x4000;
    case MRP1_GB_MBC30: W(0x2000, (uint8_t)(n & 0xFF)); return 0x4000;
    case MRP1_GB_MBC5:  W(0x2000, (uint8_t)(n & 0xFF)); W(0x3000, (uint8_t)((n >> 8) & 1)); return 0x4000;
    case MRP1_GB_MBC7:  W(0x2000, (uint8_t)(n & 0x7F)); return 0x4000;
    case MRP1_GB_GBMEM: W(0x2000, (uint8_t)(n & 0x3F)); return 0x4000;   /* 全部を見せたときは MBC5 に似た形、64 バンク */
    case MRP1_GB_HUC1:  W(0x2000, (uint8_t)(n & 0x3F)); return 0x4000;
    case MRP1_GB_HUC3:  W(0x2000, (uint8_t)(n & 0x7F)); return 0x4000;
    default:            return 0x4000;   /* ROM のみ：バンク 1 */
    }
}

static uint8_t mm_enter(uint8_t want) {
    if (mm_state == want) return MRP1_OK;
    hal_gb_reset(); mm_state = 0;   /* 前にだれかが切り替えたかもしれないので、いつも入れる（MMM01 に時計はない） */
    if (want == 1) {
        uint32_t lo = mm_sum(0x0000), hi = mm_sum(0x4000);   /* 切り替え前：メニュー */
        W(0x2000, 0x01); W(0x6000, 0x40); W(0x4000, 0x00); W(0x0000, 0x40);
        mm_state = 1;
        uint16_t nb = (uint16_t)(gb_cart.romSize >> 14);
        uint16_t b0 = rom_map((uint16_t)(nb - 2));
        uint32_t lo2 = mm_sum(b0);
        uint16_t b1 = rom_map((uint16_t)(nb - 1));
        uint32_t hi2 = mm_sum(b1);
        W(0x6000, 0x00); W(0x4000, 0x00); W(0x2000, 0x01);
        if (lo != lo2 || hi != hi2) { hal_gb_idle(); return MRP1_E_VERIFY; }   /* 思った通りに切り替わらなかった */
    } else {
        W(0x2000, 0x01); W(0x6000, 0x01); W(0x4000, 0x00); W(0x0000, 0x40);
        mm_state = 2;
    }
    hal_gb_idle();
    return MRP1_OK;
}

/* ------------------------------------------------------------------ GB メモリ（G-MMC1） */
/* 手順は、リコが吸い出したメニュー（NP M-MENU）の中のメニュー自身の手順（バンク 0 の $0DDF〜$0E36：
   各ゲームの場所のヘッダーを読む所）と、公開されている資料から。
     隠し窓を開ける：0x0120 を 1 回読む、0x0120 ← 0x09、0x0121 ← 0xAA、0x0122 ← 0x55、0x013F ← 0xA5
     全部を見せる  ：0x0120 ← 0x04、0x013F ← 0xA5（フラッシュ 1 MB とセーブ 128 KB が MBC5 に似た形で見える）
     窓を閉じる    ：0x0120 ← 0x08、0x013F ← 0xA5（開いているあいだは 0x0120〜0x013F がフラッシュでなく窓に
                     なるので、読む前に閉じる。全部を見せた地図はそのまま）
     元に戻す      ：0x2000 ← 0x01、窓を開け直して 0x0120 ← 0x05、0x013F ← 0xA5（メニューの地図に戻る）、窓を閉じる
   フラッシュに書く命令（0x0A・0x02・0x0F・0x10）と、ゲームに切り替える命令（0x80〜0xFF）は使わない。
   地図の切り替えには 22 µs ほどかかるので、そのあいだはバスに触らない。 */
static void gbm_cmd(uint8_t c) { W(0x0120, c); W(0x013F, 0xA5); hal_delay_us(50); }
static void gbm_open(void) {          /* 隠し窓を開ける（メニューと同じ） */
    (void)hal_gb_read(0x0120);
    W(0x0120, 0x09); W(0x0121, 0xAA); W(0x0122, 0x55); W(0x013F, 0xA5);
    hal_delay_us(50);
}
/* 隠し窓が開いているあいだは、0x0120〜0x013F にフラッシュの中身ではなく窓が見える。
   全部を見せたら窓を閉じて（0x08）から読む。地図はそのまま残る。 */
static void gbm_enter(void) { gbm_open(); gbm_cmd(0x04); gbm_cmd(0x08); }
static void gbm_exit(void) {
    W(0x2000, 0x01);
    gbm_open(); gbm_cmd(0x05); gbm_cmd(0x08);
    hal_gb_idle();
}

/* 隠れた地図（256 バイト）を読む。メニューは地図を読まないので、手順は公開資料から。
   フラッシュの命令を送るので、次の守りをつける：
   - 窓で全部を見せて（04）、MBC のレジスタを切る（10）。このあいだは 0000〜7FFF への書き込みが
     フラッシュの命令になる。命令の途中には、ほかの書き込みを一切はさまない
   - まず標準の「ID を読む」（AA・55・90）で、メーカーが Macronix（0xC2）か確かめる。違えば地図の命令は送らない
   - 地図の命令は AA・55・77 を 2 回。書く（AA・55・A0）・消す（AA・55・80…）とは 3 つ目が違うので、
     書き換えにはならない。終わったら F0（読む状態に戻す）
   - 書き込み保護（窓の 0A・02）は解かない。地図とメニューの場所は、チップの保護も効いたまま
   - 最後に、MBC を戻し（11）、メニューの地図に戻し（05）、窓を閉じる（08） */
static void fw(uint16_t a, uint8_t v) { W(a, v); }
static uint8_t read_map(uint32_t addr, uint16_t len, uint8_t *out) {
    if (gb_cart.mapper != MRP1_GB_GBMEM) return MRP1_E_UNSUPPORTED;
    if (addr > 255 || len > 256 - addr) return MRP1_E_RANGE;
    gbm_open(); gbm_cmd(0x04); gbm_cmd(0x10);
    fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x90);
    uint8_t maker = hal_gb_read(0x0000);
    fw(0x0000, 0xF0);
    uint8_t rc = MRP1_OK;
    if (maker != 0xC2) rc = MRP1_E_VERIFY;        /* 思ったフラッシュではない：地図の命令は送らない */
    else {
        fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x77);
        fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x77);
        for (uint16_t i = 0; i < len; i++) out[i] = hal_gb_read((uint16_t)(addr + i));
        fw(0x0000, 0xF0);
    }
    gbm_cmd(0x11);
    gbm_exit();
    return rc;
}

/* フラッシュの ID とセクター保護を読む（読むだけ）。標準のデータシートにある「ID を読む」命令（AA・55・90）は、
   番地の下 2 ビットで 0 = メーカー、1 = 品番、2 = そのセクターの保護（1 = 保護）を返す。
   セクターの位置は上の番地ビットで選ぶので、ブロックごとにバンクを切り替えて読む。
   - バンクは MBC が有効なとき（11）に 2000 へ書いて選び、命令の前に MBC を切る（10）。MBC が有効なあいだの書き込みは
     MBC へ行き、フラッシュには届かない
   - 標準品は 64 KB のセクターなので、各ブロックの前半（+0x4000）と後半（+0x14000）を両方読む
   - 命令は 90（ID を読む）と F0（読む状態に戻す）だけ。書く・消す・保護を変える命令は送らない
   - メーカーが Macronix でなければ、そこで止める */
static uint8_t flashid_at(uint8_t bank, uint8_t *maker, uint8_t *dev) {
    gbm_cmd(0x11); W(0x2000, bank); gbm_cmd(0x10);
    fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x90);
    uint8_t m = hal_gb_read(0x4000);
    if (maker) *maker = m;
    if (dev) *dev = hal_gb_read(0x4001);
    uint8_t p = hal_gb_read(0x4002);
    fw(0x0000, 0xF0);
    /* そのバンクで ID 読みに入れなかったら、4002 はふつうのデータ（たまたま 00・01 のこともある）。
       メーカーが C2 に見えないときは、保護の値として返さず 0xEE（読めなかった）にする */
    return m == 0xC2 ? p : 0xEE;
}
/* 保護の読み比べ（読むだけ）：決まった場所ごとに ID 読みに入って +0〜+3 を読み、F0 で戻る。
   5555 には A14 = 1 が要るので、命令は奇数のバンクで送る。場所は奇数のバンクの中か、バンク 0 の窓（0000〜3FFF）だけにしてあり、
   ID 読みのあいだにバンクを切り替えない（切り替えの書き込みが命令に化けないように） */
static uint8_t read_flashprobe(uint8_t *out) {
    static const uint32_t at[MRP1_PROBE_COUNT] = MRP1_PROBE_ADDRS;
    gbm_open(); gbm_cmd(0x04); gbm_cmd(0x10);
    for (uint8_t n = 0; n < MRP1_PROBE_COUNT; n++) {
        uint32_t fa = at[n];
        uint8_t bank = fa < 0x4000 ? 1 : (uint8_t)(fa >> 14);
        uint16_t cpu = fa < 0x4000 ? (uint16_t)fa : (uint16_t)(0x4000 + (fa & 0x3FFF));
        gbm_cmd(0x11); W(0x2000, bank); gbm_cmd(0x10);
        fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x90);
        for (uint8_t i = 0; i < 4; i++) out[n * 4 + i] = hal_gb_read((uint16_t)(cpu + i));
        fw(0x0000, 0xF0);
    }
    gbm_cmd(0x11);
    gbm_exit();
    return MRP1_OK;
}

static uint8_t read_flashid(uint32_t addr, uint16_t len, uint8_t *out) {
    if (gb_cart.mapper != MRP1_GB_GBMEM) return MRP1_E_UNSUPPORTED;
    if (addr == 1 && len == MRP1_FLASHPROBE_LEN) return read_flashprobe(out);
    if (addr != 0 || len != MRP1_FLASHID_LEN) return MRP1_E_RANGE;
    for (uint16_t i = 0; i < len; i++) out[i] = 0xFF;
    gbm_open(); gbm_cmd(0x04); gbm_cmd(0x10);
    uint8_t rc = MRP1_OK;
    out[2] = flashid_at(1, &out[0], &out[1]);
    if (out[0] != 0xC2) rc = MRP1_E_VERIFY;
    else {
        out[3] = flashid_at(5, 0, 0);
        for (uint8_t n = 1; n < 8; n++) {
            out[2 + 2 * n] = flashid_at((uint8_t)(n * 8 + 1), 0, 0);
            out[3 + 2 * n] = flashid_at((uint8_t)(n * 8 + 5), 0, 0);
        }
    }
    gbm_cmd(0x11);
    gbm_exit();
    return rc;
}

static uint8_t read_rom(uint32_t addr, uint16_t len, uint8_t *out) {
    if (gb_cart.romSize == 0 || addr > gb_cart.romSize || len > gb_cart.romSize - addr) return MRP1_E_RANGE;
    if (gb_cart.mapper == MRP1_GB_MMM01) { uint8_t rc = mm_enter(1); if (rc) return rc; }
    if (gb_cart.mapper == MRP1_GB_GBMEM) gbm_enter();
    while (len) {
        uint16_t bank = (uint16_t)(addr >> 14), off = (uint16_t)(addr & 0x3FFF);
        uint16_t n = (uint16_t)(0x4000 - off); if (n > len) n = len;
        uint16_t base;
        if (gb_cart.mapper == MRP1_GB_TAMA5) {
            base = bank ? 0x4000 : 0x0000;
            if (bank && !t5_bank((uint8_t)bank)) { hal_gb_idle(); return MRP1_E_NO_CART; }   /* 答えない */
        } else base = rom_map(bank);
        for (uint16_t i = 0; i < n; i++) *out++ = hal_gb_read((uint16_t)(base + off + i));
        addr += n; len = (uint16_t)(len - n);
    }
    if (gb_cart.mapper == MRP1_GB_MBC1 || gb_cart.mapper == MRP1_GB_MBC1M || gb_cart.mapper == MRP1_GB_MMM01) { W(0x6000, 0x00); W(0x4000, 0x00); }
    if (gb_cart.mapper == MRP1_GB_GBMEM) gbm_exit();
    hal_gb_idle();
    return MRP1_OK;
}

/* ------------------------------------------------------------------ SRAM */

/* HuC1・HuC3 の 0x0000 は「RAM を開く」ではなく、A000-BFFF に何をつなぐかを選ぶ（Pan Docs）。
     HuC1：0x0E = 赤外線、それ以外 = RAM。RAM は閉じられない。0x0A（ゲーム自身も $0787 で使う）で RAM。
     HuC3：0x0 = RAM 読むだけ、0xA = RAM 読み書き、0xB・0xC・0xD = 時計、0xE = 赤外線。
           読むときは 0x0（ゲーム自身も $03D5 で使う）。書き換えられないので、間違って書いても安全。
   どちらも 0x0E（赤外線）は決して書かない。HuC3 の 0xB-0xD（時計）は、時計を読むとき（read_rtc_huc3）だけ。
   HuC3 の 0xA（読み書き）は、セーブを書き戻すとき（gb_begin〜gb_commit）だけ。終わったら 0x0（読むだけ）に戻す。 */
static void sram_open(void) {
    if (gb_cart.mapper == MRP1_GB_HUC3) { W(0x0000, 0x00); return; }
    W(0x0000, 0x0A);
    if (gb_cart.mapper == MRP1_GB_MBC7) W(0x4000, 0x40);
}
static void sram_close(void) {
    uint8_t m = gb_cart.mapper;
    W(0x0000, 0x00);
    if (m == MRP1_GB_MBC1 || m == MRP1_GB_MBC1M) { W(0x6000, 0x00); W(0x4000, 0x00); }
    else if (m == MRP1_GB_MBC3 || m == MRP1_GB_MBC30 || m == MRP1_GB_MBC5 || m == MRP1_GB_MBC7
             || m == MRP1_GB_HUC1 || m == MRP1_GB_HUC3 || m == MRP1_GB_MMM01 || m == MRP1_GB_GBMEM) W(0x4000, 0x00);
    hal_gb_idle();
}
static void sram_bank(uint8_t b) {
    switch (gb_cart.mapper) {
    case MRP1_GB_MBC1: case MRP1_GB_MBC1M: W(0x6000, 0x01); W(0x4000, (uint8_t)(b & 3)); break;
    case MRP1_GB_MBC3: case MRP1_GB_HUC1: case MRP1_GB_HUC3: case MRP1_GB_MMM01: W(0x4000, (uint8_t)(b & 3)); break;
    case MRP1_GB_MBC30: W(0x4000, (uint8_t)(b & 7)); break;
    case MRP1_GB_GBMEM: W(0x4000, (uint8_t)(b & 0x0F)); break;   /* 全部を見せたとき：8 KB × 16 */
    case MRP1_GB_MBC5:  W(0x4000, (uint8_t)(b & ((gb_cart.flags & MRP1_GBF_RUMBLE) ? 0x07 : 0x0F))); break;
    default: break;
    }
}
static uint16_t sram_addr(uint32_t i, uint8_t *bank) {
    if (gb_cart.mapper == MRP1_GB_MBC2) { *bank = 0; return (uint16_t)(0xA000 + (i & 0x1FF)); }
    *bank = (uint8_t)(i >> 13);
    return (uint16_t)(0xA000 + (i & 0x1FFF));
}
static uint8_t sram_get(uint32_t i, int *curBank) {
    uint8_t b; uint16_t a = sram_addr(i, &b);
    if (b != *curBank) { sram_bank(b); *curBank = b; }
    uint8_t v = hal_gb_read_ram(a);
    if (gb_cart.mapper == MRP1_GB_MBC2) v = (uint8_t)(0xF0 | (v & 0x0F));   /* 下の 4 ビットだけが本物 */
    return v;
}

/* ------------------------------------------------------------------ MBC7 の EEPROM（93LC56） */
/* 0xA080：bit7 CS、bit6 CLK、bit1 DI、bit0 DO（読む）。命令は開始の 1 のあと 10 ビット、データは 16 ビット、上位から。 */

#define EE_REG 0xA080
static void ee_out(uint8_t v) { hal_gb_write_ram(EE_REG, v); }
static uint8_t ee_do(void) { return (uint8_t)(hal_gb_read_ram(EE_REG) & 1); }
static void ee_bit(uint8_t b) { uint8_t d = b ? 0x02 : 0x00; ee_out((uint8_t)(0x80 | d)); ee_out((uint8_t)(0xC0 | d)); }
static void ee_cmd(uint16_t c10) {
    ee_out(0x00); ee_out(0x80);
    ee_bit(1);
    for (int8_t i = 9; i >= 0; i--) ee_bit((uint8_t)((c10 >> i) & 1));
}
static uint8_t ee_wait(void) {   /* 書き込みの終わりを待つ：CS を下げて上げ、DO が 1 になるまで */
    ee_out(0x00); ee_out(0x80);
    uint32_t t0 = hal_millis();
    for (uint16_t n = 0; n < 20000; n++) {
        if (ee_do()) { ee_out(0x00); return 1; }
        ee_out(0x80); ee_out(0xC0);
        if (hal_millis() - t0 > 30) break;
    }
    ee_out(0x00);
    return 0;
}
static uint16_t ee_read_word(uint8_t a) {
    ee_cmd((uint16_t)(0x200 | (a & 0x7F)));   /* READ：10 + 場所 */
    uint16_t w = 0;
    for (uint8_t i = 0; i < 16; i++) { ee_out(0x80); ee_out(0xC0); w = (uint16_t)((w << 1) | ee_do()); }
    ee_out(0x00);
    return w;
}
static void ee_simple(uint16_t c10) { ee_cmd(c10); ee_out(0x00); }
static uint8_t ee_write_word(uint8_t a, uint16_t w) {
    ee_cmd((uint16_t)(0x100 | (a & 0x7F)));   /* WRITE：01 + 場所 */
    for (int8_t i = 15; i >= 0; i--) ee_bit((uint8_t)((w >> i) & 1));
    return ee_wait();
}

static void ee_read_bytes(uint32_t addr, uint16_t len, uint8_t *out) {
    while (len) {
        uint16_t w = ee_read_word((uint8_t)(addr >> 1));
        uint8_t b = (addr & 1) ? (uint8_t)(w >> 8) : (uint8_t)w;   /* .sav は語をリトルエンディアンで */
        *out++ = b; addr++; len--;
    }
}

/* ------------------------------------------------------------------ 時計（MBC3） */

/* MBC3 の時計は、カートの遅い時計の回路で動いている。Pan Docs（MBC3）：時計まわりの読み書きは、
   1 回ごとに 4 µs（通常速度で 4 M サイクル）あけること。
   2026-12-07〜11 の実機：何分あけて吸い出しても、時計がまったく同じ値のことが多かった（写し取りが効かない）。
   本物のゲームボーイは CLK（PHI）をいつも動かしているが、吸い出し機は LOW のままだった。
   MBC3 の写し取りは CLK で動いていると考え、時計に触るたびに CLK を 64 回（約 64 µs）動かす。
   ゲーム自身（クリスタル $059C・$2FA9・$2FB9）と同じく、終わったら 0x6000 に 0 を書いておく。 */
#define RTC_CLOCKS 64u
static void rtc_w(uint16_t a, uint8_t v) { W(a, v); hal_gb_clock(RTC_CLOCKS); }

/* ------------------------------------------------------------------ HuC3 の時計 */
/* Pan Docs「HuC-3」と、リコが吸い出したロボポンの ROM の中のゲーム自身の手順
   （バンク 1F の $61C3 = 命令を送る、$61EB = 答えを読む、$628D〜$62B9 = 時刻を読む）から。
     0x0000 ← 0x0D（合図）：A000 の bit0 が 1 になるまで待つ（用意ができた）
     0x0000 ← 0x0B（命令）：A000 ← 命令（上 4 ビット＝種類、下 4 ビット＝引数）
     0x0000 ← 0x0D：A000 ← 0xFE（bit0 を 0 にすると命令が動く）、0x0000 ← 0x00
     答え：もう一度用意を待って 0x0000 ← 0x0C、A000 の下 4 ビット
   命令 0x60：今の時刻を、時計のメモリ $00〜$05 に写す（分 12 ビット・日 12 ビット）。ゲームも読むたびにする
   命令 0x5n・0x4n：時計のメモリの場所（上・下 4 ビット）、命令 0x10：その場所を読んで、場所を 1 進める
   時刻を変える命令（0x3n＝書く、0x61＝$00〜$05 を時刻にする）と、音（0x6E）、赤外線（0x0E）は使わない。
   MusashiGB の .sav は、時計のメモリ 256 ニブルをそのまま持つので、場所 0〜255 をそのまま返す。 */
/* 用意を待つ。マイコンが忙しいと何 ms もかかることがある（ゲームも、だめならあとでやり直す）。
   2026-12-11 の実機：1 回目は読めたが、続けて読むと「用意ができない」で止まった。前の版は 5000 回
   （速いバスでは約 10 ms）であきらめていたので、時間で数えて 300 ms まで待つ。待つあいだは、
   本物のゲームボーイと同じように CLK を動かしておく。 */
#define H3_WAIT_POLLS 20000u   /* 1 回に CLK 16 回（約 16 µs 以上）→ 300 ms 以上 */
static uint8_t h3_ready(void) {
    W(0x0000, 0x0D);
    for (uint16_t tries = 0; tries < H3_WAIT_POLLS; tries++) {
        if (hal_gb_read_ram(0xA000) & 1) return 1;
        hal_gb_clock(16);
    }
    W(0x0000, 0x00);
    return 0;
}
static uint8_t h3_cmd(uint8_t c) {
    if (!h3_ready()) return 0;
    hal_gb_clock(48);                    /* ゲームも少し待ってから送る（約 48 µs） */
    W(0x0000, 0x0B); hal_gb_write_ram(0xA000, c);
    W(0x0000, 0x0D); hal_gb_write_ram(0xA000, 0xFE);
    W(0x0000, 0x00);
    hal_gb_clock(16);
    return 1;
}
static uint8_t h3_answer(uint8_t *v) {
    if (!h3_ready()) return 0;
    W(0x0000, 0x0C); *v = (uint8_t)(hal_gb_read_ram(0xA000) & 0x0F);
    W(0x0000, 0x00);
    return 1;
}
static uint8_t read_rtc_huc3(uint32_t addr, uint16_t len, uint8_t *out) {
    if (addr > 255 || len > 256 - addr) return MRP1_E_RANGE;
    uint8_t ok = h3_cmd(0x60)                                   /* 今の時刻を $00〜$05 に */
              && h3_cmd((uint8_t)(0x50 | (addr >> 4))) && h3_cmd((uint8_t)(0x40 | (addr & 0x0F)));
    for (uint16_t i = 0; ok && i < len; i++) ok = h3_cmd(0x10) && h3_answer(&out[i]);
    W(0x0000, 0x00);                                            /* A000-BFFF は「RAM を読むだけ」に戻す */
    hal_gb_idle();
    return ok ? MRP1_OK : MRP1_E_NO_CART;
}

/* TAMA5 の時計：場所 0〜63 = 4 ページ × 16 レジスタ（0 タイマー、1 アラーム、2 フリー 0、3 フリー 1）。
   MusashiGB の .sav の後ろの 64 ニブルと同じ並び。レジスタ 13〜15（モード・テスト・リセット）は
   ゲームも読まないので触らず 0 を返す。 */
static uint8_t read_rtc_tama5(uint32_t addr, uint16_t len, uint8_t *out) {
    if (addr > 63 || len > 64 - addr) return MRP1_E_RANGE;
    uint8_t ok = 1;
    for (uint16_t i = 0; ok && i < len; i++) {
        uint8_t page = (uint8_t)((addr + i) >> 4), reg = (uint8_t)((addr + i) & 15);
        if (reg >= 13) { out[i] = 0; continue; }
        ok = t5_ready();
        if (!ok) break;
        t5_set(0x04, reg);
        t5_set(0x06, 0x08);                          /* 時計のページ */
        t5_set(0x07, (uint8_t)(page * 2 + 1));       /* 奇数＝読む。ここで命令が動く */
        ok = t5_ready();
        if (ok) out[i] = t5_get(0x0C);
    }
    hal_gb_idle();
    return ok ? MRP1_OK : MRP1_E_NO_CART;
}

static uint8_t read_rtc(uint32_t addr, uint16_t len, uint8_t *out) {
    if (!(gb_cart.flags & MRP1_GBF_RTC)) return MRP1_E_UNSUPPORTED;
    if (gb_cart.mapper == MRP1_GB_HUC3) return read_rtc_huc3(addr, len, out);
    if (gb_cart.mapper == MRP1_GB_TAMA5) return read_rtc_tama5(addr, len, out);
    if (addr > 5 || len > 5 - addr) return MRP1_E_RANGE;
    hal_gb_clock(RTC_CLOCKS);           /* 前の読み書き（ヘッダーなど）からもあける */
    rtc_w(0x0000, 0x0A);
    rtc_w(0x6000, 0x00);                /* 0 → 1 で写し取る */
    rtc_w(0x6000, 0x01);
    for (uint16_t i = 0; i < len; i++) {
        rtc_w(0x4000, (uint8_t)(0x08 + addr + i));
        out[i] = hal_gb_read_ram(0xA000);   /* SRAM と同じく /CS を下げて読む */
        hal_gb_clock(RTC_CLOCKS);
    }
    rtc_w(0x6000, 0x00);                /* 次の 0 → 1 に備える（ゲームと同じ） */
    rtc_w(0x4000, 0x00);
    rtc_w(0x0000, 0x00);
    hal_gb_idle();
    return MRP1_OK;
}

/* ------------------------------------------------------------------ 口 */

static uint8_t observe_map(uint32_t addr, uint16_t len, uint8_t *out);
static uint8_t observe_wp(uint32_t addr, uint16_t len, uint8_t *out);
uint8_t gb_read(uint8_t space, uint32_t addr, uint16_t len, uint8_t *out) {
    uint8_t rc = need_cart(); if (rc) return rc;
    if (space == MRP1_SPACE_ROM) { if (ws.active) return MRP1_E_ORDER; return read_rom(addr, len, out); }
    if (space == MRP1_SPACE_RTC) { if (ws.active) return MRP1_E_ORDER; return read_rtc(addr, len, out); }
    if (space == MRP1_SPACE_MAP) { if (ws.active) return MRP1_E_ORDER; return read_map(addr, len, out); }
    if (space == MRP1_SPACE_MAPOBS) { if (ws.active) return MRP1_E_ORDER; return observe_map(addr, len, out); }
    if (space == MRP1_SPACE_WPOBS) { if (ws.active) return MRP1_E_ORDER; return observe_wp(addr, len, out); }
    if (space == MRP1_SPACE_FLASHID) { if (ws.active) return MRP1_E_ORDER; return read_flashid(addr, len, out); }
    if (space != MRP1_SPACE_SAVE) return MRP1_E_UNSUPPORTED;
    if (ws.active) return MRP1_E_ORDER;
    if (gb_cart.saveSize == 0) return MRP1_E_UNSUPPORTED;
    if (addr > gb_cart.saveSize || len > gb_cart.saveSize - addr) return MRP1_E_RANGE;
    if (gb_cart.mapper == MRP1_GB_TAMA5) {   /* MBC のレジスタは触らない（sram_open しない） */
        for (uint16_t i = 0; i < len; i++)
            if (!t5_read_ram((uint8_t)(addr + i), &out[i])) { hal_gb_idle(); return MRP1_E_NO_CART; }
        hal_gb_idle();
        return MRP1_OK;
    }
    if (gb_cart.mapper == MRP1_GB_MMM01) { uint8_t rc = mm_enter(2); if (rc) return rc; }
    if (gb_cart.mapper == MRP1_GB_GBMEM) gbm_enter();
    sram_open();
    if (gb_cart.mapper == MRP1_GB_MBC7) ee_read_bytes(addr, len, out);
    else { int cur = -1; for (uint16_t i = 0; i < len; i++) out[i] = sram_get(addr + i, &cur); }
    sram_close();
    if (gb_cart.mapper == MRP1_GB_GBMEM) gbm_exit();
    return MRP1_OK;
}

/* ---- GB メモリ：フラッシュの空きブロックに書く（W1） ----
   リコの承認の範囲（2026-12-12）：本体だけ、空きブロック 3〜7 だけ。地図・ディレクトリ・ブロック 0 には書かない。
   書き方は iceboy の資料の仮説（実機で確かめる前の仮説としてのみ使う）：
     AA・55・A0 のあと、最大 128 バイトをチップのバッファに入れ（位置は A0〜A6）、最後の位置にもう一度書くと書き始める。
     最後のバイトによっては、合図の位置を変える。
     書いているあいだはビット 7 が 0、終わると 1。終わったら F0 を 2 回。
   守り（ファームが自分で守る。パソコン側の間違いでも破らない）：
   - 番地はブロック 3（0x60000）以上だけ。128 バイト単位
   - 書く前にその 128 バイトを読み、もう同じ中身なら書かずに済ませ、全部 FF でもなければ書かない（消す命令は入れていない）
   - 書き込み保護を外す命令（窓の 0A・02）は送らない。消す（80）・保護を変える（60）・地図（77）の命令も送らない
   - 書いたらすぐ読み戻して比べる。違ったら、その場で止める（残りは書かない）
   命令の番地：5555 には A14 = 1 が要る（A14 はバンクの最下位ビット）。だから命令は奇数のバンクで送り、
   書く場所が偶数のバンクなら、命令のあとにバンクを切り替える（窓への書き込みは、あとからデータで上書きされる位置にしか入らない仮説）。 */
static GbFlashDiag fd;
const GbFlashDiag *gb_flash_diag(void) { return &fd; }
static void gbm_bank(uint8_t b) { gbm_cmd(0x11); W(0x2000, b); gbm_cmd(0x10); }
static uint8_t flash_page(uint32_t fa, const uint8_t *d, uint16_t *bad) {
    uint8_t bank = (uint8_t)(fa >> 14);
    uint16_t cpu = (uint16_t)(0x4000 + (fa & 0x3FFF));
    *bad = 0;
    gbm_bank(bank);
    uint8_t blank = 1, same = 1;
    for (uint8_t i = 0; i < MRP1_FLASH_PAGE; i++) {
        uint8_t v = hal_gb_read((uint16_t)(cpu + i));
        if (v != 0xFF) blank = 0;
        if (v != d[i]) same = 0;
    }
    if (same) return MRP1_OK;              /* もう同じ中身（試し書きのあと・途中で止まったあと）：書かずに済ませる */
    if (!blank) return MRP1_E_RANGE;       /* 空きでも同じでもない：書かない */
    if (!(bank & 1)) gbm_bank((uint8_t)(bank | 1));
    fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0xA0);
    if (!(bank & 1)) gbm_bank(bank);
    /* 書き始めの合図の位置 k：ふつうは最後（7F）。最後のバイトによっては、合図の位置を変える */
    int16_t k = MRP1_FLASH_PAGE - 1;
    while (k >= 0 && d[k] == 0xF0) k--;
    if (k < 0) { *bad = MRP1_FLASH_PAGE; fd.failAddr = fa; return MRP1_E_UNSUPPORTED; }   /* 合図が出せない */
    for (uint8_t i = 0; i < MRP1_FLASH_PAGE; i++) if (i != k) fw((uint16_t)(cpu + i), d[i]);
    fw((uint16_t)(cpu + k), d[k]);
    fw((uint16_t)(cpu + k), d[k]);   /* 同じ位置にもう一度：書き始める */
    /* 書き終わりの待ち方：チップがどちらの答え方でも待てるようにする（ミューズの指摘）
       ・仮説（iceboy）：状態を返す。書いているあいだビット 7 = 0、終わると 1。F0 で読む状態に戻る
       ・標準品：データの見張り。書いているあいだビット 7 = 書いた値の反対、終わると書いた値そのもの
       読めた値が書いた値と同じなら終わり。ビット 7 が 1 なら F0 を送ってもう一度読み、書いた値なら終わり
       （標準品は書いている途中の F0 を受け付けない）。最後は、待ちきれたかどうかではなく、読み戻しの照合だけで決める */
    uint8_t last = d[k];
    uint16_t lc = (uint16_t)(cpu + k);
    uint8_t rec = !fd.wrec;                                               /* この WRITE で最初に書くページだけ記録する（見るだけ） */
    uint16_t t;
    for (t = 0; t < 4000; t++) {                                          /* 最大 200 ms */
        uint8_t v = hal_gb_read(lc);
        if (rec && fd.wnpoll < 8) fd.wpoll[fd.wnpoll++] = v;
        if (v == last) break;
        if (v & 0x80) { fw(0x0000, 0xF0); if (rec) fd.wf0++; if (hal_gb_read(lc) == last) break; }
        hal_delay_us(50);
    }
    if (rec) { fd.wrec = 1; fd.wpolls = t; }
    fw(0x0000, 0xF0); fw(0x0000, 0xF0);
    for (uint8_t i = 0; i < MRP1_FLASH_PAGE; i++)
        if (hal_gb_read((uint16_t)(cpu + i)) != d[i]) (*bad)++;
    /* 読み戻しが合わなくても、すぐには決めない（2026-12-12 実機：止めたページに、あとで正しい中身が入っていた）。
       チップがまだ書いている途中かもしれないので、1 ms ずつ最大 100 回、F0 を送って読み直す。読むだけ。合えば成功 */
    for (uint8_t t = 0; *bad && t < 100; t++) {
        hal_delay_us(1000);
        fw(0x0000, 0xF0); fw(0x0000, 0xF0);
        uint16_t b = 0;
        for (uint8_t i = 0; i < MRP1_FLASH_PAGE; i++) if (hal_gb_read((uint16_t)(cpu + i)) != d[i]) b++;
        if (!b) fd.late++;
        *bad = b;
    }
    if (*bad) { fd.failAddr = fa; for (uint8_t i = 0; i < 8; i++) fd.head[i] = hal_gb_read((uint16_t)(cpu + i)); }
    return *bad ? MRP1_E_VERIFY : MRP1_OK;
}

uint8_t gb_begin_flash(uint32_t start, uint32_t len) {
    uint8_t rc = need_cart(); if (rc) return rc;
    ws.active = 0;
    if (gb_cart.mapper != MRP1_GB_GBMEM) return MRP1_E_UNSUPPORTED;
#ifdef MR_POCHI
    return MRP1_E_UNSUPPORTED;   /* ポチは 1 回に 64 バイトしか受け取れず、128 バイトのページを 1 度に書けない */
#endif
    if (len == 0 || (start % MRP1_FLASH_PAGE) || (len % MRP1_FLASH_PAGE)) return MRP1_E_RANGE;
    if (start < MRP1_FLASH_MIN || start >= MRP1_FLASH_END || len > MRP1_FLASH_END - start) return MRP1_E_RANGE;
    ws.active = 1; ws.flash = 1; ws.next = start; ws.total = start + len; ws.mism = 0;
    return MRP1_OK;
}

static uint8_t write_flash(uint32_t addr, const uint8_t *data, uint16_t len, uint16_t *mismatch) {
    if (!ws.active || ws.flash != 1) return MRP1_E_ORDER;   /* 本体の準備（1）のときだけ。地図の準備（2）では書かない */
    fd.failAddr = 0xFFFFFFFFu; fd.ok = 0; fd.late = 0;
    for (uint8_t i = 0; i < 8; i++) { fd.head[i] = 0; fd.wpoll[i] = 0; }
    fd.wrec = 0; fd.wpolls = 0; fd.wnpoll = 0; fd.wf0 = 0;
    if (addr != ws.next || (len % MRP1_FLASH_PAGE) || len > ws.total - addr) { ws.active = 0; return MRP1_E_ORDER; }
    /* 書いてよいカートだと、積極的に分かったときだけ書く（見分けがつかなければ書かない側に倒す）：
       ヘッダーで GB メモリと見分けたうえで、①隠し窓を開けると窓のしるし（0120 = 21、0125〜0127 = 87 78 5A）が見え、
       ②フラッシュの ID がメーカー C2・品番 89（2026-12-12 に実機で読んだ値）であること */
    gbm_open();
    uint8_t rc = MRP1_OK;
    if (hal_gb_read(0x0120) != 0x21 || hal_gb_read(0x0125) != 0x87 || hal_gb_read(0x0126) != 0x78 || hal_gb_read(0x0127) != 0x5A)
        rc = MRP1_E_UNSUPPORTED;
    gbm_cmd(0x04); gbm_cmd(0x10);
    if (rc == MRP1_OK) {
        uint8_t mk = 0, dv = 0;
        (void)flashid_at((uint8_t)((addr >> 14) | 1), &mk, &dv);
        if (mk != 0xC2 || dv != 0x89) rc = MRP1_E_UNSUPPORTED;
    }
    uint16_t bad = 0;
    for (uint16_t o = 0; o < len && rc == MRP1_OK; o = (uint16_t)(o + MRP1_FLASH_PAGE)) {
        rc = flash_page(addr + o, data + o, &bad);
        if (rc == MRP1_OK) fd.ok++;
        else if (rc == MRP1_E_RANGE) fd.failAddr = addr + o;   /* 空きでも同じでもなかったページ */
    }
    gbm_cmd(0x11);
    gbm_exit();
    *mismatch = bad;
    if (rc != MRP1_OK) { ws.active = 0; return rc; }   /* 違ったら・空きでなかったら、その場で止める */
    ws.next += len;
    return MRP1_OK;
}

/* ---- GB メモリ：隠れた地図の FF の項目に足す（W2） ----
   リコの承認の範囲（2026-12-12）：まず仮想空間（偽カート）で試す。実機はリコとミューズの OK のあと。
   書き方は nocash（nesdev、2016-01-24）の報告の仮説（実機で確かめる前の仮説としてのみ使う）：
     AA・55・60 のあと AA・55・E0、続けて 128 バイト。バッファの入れ方と書き始めの合図は W1 と同じ形にしてある（これも仮説）。
   守り（ファームが自分で守る）：
   - 窓のしるし・ID（C2/89）・今の地図の形（7F が 00）を確かめてから
   - 今の地図と違ってよいのは、項目 1〜7（03〜17）のうち今は FF の項目だけ（FF からビットを落とすだけ。消す必要がない）
   - 地図を消す（60 のあと 04）・保護を外す（60 のあと 40）・保護の窓（0A・02）は送らない
   - 書いたら地図を読み戻して 128 バイトを照合。違ったら止める */
static GbMapDiag md;
const GbMapDiag *gb_map_diag(void) { return &md; }
static void map_read(uint8_t *out, uint16_t len) {
    fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x77);
    fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x77);
    for (uint16_t i = 0; i < len; i++) out[i] = hal_gb_read(i);
    fw(0x0000, 0xF0);
}
static uint8_t write_map(uint32_t addr, const uint8_t *d, uint16_t len, uint16_t *mismatch) {
    if (!ws.active || ws.flash != 2) return MRP1_E_ORDER;
    ws.active = 0;
    fd.failAddr = 0xFFFFFFFFu; fd.ok = 0; fd.late = 0;
    for (uint8_t i = 0; i < 8; i++) fd.head[i] = 0;
    if (addr != 0 || len != MRP1_MAPW_LEN) return MRP1_E_ORDER;
    md.entry = 0xFF; md.rb[0] = md.rb[1] = md.rb[2] = 0xFF; md.polls = 0; md.npoll = 0;
    for (uint8_t i = 0; i < 8; i++) { md.poll[i] = 0; md.alt[i] = 0; }
    md.pre7F = md.pre104 = 0; md.f0 = 0;
    gbm_open();
    uint8_t rc = MRP1_OK;
    if (hal_gb_read(0x0120) != 0x21 || hal_gb_read(0x0125) != 0x87 || hal_gb_read(0x0126) != 0x78 || hal_gb_read(0x0127) != 0x5A)
        rc = MRP1_E_UNSUPPORTED;
    gbm_cmd(0x04); gbm_cmd(0x10);
    if (rc == MRP1_OK) {
        uint8_t mk = 0, dv = 0;
        (void)flashid_at(1, &mk, &dv);
        if (mk != 0xC2 || dv != 0x89) rc = MRP1_E_UNSUPPORTED;
    }
    uint8_t cur[MRP1_MAPW_LEN];
    uint8_t change = 0;
    if (rc == MRP1_OK) {
        gbm_cmd(0x11); W(0x2000, 1); gbm_cmd(0x10);   /* 命令（5555）は奇数のバンクで */
        map_read(cur, MRP1_MAPW_LEN);
        if (cur[0x7F] != 0x00) rc = MRP1_E_RANGE;      /* 地図の形がおかしい：書かない */
        for (uint8_t i = 0; i < MRP1_MAPW_LEN && rc == MRP1_OK; i++) {
            if (d[i] == cur[i]) continue;
            uint8_t e = (uint8_t)(i / 3);
            if (i < 3 || i >= 3 * 8) { rc = MRP1_E_RANGE; break; }          /* 項目 0（メニュー）と、項目のあと（10 バイト・終わり）は変えない */
            if (cur[e * 3] != 0xFF || cur[e * 3 + 1] != 0xFF || cur[e * 3 + 2] != 0xFF) { rc = MRP1_E_RANGE; break; }   /* 今は FF の項目だけ */
            if (md.entry == 0xFF) md.entry = e;
            change = 1;
        }
        if (rc != MRP1_OK) fd.failAddr = 0;
    }
    uint16_t bad = 0;
    if (rc == MRP1_OK && change) {
        int16_t k = MRP1_MAPW_LEN - 1;                 /* 書き始めの合図の位置（W1 と同じ：最後のバイトによっては位置を変える） */
        while (k >= 0 && d[k] == 0xF0) k--;
        if (k < 0) rc = MRP1_E_UNSUPPORTED;
        else {
            md.pre7F = hal_gb_read(0x007F); md.pre104 = hal_gb_read(0x0104);   /* 見るだけ：命令の直前の読み方の状態 */
            fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x60);
            fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0xE0);
            for (uint8_t i = 0; i < MRP1_MAPW_LEN; i++) if (i != k) fw(i, d[i]);
            fw((uint16_t)k, d[k]);
            fw((uint16_t)k, d[k]);
            uint16_t t;
            for (t = 0; t < 4000; t++) {               /* 書き終わりを待つ（W1 と同じ待ち方。最後は照合だけで決める） */
                uint8_t v = hal_gb_read((uint16_t)k);
                if (md.npoll < 8) { md.alt[md.npoll] = hal_gb_read(0x0104); md.poll[md.npoll++] = v; }   /* 見るだけの記録 */
                if (v == d[k]) break;
                if (v & 0x80) { fw(0x0000, 0xF0); md.f0++; if (hal_gb_read((uint16_t)k) == d[k]) break; }
                hal_delay_us(50);
            }
            md.polls = t;
            fw(0x0000, 0xF0); fw(0x0000, 0xF0);
            for (uint8_t t = 0; t <= 100; t++) {       /* 読み戻して照合。合わなければ 1 ms ずつ最大 100 回読み直す（読むだけ） */
                if (t) hal_delay_us(1000);
                map_read(cur, MRP1_MAPW_LEN);
                bad = 0;
                for (uint8_t i = 0; i < MRP1_MAPW_LEN; i++) if (cur[i] != d[i]) bad++;
                if (!bad) { if (t) fd.late++; break; }
            }
            for (uint8_t i = 0; i < 8; i++) fd.head[i] = cur[i];
            if (md.entry != 0xFF) for (uint8_t i = 0; i < 3; i++) md.rb[i] = cur[md.entry * 3 + i];   /* 変えた項目の読み戻し */
            if (bad) { rc = MRP1_E_VERIFY; fd.failAddr = 0; }
            else fd.ok = 1;
        }
    } else if (rc == MRP1_OK) fd.ok = 1;               /* もう同じ地図：書かずに済ませる */
    gbm_cmd(0x11);
    gbm_exit();
    *mismatch = bad;
    return rc;
}

/* ---- GB メモリ：地図の命令への答えを見る（読むだけ。2026-12-13 ステップ 1 の非破壊観測） ----
   書く・消す・保護を変える命令は送らない。送るのは、地図を読む命令（対照）と、地図の前置きだけ。
   前置きのあとは F0 で読む状態に戻す（F0 は 0000 への書き込みで、命令の番地 5555 ではないので、別の命令にはならない）。
   読み方は地図を読むとき（read_map）と同じ窓・条件。 */
static const uint16_t obs_at[8] = { 0x0000, 0x0001, 0x0002, 0x0003, 0x007F, 0x0104, 0x4000, 0x5555 };
static void obs_read(uint8_t *o) { for (uint8_t i = 0; i < 8; i++) o[i] = hal_gb_read(obs_at[i]); }
static const uint16_t obs_id[8] = { 0x0000, 0x0001, 0x0002, 0x0003, 0x4000, 0x4001, 0x4002, 0x5555 };
static void obs_read_id(uint8_t *o) { for (uint8_t i = 0; i < 8; i++) o[i] = hal_gb_read(obs_id[i]); }
static uint8_t observe_map(uint32_t addr, uint16_t len, uint8_t *out) {
    if (gb_cart.mapper != MRP1_GB_GBMEM) return MRP1_E_UNSUPPORTED;
    if (addr != 0 || (len != MRP1_MAPOBS_LEN && len != MRP1_MAPOBS2_LEN && len != MRP1_MAPOBS3_LEN && len != MRP1_MAPOBS4_LEN && len != MRP1_MAPOBS5_LEN)) return MRP1_E_RANGE;
    for (uint8_t i = 0; i < len; i++) out[i] = 0;
    gbm_open();
    uint8_t rc = MRP1_OK;
    if (len == MRP1_MAPOBS5_LEN) for (uint8_t i = 0; i < 32; i++) out[142 + i] = hal_gb_read((uint16_t)(0x0120 + i));   /* 版 5：窓を開けた直後の窓（読むだけ） */
    if (hal_gb_read(0x0120) != 0x21 || hal_gb_read(0x0125) != 0x87 || hal_gb_read(0x0126) != 0x78 || hal_gb_read(0x0127) != 0x5A)
        rc = MRP1_E_UNSUPPORTED;
    gbm_cmd(0x04); gbm_cmd(0x10);
    if (rc == MRP1_OK) {
        fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x90);
        uint8_t mk = hal_gb_read(0x0000), dv = hal_gb_read(0x0001);
        fw(0x0000, 0xF0);
        if (mk != 0xC2 || dv != 0x89) rc = MRP1_E_VERIFY;   /* 思ったフラッシュではない：命令は送らない */
    }
    if (rc == MRP1_OK) {
        obs_read(out + 0);                                         /* 段 0：ふだんの読み */
        fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x77);
        fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x77);
        obs_read(out + 8);                                         /* 段 1：地図を読む命令のあと（対照：読みが状態に追いつくか） */
        fw(0x0000, 0xF0);
        fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x60);
        obs_read(out + 16);                                        /* 段 2：地図の前置きだけを送ったあと */
        fw(0x0000, 0xF0); fw(0x0000, 0xF0);
        obs_read(out + 24);                                        /* 段 3：F0 で戻したあと */
        uint8_t same = 1;
        for (uint8_t i = 0; i < 8; i++) if (out[24 + i] != out[i]) same = 0;
        out[32] = same; out[33] = 1;
        if (len >= MRP1_MAPOBS2_LEN) {
            /* 版 2（ステップ 2）：前置きのあとに ID を読む命令（90）を送り、保護の状態を読む場所も読む。
               書く（E0）・消す（04）・保護を外す（40）・保護をかける（前置きのあと 20）は送らない。
               2 回の ID 読み（前と後）が同じなら、保護は変わっていない */
            if (len == MRP1_MAPOBS2_LEN) out[33] = 2;
            obs_read_id(out + 34);                                 /* ふだん */
            fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x90);
            obs_read_id(out + 42);                                 /* ID 読み（対照） */
            fw(0x0000, 0xF0);
            fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x60);
            fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x90);
            obs_read_id(out + 50);                                 /* 前置きのあとの ID 読み */
            fw(0x0000, 0xF0); fw(0x0000, 0xF0);
            obs_read_id(out + 58);                                 /* F0 で戻したあと */
            fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x90);
            obs_read_id(out + 66);                                 /* もう一度 ID 読み（保護が変わっていないか） */
            fw(0x0000, 0xF0);
            uint8_t s6 = 1, s7 = 1;
            for (uint8_t i = 0; i < 8; i++) { if (out[58 + i] != out[34 + i]) s6 = 0; if (out[66 + i] != out[42 + i]) s7 = 0; }
            out[74] = s6; out[75] = s7;
        }
        if (len >= MRP1_MAPOBS3_LEN) {
            /* 版 3（観測 3）：ID 読みを、命令の番地 5555 が届くバンクを変えて送る。読むだけ（ID 読みと F0 だけ）。
               バンク 1（今まで）なら 5555 はフラッシュの 5555。バンク 2 なら 9555（A14 が 0、A15 が 1）になる */
            out[33] = (len == MRP1_MAPOBS3_LEN) ? 3 : (len == MRP1_MAPOBS4_LEN) ? 4 : 5;
            static const uint8_t bk[3] = { 1, 2, 1 };
            for (uint8_t n = 0; n < 3; n++) {
                gbm_bank(bk[n]);
                fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x90);
                obs_read_id(out + 76 + n * 8);
                fw(0x0000, 0xF0);
            }
            gbm_bank(1);
            uint8_t s = 1;
            for (uint8_t i = 0; i < 8; i++) if (out[76 + i] != out[92 + i]) s = 0;
            out[100] = s;
        }
        if (len >= MRP1_MAPOBS4_LEN) {
            /* 版 4（観測 4）：前置きの並びを 1 点ずつ変えて、そのあと ID 読みだけを送る（危なさの低い順）。
               書く・消す・保護を変える命令は送らない。窓の保護の命令（0A・02）も送らない */
            for (uint8_t v = 0; v < 4; v++) {
                if (v == 0) {                                  /* 1：前置きを 2 回続けて */
                    fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x60);
                    fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x60);
                } else if (v == 1) {                           /* 4：前置きのあと 5 ms 待つ */
                    fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x60);
                    for (uint8_t w = 0; w < 5; w++) hal_delay_us(1000);
                } else if (v == 2) {                           /* 3：前置きの前に、窓の「全体を見せる」をもう一度 */
                    gbm_cmd(0x04);
                    fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x60);
                } else {                                       /* 2：前置きを 2AAA に送る */
                    fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x2AAA, 0x60);
                }
                fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x90);
                obs_read_id(out + 101 + v * 8);
                fw(0x0000, 0xF0); fw(0x0000, 0xF0);
            }
            fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x90);
            obs_read_id(out + 133);                            /* 最後の対照の ID 読み */
            fw(0x0000, 0xF0);
            uint8_t s4 = 1;
            for (uint8_t i = 0; i < 8; i++) if (out[133 + i] != out[42 + i]) s4 = 0;
            out[141] = s4;
        }
    }
    gbm_cmd(0x11);
    gbm_exit();
    if (rc == MRP1_OK && len == MRP1_MAPOBS5_LEN) {   /* 版 5：観測が全部終わってから、窓を開け直した直後の窓（読むだけ）。読んだら閉じる */
        gbm_open();
        for (uint8_t i = 0; i < 32; i++) out[174 + i] = hal_gb_read((uint16_t)(0x0120 + i));
        gbm_cmd(0x08);
        hal_gb_idle();
    }
    return rc;
}

/* ---- GB メモリ：窓の /WP の手順を送って、読むだけで観測する（2026-12-13 リコの決定） ----
   手順は nocash の報告（仮説としてのみ）：窓に 0125←62・0126←04 を書いて 0A、続けて 02。
   これは窓（カートのしくみ）への命令で、フラッシュに書く・消す・保護を変える命令ではない。フラッシュの命令は ID 読み・前置き・地図を読む命令・F0 だけ。
   /WP を元に戻す命令は分かっていないので送らない。電源を切れば戻る見込み（未確認）。 */
static uint8_t observe_wp(uint32_t addr, uint16_t len, uint8_t *out) {
    if (gb_cart.mapper != MRP1_GB_GBMEM) return MRP1_E_UNSUPPORTED;
#ifdef MR_POCHI
    return MRP1_E_UNSUPPORTED;
#endif
    if (addr != 0 || len != MRP1_WPOBS_LEN) return MRP1_E_RANGE;
    for (uint8_t i = 0; i < len; i++) out[i] = 0;
    gbm_open();
    for (uint8_t i = 0; i < 32; i++) out[i] = hal_gb_read((uint16_t)(0x0120 + i));          /* 窓（前） */
    if (out[0] != 0x21 || out[5] != 0x87 || out[6] != 0x78 || out[7] != 0x5A) { gbm_cmd(0x08); hal_gb_idle(); return MRP1_E_UNSUPPORTED; }
    gbm_cmd(0x04); gbm_cmd(0x10);
    fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x90);
    obs_read_id(out + 32);                                                                  /* ID 読み（/WP の前、対照） */
    fw(0x0000, 0xF0);
    if (out[32] != 0xC2 || out[33] != 0x89) { gbm_cmd(0x11); gbm_exit(); return MRP1_E_VERIFY; }   /* 思ったフラッシュではない：窓の手順は送らない */
    gbm_cmd(0x11);
    W(0x0125, 0x62); W(0x0126, 0x04); gbm_cmd(0x0A);                                       /* /WP の手順 1（仮説） */
    gbm_cmd(0x02);                                                                          /* /WP の手順 2（仮説） */
    for (uint8_t i = 0; i < 32; i++) out[40 + i] = hal_gb_read((uint16_t)(0x0120 + i));    /* 窓（/WP のあと） */
    gbm_cmd(0x10);
    fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x90);
    obs_read_id(out + 72);                                                                  /* ID 読み（/WP のあと） */
    fw(0x0000, 0xF0);
    fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x60);
    fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x90);
    obs_read_id(out + 80);                                                                  /* 前置きのあとの ID 読み（/WP のあと） */
    fw(0x0000, 0xF0); fw(0x0000, 0xF0);
    fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x77);
    fw(0x5555, 0xAA); fw(0x2AAA, 0x55); fw(0x5555, 0x77);
    obs_read(out + 88);                                                                     /* 地図を読む命令のあと（/WP のあと） */
    fw(0x0000, 0xF0);
    gbm_cmd(0x11);
    gbm_exit();
    gbm_open();
    for (uint8_t i = 0; i < 32; i++) out[96 + i] = hal_gb_read((uint16_t)(0x0120 + i));    /* 窓（閉じて開け直したあと） */
    gbm_cmd(0x08);
    hal_gb_idle();
    out[128] = 1;
    return MRP1_OK;
}

uint8_t gb_begin(uint8_t space, uint8_t mode, uint32_t total) {
    uint8_t rc = need_cart(); if (rc) return rc;
    if (mode == MRP1_MODE_READ) return MRP1_OK;   /* 読むのに準備は要らない */
    if (mode != MRP1_MODE_WRITE) return MRP1_E_FORMAT;
    if (space == MRP1_SPACE_FLASH) return MRP1_E_FORMAT;       /* フラッシュは 10 バイトの BEGIN（gb_begin_flash）で */
    if (space == MRP1_SPACE_MAPW) {                             /* 地図に足す（W2） */
        ws.active = 0;
        if (gb_cart.mapper != MRP1_GB_GBMEM) return MRP1_E_UNSUPPORTED;
#ifdef MR_POCHI
        return MRP1_E_UNSUPPORTED;   /* ポチは 1 回に 64 バイトしか受け取れず、128 バイトを 1 度に書けない */
#endif
        if (total != MRP1_MAPW_LEN) return MRP1_E_RANGE;
        ws.active = 1; ws.flash = 2; ws.next = 0; ws.total = total; ws.mism = 0;
        return MRP1_OK;
    }
    if (space != MRP1_SPACE_SAVE) return MRP1_E_UNSUPPORTED;   /* ROM と時計は書かない（時計は第 3 段） */
    if (gb_cart.saveSize == 0) return MRP1_E_UNSUPPORTED;
    if (gb_cart.mapper == MRP1_GB_TAMA5 || gb_cart.mapper == MRP1_GB_HUC1
        || gb_cart.mapper == MRP1_GB_MMM01 || gb_cart.mapper == MRP1_GB_GBMEM)
        return MRP1_E_UNSUPPORTED;   /* たまごっち・HuC1・MMM01・GB メモリのセーブは、まだ書かない */
    if (total != gb_cart.saveSize) return MRP1_E_RANGE;
    ws.active = 1; ws.flash = 0; ws.next = 0; ws.total = total; ws.mism = 0;
#ifndef MR_POCHI
    if (gb_cart.mapper == MRP1_GB_MBC7) { for (uint16_t i = 0; i < 256; i++) ee_buf[i] = 0xFF; }
    else sram_open();
    if (gb_cart.mapper == MRP1_GB_HUC3) W(0x0000, 0x0A);   /* HuC3：書くときだけ「RAM 読み書き」（0xA）。時計（0xB〜0xD）・赤外線（0xE）は選ばない */
#else
    sram_open();
    if (gb_cart.mapper == MRP1_GB_HUC3) W(0x0000, 0x0A);
    if (gb_cart.mapper == MRP1_GB_MBC7) {
        ee_half = 0;
        ee_simple(0x0C0);           /* EWEN */
        ee_simple(0x080);           /* ERAL */
        ee_ok = ee_wait();
    }
#endif
    return MRP1_OK;
}

uint8_t gb_write(uint8_t space, uint32_t addr, const uint8_t *data, uint16_t len, uint16_t *mismatch) {
    *mismatch = 0;
    if (space == MRP1_SPACE_FLASH) return write_flash(addr, data, len, mismatch);
    if (space == MRP1_SPACE_MAPW) return write_map(addr, data, len, mismatch);
    if (space != MRP1_SPACE_SAVE) return MRP1_E_UNSUPPORTED;
    if (!ws.active || ws.flash) return MRP1_E_ORDER;
    if (addr != ws.next) return MRP1_E_ORDER;
    if (len > ws.total - addr) return MRP1_E_RANGE;
    uint16_t bad = 0;
    if (gb_cart.mapper == MRP1_GB_MBC7) {
#ifndef MR_POCHI
        for (uint16_t i = 0; i < len; i++) ee_buf[addr + i] = data[i];   /* COMMIT でまとめて書く */
#else
        for (uint16_t i = 0; i < len; i++) {
            uint32_t a = addr + i;
            if (!(a & 1)) { ee_lo = data[i]; ee_half = 1; continue; }
            uint16_t w = (uint16_t)(ee_lo | (uint16_t)data[i] << 8);
            ee_half = 0;
            if (ee_ok) ee_ok = ee_write_word((uint8_t)(a >> 1), w);
            uint16_t v = ee_read_word((uint8_t)(a >> 1));
            if ((uint8_t)v != ee_lo) bad++;
            if ((uint8_t)(v >> 8) != data[i]) bad++;
        }
#endif
    } else {
        int cur = -1;
        for (uint16_t i = 0; i < len; i++) {
            uint8_t b; uint16_t a = sram_addr(addr + i, &b);
            if (b != cur) { sram_bank(b); cur = b; }
            hal_gb_write_ram(a, data[i]);
            uint8_t back = hal_gb_read_ram(a);
            uint8_t mask = gb_cart.mapper == MRP1_GB_MBC2 ? 0x0F : 0xFF;
            if ((back & mask) != (data[i] & mask)) bad++;
        }
    }
    ws.next += len;
    ws.mism = (uint16_t)(ws.mism + bad);
    *mismatch = bad;
    return bad ? MRP1_E_VERIFY : MRP1_OK;
}

uint8_t gb_commit(uint16_t *mismatch) {
    *mismatch = 0;
    if (!ws.active) return MRP1_E_ORDER;
    if (ws.next != ws.total) { gb_abort(); return MRP1_E_ORDER; }
    if (ws.flash) { ws.active = 0; ws.flash = 0; return MRP1_OK; }   /* ページごとに読み戻して比べ済み */
    uint16_t bad = ws.mism;
#ifdef MR_POCHI
    if (gb_cart.mapper == MRP1_GB_MBC7) {
        ee_simple(0x000);                       /* EWDS */
        if (!ee_ok && bad == 0) bad = 1;
    }
#else
    if (gb_cart.mapper == MRP1_GB_MBC7) {
        sram_open();
        ee_simple(0x0C0);                       /* EWEN */
        ee_simple(0x080);                       /* ERAL：全部を FFFF に */
        uint8_t ok = ee_wait();
        for (uint8_t w = 0; ok && w < 128; w++)
            ok = ee_write_word(w, (uint16_t)(ee_buf[2 * w] | (uint16_t)ee_buf[2 * w + 1] << 8));
        ee_simple(0x000);                       /* EWDS */
        bad = 0;
        for (uint8_t w = 0; w < 128; w++) {     /* 全部読み直して照合 */
            uint16_t v = ee_read_word(w);
            if ((uint8_t)v != ee_buf[2 * w]) bad++;
            if ((uint8_t)(v >> 8) != ee_buf[2 * w + 1]) bad++;
        }
        if (!ok && bad == 0) bad = 1;           /* 書き込みが終わらなかった */
    }
#endif
    sram_close();
    ws.active = 0;
    *mismatch = bad;
    return bad ? MRP1_E_VERIFY : MRP1_OK;
}

void gb_abort(void) {
    ws.active = 0; ws.flash = 0;
    /* 見分けた結果、まだ対応していないカート（MBC6・カメラなど）と TAMA5 には何も書かない */
    if (gb_cart.valid && (gb_cart.mapper == MRP1_GB_UNSUPPORTED || gb_cart.mapper == MRP1_GB_TAMA5)) { hal_gb_idle(); return; }
    uint8_t m = gb_cart.valid ? gb_cart.mapper : MRP1_GB_UNSUPPORTED;
    if (m == MRP1_GB_MBC7) ee_out(0x00);
    W(0x0000, 0x00);
    switch (m) {
    case MRP1_GB_MBC1: case MRP1_GB_MBC1M: case MRP1_GB_MMM01: W(0x6000, 0x00); W(0x4000, 0x00); W(0x2000, 0x01); break;
    case MRP1_GB_MBC2: W(0x2100, 0x01); break;
    case MRP1_GB_MBC3: case MRP1_GB_MBC30: W(0x4000, 0x00); W(0x2000, 0x01); break;
    case MRP1_GB_MBC5: W(0x4000, 0x00); W(0x3000, 0x00); W(0x2000, 0x01); break;
    case MRP1_GB_MBC7: case MRP1_GB_HUC1: case MRP1_GB_HUC3: W(0x4000, 0x00); W(0x2000, 0x01); break;
    default: break;
    }
    hal_gb_idle();
}

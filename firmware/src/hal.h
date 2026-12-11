/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 KuroiLoliko (MusashiGBProject)
 * MusashiRipper: MusashiGB の吸い出し機ファームウェア */
/* hal.h — ハードウェア層。基板（リーダー）ごとにこの関数を用意する。
 *   board_cheapdumperjp.c：CheapDumperJP 基板（Arduino Mega 2560）
 *   board_gbxcart13.c    ：GBxCart RW v1.3（ATmega8515L、チビ）
 *   test/fake_cart.c     ：PC 上のテスト用の偽のカート
 * カート層（gb.c）と通信層（mrp1.c）は、この関数だけを使う。
 */
#ifndef MR_HAL_H
#define MR_HAL_H
#include <stdint.h>

/* --- ゲームボーイのスロット --- */
/* カートの電圧。on=1：GB の電圧（5 V）、on=0：安全な電圧（3.3 V）。
   通信層は、PC から GB を選ばれたときだけ 1 にして、終わったら 0 に戻す。
   電圧を切り替えられない基板（CheapDumperJP は 5 V だけ）は、何もしない。 */
void    hal_gb_power(int on);
/* カートの /RES を少しのあいだ LOW にして戻す。本物のゲームボーイが電源を入れるたびにすることと同じ。
   MBC のレジスタが、電源を入れたときの状態に戻る（セーブは消えない）。 */
void    hal_gb_reset(void);
/* カートの CLK（ゲームボーイの PHI、約 1 MHz）を n 回動かす。終わったら LOW に戻す。
   CLK のつながっていない基板は、同じくらいの時間だけ待つ。 */
void    hal_gb_clock(uint16_t n);
void    hal_gb_idle(void);                       /* /RD・/WR・/CS を HIGH、データ線を入力に */
uint8_t hal_gb_read(uint16_t addr);              /* /CS HIGH のまま /RD を下げて読む（0000-7FFF） */
void    hal_gb_write(uint16_t addr, uint8_t v);  /* /CS HIGH のまま /WR を下げて書く（MBC のレジスタ） */
uint8_t hal_gb_read_ram(uint16_t addr);          /* /CS を下げて読む（A000-BFFF：SRAM・時計・MBC7） */
void    hal_gb_write_ram(uint16_t addr, uint8_t v);

/* --- そのほか --- */
uint32_t hal_millis(void);
void     hal_delay_us(uint16_t us);
void     hal_led(int on);
void     hal_uart_write(const uint8_t *p, uint16_t n);
uint8_t  hal_board_id(void);
uint8_t  hal_systems(void);   /* 対応する機種のビット（1 << MRP1_SYS_*） */

#endif

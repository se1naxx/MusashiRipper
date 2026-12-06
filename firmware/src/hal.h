/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 KuroiLoliko (MusashiGBProject)
 * MusashiRipper: MusashiGB の吸い出し機ファームウェア */
/* hal.h — ハードウェア層。基板（リーダー）ごとにこの関数を用意する。
 *   board_cheapdumperjp.c：CheapDumperJP 基板（Arduino Mega 2560）
 *   test/fake_cart.c     ：PC 上のテスト用の偽のカート
 * カート層（gb.c）と通信層（mrp1.c）は、この関数だけを使う。
 */
#ifndef MR_HAL_H
#define MR_HAL_H
#include <stdint.h>

/* --- ゲームボーイのスロット --- */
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

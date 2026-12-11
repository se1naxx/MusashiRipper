/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 KuroiLoliko (MusashiGBProject)
 * MusashiRipper: MusashiGB の吸い出し機ファームウェア */
/* board_cheapdumperjp.c — CheapDumperJP 基板（Arduino Mega 2560 Pro Mini、16 MHz）のハードウェア層と main
 *
 * ピンの配線は、CheapDumperJP の回路図（hardware/main.kicad_pcb）から読んだもの。
 * 回路図：CC BY 4.0、元の設計 sanni（cartreader）、改造 PepperCat（CheapDumperJP）。
 *
 *   GB スロット（J4）   Mega    ポート
 *   A0-A7               A0-A7   PF0-PF7
 *   A8-A15              A8-A15  PK0-PK7
 *   D0-D7               D37-D30 PC0-PC7
 *   CLK                 D16     PH1
 *   /RES                D17     PH0
 *   /CS（SRAM）         D6      PH3
 *   音声（VIN）         D7      PH4   （使わない、入力のまま）
 *   /WR                 D8      PH5
 *   /RD                 D9      PH6
 *   ランプ D1           D38     PD7   （LOW で光る）
 *
 * avr-libc だけを使う（Arduino のライブラリは使わない）。USART0 は MRP1_BAUD（500,000 baud、U2X、UBRR=3、誤差 0%）。
 */
#ifndef F_CPU
#define F_CPU 16000000UL
#endif
#include <avr/io.h>
#include <avr/interrupt.h>
#include <util/delay.h>
#include "hal.h"
#include "mrp1.h"
#include "mrp1_defs.h"

#define PIN_RES PH0
#define PIN_CLK PH1
#define PIN_CS  PH3
#define PIN_AUD PH4
#define PIN_WR  PH5
#define PIN_RD  PH6

/* ------------------------------------------------------------------ 時計（Timer0、1 ms） */

static volatile uint32_t ms;
ISR(TIMER0_COMPA_vect) { ms++; }

uint32_t hal_millis(void) {
    uint32_t v;
    uint8_t s = SREG; cli(); v = ms; SREG = s;
    return v;
}
void hal_delay_us(uint16_t us) { while (us--) _delay_us(1); }

/* ------------------------------------------------------------------ USART0 */

#define RXQ 512u
static volatile uint8_t rxq[RXQ];
static volatile uint16_t rxHead, rxTail;

ISR(USART0_RX_vect) {
    uint8_t b = UDR0;
    uint16_t n = (uint16_t)((rxHead + 1) % RXQ);
    if (n != rxTail) { rxq[rxHead] = b; rxHead = n; }   /* あふれたら捨てる（PC が送り直す） */
}

static int uart_get(uint8_t *b) {
    if (rxHead == rxTail) return 0;
    *b = rxq[rxTail];
    rxTail = (uint16_t)((rxTail + 1) % RXQ);
    return 1;
}

void hal_uart_write(const uint8_t *p, uint16_t n) {
    while (n--) {
        while (!(UCSR0A & (1 << UDRE0))) {}
        UDR0 = *p++;
    }
}

/* ------------------------------------------------------------------ ゲームボーイのスロット */

#define BUS_WAIT() __builtin_avr_delay_cycles(8)   /* 0.5 µs：遅い ROM でも間に合う */

static void addr_out(uint16_t a) { PORTF = (uint8_t)a; PORTK = (uint8_t)(a >> 8); }
static void data_in(void) { DDRC = 0x00; PORTC = 0xFF; }   /* 浮いたら 0xFF（プルアップ） */

void hal_gb_idle(void) {
    PORTH |= (1 << PIN_RD) | (1 << PIN_WR) | (1 << PIN_CS) | (1 << PIN_RES);
    PORTH &= (uint8_t)~(1 << PIN_CLK);
    data_in();
}

void hal_gb_reset(void) {
    hal_gb_idle();
    PORTH &= (uint8_t)~(1 << PIN_RES);
    for (uint8_t i = 0; i < 20; i++) _delay_ms(1);   /* 20 ms LOW */
    PORTH |= (1 << PIN_RES);
    for (uint8_t i = 0; i < 20; i++) _delay_ms(1);   /* 落ち着くまで */
}

void hal_gb_clock(uint16_t n) {   /* 16 MHz：HIGH 8 クロック・LOW 8 クロック = 約 1 MHz */
    while (n--) {
        PORTH |= (1 << PIN_CLK);
        __builtin_avr_delay_cycles(6);
        PORTH &= (uint8_t)~(1 << PIN_CLK);
        __builtin_avr_delay_cycles(4);
    }
}

void hal_gb_power(int on) { (void)on; }   /* この基板は 5 V だけ（切り替えられない） */

uint8_t hal_gb_read(uint16_t a) {
    addr_out(a);
    PORTH &= (uint8_t)~(1 << PIN_RD);
    BUS_WAIT();
    uint8_t v = PINC;
    PORTH |= (1 << PIN_RD);
    return v;
}

void hal_gb_write(uint16_t a, uint8_t v) {
    addr_out(a);
    DDRC = 0xFF; PORTC = v;
    PORTH &= (uint8_t)~(1 << PIN_WR);
    BUS_WAIT();
    PORTH |= (1 << PIN_WR);
    data_in();
}

uint8_t hal_gb_read_ram(uint16_t a) {
    addr_out(a);
    PORTH &= (uint8_t)~(1 << PIN_CS);
    PORTH &= (uint8_t)~(1 << PIN_RD);
    BUS_WAIT();
    uint8_t v = PINC;
    PORTH |= (1 << PIN_RD);
    PORTH |= (1 << PIN_CS);
    return v;
}

void hal_gb_write_ram(uint16_t a, uint8_t v) {
    addr_out(a);
    DDRC = 0xFF; PORTC = v;
    PORTH &= (uint8_t)~(1 << PIN_CS);
    PORTH &= (uint8_t)~(1 << PIN_WR);
    BUS_WAIT();
    PORTH |= (1 << PIN_WR);
    PORTH |= (1 << PIN_CS);
    data_in();
}

/* ------------------------------------------------------------------ そのほか */

void hal_led(int on) { if (on) PORTD &= (uint8_t)~(1 << PD7); else PORTD |= (1 << PD7); }
uint8_t hal_board_id(void) { return MRP1_BOARD_CHEAPDUMPERJP; }
uint8_t hal_systems(void) { return (uint8_t)(1u << MRP1_SYS_GB); }   /* FC・SFC・MD・MSX は、足したらここに */

static void board_init(void) {
    /* アドレス：出力 */
    DDRF = 0xFF; DDRK = 0xFF; PORTF = 0; PORTK = 0;
    /* 制御線：/RES・/CS・/WR・/RD は HIGH、CLK は LOW、音声は入力 */
    PORTH = (uint8_t)((1 << PIN_RES) | (1 << PIN_CS) | (1 << PIN_WR) | (1 << PIN_RD));
    DDRH = (uint8_t)((1 << PIN_RES) | (1 << PIN_CLK) | (1 << PIN_CS) | (1 << PIN_WR) | (1 << PIN_RD));
    data_in();
    /* ランプ：出力、消す */
    DDRD |= (1 << PD7); PORTD |= (1 << PD7);
    /* Timer0：CTC、64 分周、250 回で 1 ms */
    TCCR0A = (1 << WGM01); TCCR0B = (1 << CS01) | (1 << CS00); OCR0A = 249; TIMSK0 = (1 << OCIE0A);
    /* USART0：MRP1_BAUD、8N1 */
    UCSR0A = (1 << U2X0); UBRR0 = (uint16_t)(F_CPU / 8UL / MRP1_BAUD - 1UL);
    UCSR0C = (1 << UCSZ01) | (1 << UCSZ00);
    UCSR0B = (1 << RXEN0) | (1 << TXEN0) | (1 << RXCIE0);
}

int main(void) {
    board_init();
    mrp1_init();
    sei();
    hal_led(1); _delay_ms(100); hal_led(0);   /* 起動の合図 */
    for (;;) {
        uint8_t b;
        while (uart_get(&b)) mrp1_feed(b, hal_millis());
        mrp1_tick(hal_millis());
    }
}

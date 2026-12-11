/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 KuroiLoliko (MusashiGBProject)
 * MusashiRipper: MusashiGB の吸い出し機ファームウェア */
/* board_gbxcart13.c — GBxCart RW v1.3（ATmega8515L）のハードウェア層と main。ムサシリッパー・チビ用。
 *
 * ★ まだ本体で試していない下書き。「仮」と書いた値は、本体が届いたら測って直す。
 * ★ GB 専用。チビを書き込んだ本体に GBA のカートを挿さないこと（5 V がかかって壊れるおそれ）。
 *
 * ピンの配線は、公開されている v1.3 の基板データ（KiCad）のつながりから読んだもの
 * （insideGadgets の v1.3 を元にした作り直し版。ファームウェアのコードは見ていない）。
 *
 *   信号                 ATmega8515 の足   ポート
 *   A0-A7                1-8               PB0-PB7（PB5-7 は書き込み口と兼用）
 *   A8-A15               39-32             PA0-PA7
 *   D0-D7                21-28             PC0-PC7
 *   USB 変換チップ        10-11             PD0（RXD）・PD1（TXD）
 *   電圧の切り替え        12                PD2（VSEL：下の GBX13_VSEL_5V を見る）
 *   ランプ（通信）        13                PD3（HIGH で光る）
 *   /CS（SRAM）          14                PD4
 *   /RD                  15                PD5
 *   /WR                  16                PD6
 *   ランプ（5 V）         17                PD7（HIGH で光る）
 *   ランプ（3.3 V）       31                PE0（HIGH で光る）
 *   音声（VIN）          30                PE1（使わない、入力のまま）
 *   /RES                 29                PE2
 *   CLK（PHI）           —                 つながっていない
 *
 * マイコン自身も、切り替えた電圧（VCC）で動く。
 * avr-libc だけを使う。RAM が 512 バイトなので、通信層は MR_CHIBI で作る。
 */
#ifndef F_CPU
#define F_CPU 8000000UL      /* 仮：水晶の周波数は本体で確かめる（8 MHz の倍数であること） */
#endif
#ifndef GBX13_VSEL_5V
#define GBX13_VSEL_5V 1      /* 仮：PD2 をこの値（1 = HIGH）にすると 5 V。テスターで測って確かめる */
#endif
#include "mrp1_defs.h"
#ifndef GBX13_BAUD
#define GBX13_BAUD MRP1_BAUD /* 通信の速さ（MRP1 の決まり：500,000） */
#endif
#ifndef MR_CHIBI
#error "GBxCart RW v1.3 は RAM が 512 バイト：-DMR_CHIBI で作ること"
#endif
#if (F_CPU % (8UL * GBX13_BAUD)) != 0
#error "F_CPU は 8 x GBX13_BAUD の倍数にする（誤差 0% で通信するため）"
#endif

#include <avr/io.h>
#include <avr/interrupt.h>
#include <util/delay.h>
#include "hal.h"
#include "mrp1.h"
#include "mrp1_defs.h"

#define PIN_VSEL PD2
#define PIN_ACT  PD3
#define PIN_CS   PD4
#define PIN_RD   PD5
#define PIN_WR   PD6
#define PIN_L5V  PD7
#define PIN_L3V  PE0
#define PIN_AUD  PE1
#define PIN_RES  PE2

/* ------------------------------------------------------------------ 時計（Timer0、1 ms） */

static volatile uint32_t ms;
ISR(TIMER0_COMP_vect) { ms++; }

uint32_t hal_millis(void) {
    uint32_t v;
    uint8_t s = SREG; cli(); v = ms; SREG = s;
    return v;
}
void hal_delay_us(uint16_t us) { while (us--) _delay_us(1); }

/* ------------------------------------------------------------------ USART（RAM が少ないので受け取り待ちは 32 バイト） */

#define RXQ 32u
static volatile uint8_t rxq[RXQ];
static volatile uint8_t rxHead, rxTail;

ISR(USART_RX_vect) {
    uint8_t b = UDR;
    uint8_t n = (uint8_t)((rxHead + 1u) % RXQ);
    if (n != rxTail) { rxq[rxHead] = b; rxHead = n; }   /* あふれたら捨てる（PC が送り直す） */
}

static int uart_get(uint8_t *b) {
    if (rxHead == rxTail) return 0;
    *b = rxq[rxTail];
    rxTail = (uint8_t)((rxTail + 1u) % RXQ);
    return 1;
}

void hal_uart_write(const uint8_t *p, uint16_t n) {
    while (n--) {
        while (!(UCSRA & (1 << UDRE))) {}
        UDR = *p++;
    }
}

/* ------------------------------------------------------------------ ゲームボーイのスロット */

#define BUS_WAIT() __builtin_avr_delay_cycles(F_CPU / 2000000UL)   /* 0.5 µs */

static void addr_out(uint16_t a) { PORTB = (uint8_t)a; PORTA = (uint8_t)(a >> 8); }
static void data_in(void) { DDRC = 0x00; PORTC = 0xFF; }

void hal_gb_idle(void) {
    PORTD |= (1 << PIN_RD) | (1 << PIN_WR) | (1 << PIN_CS);
    PORTE |= (1 << PIN_RES);
    data_in();
}

static void vsel(int five) {
    if ((five ? 1 : 0) == GBX13_VSEL_5V) PORTD |= (1 << PIN_VSEL);
    else PORTD &= (uint8_t)~(1 << PIN_VSEL);
}

void hal_gb_reset(void) {
    hal_gb_idle();
    PORTE &= (uint8_t)~(1 << PIN_RES);
    for (uint8_t i = 0; i < 20; i++) _delay_ms(1);   /* 20 ms LOW */
    PORTE |= (1 << PIN_RES);
    for (uint8_t i = 0; i < 20; i++) _delay_ms(1);   /* 落ち着くまで */
}

void hal_gb_clock(uint16_t n) { hal_delay_us(n); }   /* CLK はつながっていない：時間だけ待つ */

void hal_gb_power(int on) {
    hal_gb_idle();
    vsel(on);
    if (on) { PORTD |= (1 << PIN_L5V); PORTE &= (uint8_t)~(1 << PIN_L3V); _delay_ms(20); }   /* 電圧が落ち着くまで */
    else    { PORTD &= (uint8_t)~(1 << PIN_L5V); PORTE |= (1 << PIN_L3V); _delay_ms(5); }
}

uint8_t hal_gb_read(uint16_t a) {
    addr_out(a);
    PORTD &= (uint8_t)~(1 << PIN_RD);
    BUS_WAIT();
    uint8_t v = PINC;
    PORTD |= (1 << PIN_RD);
    return v;
}

void hal_gb_write(uint16_t a, uint8_t v) {
    addr_out(a);
    DDRC = 0xFF; PORTC = v;
    PORTD &= (uint8_t)~(1 << PIN_WR);
    BUS_WAIT();
    PORTD |= (1 << PIN_WR);
    data_in();
}

uint8_t hal_gb_read_ram(uint16_t a) {
    addr_out(a);
    PORTD &= (uint8_t)~(1 << PIN_CS);
    PORTD &= (uint8_t)~(1 << PIN_RD);
    BUS_WAIT();
    uint8_t v = PINC;
    PORTD |= (1 << PIN_RD);
    PORTD |= (1 << PIN_CS);
    return v;
}

void hal_gb_write_ram(uint16_t a, uint8_t v) {
    addr_out(a);
    DDRC = 0xFF; PORTC = v;
    PORTD &= (uint8_t)~(1 << PIN_CS);
    PORTD &= (uint8_t)~(1 << PIN_WR);
    BUS_WAIT();
    PORTD |= (1 << PIN_WR);
    PORTD |= (1 << PIN_CS);
    data_in();
}

/* ------------------------------------------------------------------ そのほか */

void hal_led(int on) { if (on) PORTD |= (1 << PIN_ACT); else PORTD &= (uint8_t)~(1 << PIN_ACT); }
uint8_t hal_board_id(void) { return MRP1_BOARD_GBXCART13; }
uint8_t hal_systems(void) { return (uint8_t)(1u << MRP1_SYS_GB); }   /* GB だけ。GBA は扱わない */

static void board_init(void) {
    /* いちばん先に：電圧を 3.3 V の側にする（基板の引き下げ抵抗で、起動中も 3.3 V のはず：仮） */
    vsel(0);
    DDRD |= (1 << PIN_VSEL);
    /* アドレス：出力 */
    DDRB = 0xFF; DDRA = 0xFF; PORTB = 0; PORTA = 0;
    /* 制御線：/CS・/RD・/WR・/RES は HIGH。音声は入力 */
    PORTD |= (1 << PIN_CS) | (1 << PIN_RD) | (1 << PIN_WR);
    DDRD  |= (1 << PIN_CS) | (1 << PIN_RD) | (1 << PIN_WR) | (1 << PIN_ACT) | (1 << PIN_L5V);
    PORTE |= (1 << PIN_RES);
    DDRE  = (uint8_t)((DDRE | (1 << PIN_RES) | (1 << PIN_L3V)) & ~(1 << PIN_AUD));
    data_in();
    /* Timer0：CTC、64 分周で 1 ms */
    OCR0 = (uint8_t)(F_CPU / 64UL / 1000UL - 1UL);
    TCCR0 = (1 << WGM01) | (1 << CS01) | (1 << CS00);
    TIMSK |= (1 << OCIE0);
    /* USART：8N1、U2X で誤差 0% */
    UBRRH = (uint8_t)((F_CPU / 8UL / GBX13_BAUD - 1UL) >> 8);
    UBRRL = (uint8_t)(F_CPU / 8UL / GBX13_BAUD - 1UL);
    UCSRA = (1 << U2X);
    UCSRC = (1 << URSEL) | (1 << UCSZ1) | (1 << UCSZ0);
    UCSRB = (1 << RXEN) | (1 << TXEN) | (1 << RXCIE);
}

int main(void) {
    board_init();
    mrp1_init();   /* ここでも 3.3 V にして、3.3 V のランプをつける */
    sei();
    hal_led(1); _delay_ms(100); hal_led(0);   /* 起動の合図 */
    for (;;) {
        uint8_t b;
        while (uart_get(&b)) mrp1_feed(b, hal_millis());
        mrp1_tick(hal_millis());
    }
}

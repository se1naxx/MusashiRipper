/* SPDX-License-Identifier: MIT
 * avr_stub — PC で基板ファイルの「書き間違い」だけを調べるための、にせの avr-libc。
 * レジスタは変数、ビットの番号はでたらめ。実機の動きは何も確かめない。 */
#ifndef AVR_STUB_IO_H
#define AVR_STUB_IO_H
#include <stdint.h>
#define R8(n) extern volatile uint8_t n;
#define R16(n) extern volatile uint16_t n;
/* ATmega2560（CheapDumperJP） */
R8(PORTF) R8(DDRF) R8(PORTK) R8(DDRK) R8(PORTH) R8(DDRH) R8(TCCR0A) R8(TCCR0B) R8(OCR0A) R8(TIMSK0)
R8(UCSR0A) R8(UCSR0B) R8(UCSR0C) R8(UDR0) R16(UBRR0)
/* ATmega8515（GBxCart RW v1.3） */
R8(PORTA) R8(DDRA) R8(PORTB) R8(DDRB) R8(PORTE) R8(DDRE) R8(TCCR0) R8(OCR0) R8(TIMSK)
R8(UCSRA) R8(UCSRB) R8(UCSRC) R8(UDR) R8(UBRRH) R8(UBRRL)
/* 両方 */
R8(PORTC) R8(DDRC) R8(PINC) R8(PORTD) R8(DDRD) R8(SREG)
enum { PD0, PD1, PD2, PD3, PD4, PD5, PD6, PD7, PE0 = 0, PE1, PE2,
       PH0 = 0, PH1, PH2, PH3, PH4, PH5, PH6,
       WGM01 = 3, CS00 = 0, CS01 = 1, OCIE0A = 1, OCIE0 = 1, U2X0 = 1, U2X = 1, UCSZ00 = 1, UCSZ01 = 2,
       UCSZ0 = 1, UCSZ1 = 2, URSEL = 7, RXEN0 = 4, TXEN0 = 3, RXCIE0 = 7, RXEN = 4, TXEN = 3, RXCIE = 7,
       UDRE0 = 5, UDRE = 5 };
#endif

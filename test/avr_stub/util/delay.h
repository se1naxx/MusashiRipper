/* SPDX-License-Identifier: MIT — avr_stub（io.h を見る） */
static inline void _delay_us(double us) { (void)us; }
static inline void _delay_ms(double ms) { (void)ms; }
#define __builtin_avr_delay_cycles(n) ((void)(n))

/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 KuroiLoliko (MusashiGBProject)
 * MusashiRipper: MusashiGB の吸い出し機ファームウェア */
/* mrp1.h — 通信層（吸い出し機の側）。届いたバイトを 1 つずつ渡すと、枠を組み立てて答える。 */
#ifndef MR_MRP1_H
#define MR_MRP1_H
#include <stdint.h>

#define MR_FW_MAJOR 1
#define MR_FW_MINOR 1
#define MR_FW_PATCH 0
#define MR_FW_NAME "MusashiRipper"

void mrp1_init(void);
void mrp1_feed(uint8_t b, uint32_t nowMs);   /* 1 バイト届いた */
void mrp1_tick(uint32_t nowMs);              /* 枠の途中で黙ったら捨てる */

#endif

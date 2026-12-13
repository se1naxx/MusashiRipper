/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 KuroiLoliko (MusashiGBProject)
 * MusashiRipper: MusashiGB の吸い出し機ファームウェア */
/* mrp1_client.c — MRP1 の PC 側。決まりは mrp1_defs.h と仕様書 v0.1。libc を使わない。 */
#include "mrp1_client.h"

Mrp1Timeouts mrp1c_timeouts = { 500, 5000, 3000, 250, 3 };

static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (uint16_t)p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

void mrp1c_init(Mrp1Client *c, const Mrp1Io *io) {
    c->io = *io; c->seq = 0; c->rxLen = 0; c->respLen = 0; c->resends = 0;
    c->info.proto = 0; c->info.name[0] = 0;
}

static uint8_t next_seq(Mrp1Client *c) { c->seq = (uint8_t)(c->seq == 255 ? 1 : c->seq + 1); return c->seq; }

static int send_frame(Mrp1Client *c, uint8_t seq, uint8_t cmd, const uint8_t *p, uint16_t n) {
    uint8_t *t = c->tx;
    t[0] = MRP1_SYNC0; t[1] = MRP1_SYNC1; t[2] = seq; t[3] = cmd; wr16(t + 4, n);
    for (uint16_t i = 0; i < n; i++) t[MRP1_HEAD + i] = p[i];
    wr16(t + MRP1_HEAD + n, mrp1_crc16(t + 2, 4u + n, 0xFFFF));
    return c->io.write(c->io.user, t, MRP1_HEAD + n + 2u) ? MRP1C_E_IO : 0;
}

static void drop(Mrp1Client *c, uint32_t k) {
    uint32_t j = 0;
    for (uint32_t i = k; i < c->rxLen; i++) c->rx[j++] = c->rx[i];
    c->rxLen = j;
}

/* rx の中から、seq・cmd の合う答えを 1 つ取り出す。見つかれば 1 */
static int take_reply(Mrp1Client *c, uint8_t seq, uint8_t cmd) {
    for (;;) {
        uint32_t i = 0;
        while (i + 1 < c->rxLen && !(c->rx[i] == MRP1_SYNC0 && c->rx[i + 1] == MRP1_SYNC1)) i++;
        if (i) drop(c, i);
        if (c->rxLen < MRP1_HEAD) return 0;
        uint16_t plen = rd16(c->rx + 4);
        if (plen > MRP1_MAX_PAYLOAD) { drop(c, 1); continue; }
        uint32_t need = MRP1_HEAD + plen + 2u;
        if (c->rxLen < need) return 0;
        uint16_t crc = rd16(c->rx + MRP1_HEAD + plen);
        if (mrp1_crc16(c->rx + 2, 4u + plen, 0xFFFF) != crc) { drop(c, 1); continue; }
        int ok = c->rx[2] == seq && c->rx[3] == (uint8_t)(cmd | MRP1_REPLY) && plen >= 1;
        if (ok) { for (uint16_t k = 0; k < plen; k++) c->resp[k] = c->rx[MRP1_HEAD + k]; c->respLen = plen; }
        drop(c, need);          /* EVENT や古い答えは捨てる */
        if (ok) return 1;
    }
}

static int wait_reply(Mrp1Client *c, uint8_t seq, uint8_t cmd, uint32_t timeoutMs) {
    uint64_t until = c->io.nowMs(c->io.user) + timeoutMs;
    for (;;) {
        if (take_reply(c, seq, cmd)) return 1;
        uint64_t now = c->io.nowMs(c->io.user);
        if (now >= until) return 0;
        if (c->rxLen >= sizeof c->rx) c->rxLen = 0;   /* ゴミであふれた */
        uint32_t wait = (uint32_t)(until - now); if (wait > 50) wait = 50;
        int n = c->io.read(c->io.user, c->rx + c->rxLen, (uint32_t)(sizeof c->rx - c->rxLen), wait);
        if (n < 0) return MRP1C_E_IO;
        c->rxLen += (uint32_t)n;
    }
}

int mrp1c_call(Mrp1Client *c, uint8_t cmd, const uint8_t *p, uint16_t n, uint32_t timeoutMs) {
    uint8_t seq = next_seq(c);
    for (uint8_t attempt = 0; attempt <= mrp1c_timeouts.retries; attempt++) {
        if (attempt) c->resends++;
        int rc = send_frame(c, seq, cmd, p, n); if (rc) return rc;
        rc = wait_reply(c, seq, cmd, timeoutMs);
        if (rc < 0) return rc;
        if (rc == 1) return c->resp[0];
    }
    return MRP1C_E_TIMEOUT;
}

int mrp1c_hello(Mrp1Client *c, const Mrp1Hooks *k) {
    uint8_t seq = next_seq(c);
    uint64_t end = c->io.nowMs(c->io.user) + mrp1c_timeouts.hello;
    for (;;) {
        if (k && k->cancelled && k->cancelled(k->user)) return MRP1C_E_CANCELLED;
        int rc = send_frame(c, seq, MRP1_HELLO, 0, 0); if (rc) return rc;
        rc = wait_reply(c, seq, MRP1_HELLO, mrp1c_timeouts.helloEvery);
        if (rc < 0) return rc;
        if (rc == 1) {
            if (c->respLen < 9 || c->resp[0] != MRP1_OK) return MRP1C_E_PROTOCOL;
            Mrp1Info *i = &c->info;
            i->proto = c->resp[1]; i->fwMajor = c->resp[2]; i->fwMinor = c->resp[3]; i->fwPatch = c->resp[4];
            i->board = c->resp[5]; i->systems = c->resp[6]; i->maxBlock = rd16(c->resp + 7);
            uint16_t j = 0;
            for (uint16_t q = 9; q < c->respLen && (uint32_t)j + 1 < (uint32_t)sizeof i->name; q++) i->name[j++] = (char)c->resp[q];
            i->name[j] = 0;
            if (i->maxBlock == 0 || i->maxBlock > MRP1_MAX_BLOCK) i->maxBlock = MRP1_MAX_BLOCK;
            return 0;
        }
        if (c->io.nowMs(c->io.user) >= end) return MRP1C_E_TIMEOUT;
    }
}

int mrp1c_select(Mrp1Client *c, uint8_t system) {
    return mrp1c_call(c, MRP1_SELECT, &system, 1, mrp1c_timeouts.reply);
}

int mrp1c_gb_info(Mrp1Client *c, Mrp1GbInfo *gi) {
    int rc = mrp1c_call(c, MRP1_CART_INFO, 0, 0, mrp1c_timeouts.reply);
    if (rc == MRP1_E_NO_CART && c->respLen >= 81) {   /* 1.1.0 以降：読めなかったヘッダーもついてくる */
        for (uint16_t i = 0; i < MRP1_GB_HEADER_LEN; i++) gi->header[i] = c->resp[1 + i];
        gi->mapper = MRP1_GB_UNSUPPORTED; gi->romSize = gi->saveSize = 0; gi->flags = 0x80;   /* 0x80 = ヘッダーだけある */
        return rc;
    }
    if (rc != MRP1_OK) return rc;
    if (c->respLen < 91) return MRP1C_E_PROTOCOL;
    for (uint16_t i = 0; i < MRP1_GB_HEADER_LEN; i++) gi->header[i] = c->resp[1 + i];
    gi->mapper = c->resp[81];
    gi->romSize = rd32(c->resp + 82);
    gi->saveSize = rd32(c->resp + 86);
    gi->flags = c->resp[90];
    return MRP1_OK;
}

static int cancelled(const Mrp1Hooks *k) { return k && k->cancelled && k->cancelled(k->user); }
static void progress(const Mrp1Hooks *k, uint32_t d, uint32_t t) { if (k && k->progress) k->progress(k->user, d, t); }

int mrp1c_read(Mrp1Client *c, uint8_t space, uint32_t addr, uint32_t len, uint8_t *out, const Mrp1Hooks *k) {
    uint32_t done = 0, blk = c->info.maxBlock ? c->info.maxBlock : MRP1_MAX_BLOCK;
    progress(k, 0, len);
    while (done < len) {
        if (cancelled(k)) return MRP1C_E_CANCELLED;
        uint32_t n = len - done; if (n > blk) n = blk;
        uint8_t p[7];
        p[0] = space; wr32(p + 1, addr + done); wr16(p + 5, (uint16_t)n);
        int rc = mrp1c_call(c, MRP1_READ, p, 7, mrp1c_timeouts.reply);
        if (rc != MRP1_OK) return rc;
        if (c->respLen != 1 + n) return MRP1C_E_PROTOCOL;
        for (uint32_t i = 0; i < n; i++) out[done + i] = c->resp[1 + i];
        done += n;
        progress(k, done, len);
    }
    return MRP1_OK;
}

int mrp1c_write_save(Mrp1Client *c, const uint8_t *data, uint32_t len, uint32_t *mismatch, const Mrp1Hooks *k) {
    *mismatch = 0;
    uint8_t p[6 + MRP1_MAX_BLOCK];
    p[0] = MRP1_SPACE_SAVE; p[1] = MRP1_MODE_WRITE; wr32(p + 2, len);
    int rc = mrp1c_call(c, MRP1_BEGIN, p, 6, mrp1c_timeouts.reply);
    if (rc != MRP1_OK) return rc;
    uint32_t done = 0, blk = c->info.maxBlock ? c->info.maxBlock : MRP1_MAX_BLOCK, bad = 0;
    progress(k, 0, len);
    while (done < len) {
        if (cancelled(k)) { mrp1c_abort(c); return MRP1C_E_CANCELLED; }
        uint32_t n = len - done; if (n > blk) n = blk;
        p[0] = MRP1_SPACE_SAVE; wr32(p + 1, done);
        for (uint32_t i = 0; i < n; i++) p[5 + i] = data[done + i];
        rc = mrp1c_call(c, MRP1_WRITE, p, (uint16_t)(5 + n), mrp1c_timeouts.reply);
        if (rc != MRP1_OK && rc != MRP1_E_VERIFY) { if (rc > 0) mrp1c_abort(c); return rc; }
        if (c->respLen >= 3) bad += rd16(c->resp + 1);
        done += n;
        progress(k, done, len);
    }
    rc = mrp1c_call(c, MRP1_COMMIT, 0, 0, mrp1c_timeouts.commit);
    if (rc != MRP1_OK && rc != MRP1_E_VERIFY) return rc;
    if (c->respLen >= 3) { uint16_t cb = rd16(c->resp + 1); if (cb > bad) bad = cb; }   /* COMMIT は合計を返す */
    *mismatch = bad;
    return bad ? MRP1_E_VERIFY : MRP1_OK;
}

int mrp1c_write_flash(Mrp1Client *c, uint32_t start, const uint8_t *data, uint32_t len, uint32_t *written, uint32_t *mismatch, const Mrp1Hooks *k) {
    *written = 0; *mismatch = 0;
    uint8_t p[5 + 512];
    p[0] = MRP1_SPACE_FLASH; p[1] = MRP1_MODE_WRITE; wr32(p + 2, start); wr32(p + 6, len);
    int rc = mrp1c_call(c, MRP1_BEGIN, p, 10, mrp1c_timeouts.reply);
    if (rc != MRP1_OK) return rc;
    uint32_t done = 0;
    c->flash.failAddr = 0xFFFFFFFFu; c->flash.late = 0; c->flash.valid = 0; c->flash.wrec = 0;
    for (int i = 0; i < 8; i++) c->flash.head[i] = 0;
    progress(k, 0, len);
    while (done < len) {
        if (cancelled(k)) { mrp1c_abort(c); return MRP1C_E_CANCELLED; }
        uint32_t blk = c->info.maxBlock ? c->info.maxBlock : MRP1_MAX_BLOCK;
        if (blk > 512) blk = 512;                         /* 4 ページまで（1 回の答えが遅くなりすぎないように） */
        blk -= blk % MRP1_FLASH_PAGE;                     /* チビは 1 回に送れる量が少ない */
        if (blk == 0) { mrp1c_abort(c); return MRP1_E_RANGE; }
        uint32_t n = len - done; if (n > blk) n = blk;
        p[0] = MRP1_SPACE_FLASH; wr32(p + 1, start + done);
        for (uint32_t i = 0; i < n; i++) p[5 + i] = data[done + i];
        rc = mrp1c_call(c, MRP1_WRITE, p, (uint16_t)(5 + n), mrp1c_timeouts.commit);
        uint32_t okPages = n / MRP1_FLASH_PAGE;
        if (c->respLen >= 19) {      /* 新しいファーム：止まったページと、合ったページ数が分かる */
            c->flash.valid = 1;
            okPages = rd16(c->resp + 7);
            c->flash.late += rd16(c->resp + 9);
            uint32_t fa = rd32(c->resp + 3);
            if (fa != 0xFFFFFFFFu) { c->flash.failAddr = fa; for (int i = 0; i < 8; i++) c->flash.head[i] = c->resp[11 + i]; }
            if (c->respLen >= 33 && c->resp[19] && !c->flash.wrec) {   /* 最初に書いたページの待ち（最初の 1 回だけ取っておく） */
                c->flash.wrec = 1; c->flash.wpolls = rd16(c->resp + 20); c->flash.wnpoll = c->resp[22] > 8 ? 8 : c->resp[22];
                for (int i = 0; i < 8; i++) c->flash.wpoll[i] = c->resp[23 + i];
                c->flash.wf0 = rd16(c->resp + 31);
            }
        }
        if (rc != MRP1_OK) {
            if (c->respLen >= 3) *mismatch = rd16(c->resp + 1);
            if (c->flash.valid) *written = done + okPages * MRP1_FLASH_PAGE;   /* この WRITE の中で合ったページまで */
            if (rc > 0) mrp1c_abort(c);
            return rc;
        }
        done += n; *written = done;
        progress(k, done, len);
    }
    return mrp1c_call(c, MRP1_COMMIT, 0, 0, mrp1c_timeouts.reply);
}

/* GB メモリの隠れた地図の前半 128 バイトを書く（W2：今は FF の項目に足すだけ。ほかが今と違えばファームが断る） */
int mrp1c_write_map(Mrp1Client *c, const uint8_t *data, uint32_t *mismatch) {
    *mismatch = 0;
    uint8_t p[5 + MRP1_MAPW_LEN];
    c->flash.failAddr = 0xFFFFFFFFu; c->flash.late = 0; c->flash.valid = 0;
    for (int i = 0; i < 8; i++) c->flash.head[i] = 0;
    c->map.valid = 0;
    uint32_t blk = c->info.maxBlock ? c->info.maxBlock : MRP1_MAX_BLOCK;
    if (blk < MRP1_MAPW_LEN) return MRP1_E_UNSUPPORTED;       /* チビ：128 バイトを 1 度に送れない */
    p[0] = MRP1_SPACE_MAPW; p[1] = MRP1_MODE_WRITE; wr32(p + 2, MRP1_MAPW_LEN);
    int rc = mrp1c_call(c, MRP1_BEGIN, p, 6, mrp1c_timeouts.reply);
    if (rc != MRP1_OK) return rc;
    p[0] = MRP1_SPACE_MAPW; wr32(p + 1, 0);
    for (uint32_t i = 0; i < MRP1_MAPW_LEN; i++) p[5 + i] = data[i];
    rc = mrp1c_call(c, MRP1_WRITE, p, (uint16_t)(5 + MRP1_MAPW_LEN), mrp1c_timeouts.commit);
    if (c->respLen >= 3) *mismatch = rd16(c->resp + 1);
    if (c->respLen >= 19) {
        c->flash.valid = 1;
        c->flash.late = rd16(c->resp + 9);
        c->flash.failAddr = rd32(c->resp + 3);
        for (int i = 0; i < 8; i++) c->flash.head[i] = c->resp[11 + i];
    }
    if (c->respLen >= 34) {   /* 見るだけの記録（新しいファーム） */
        c->map.valid = 1; c->map.entry = c->resp[19];
        for (int i = 0; i < 3; i++) c->map.rb[i] = c->resp[20 + i];
        c->map.polls = rd16(c->resp + 23); c->map.npoll = c->resp[25] > 8 ? 8 : c->resp[25];
        for (int i = 0; i < 8; i++) c->map.poll[i] = c->resp[26 + i];
        c->map.ext = 0;
        if (c->respLen >= 46) {   /* 命令の直前の状態・0104・F0 の回数（さらに新しいファーム） */
            c->map.ext = 1; c->map.pre7F = c->resp[34]; c->map.pre104 = c->resp[35];
            for (int i = 0; i < 8; i++) c->map.alt[i] = c->resp[36 + i];
            c->map.f0 = rd16(c->resp + 44);
        }
        if (c->map.entry != 0xFF && (c->map.entry < 1 || c->map.entry > 7)) c->map.valid = 0;   /* 項目は 1〜7 だけ。ほかは信用しない */
    }
    return rc;
}

int mrp1c_abort(Mrp1Client *c) { return mrp1c_call(c, MRP1_ABORT, 0, 0, mrp1c_timeouts.reply); }

const char *mrp1c_status_text(int st) {
    switch (st) {
    case MRP1_OK:            return "成功";
    case MRP1_E_FORMAT:      return "頼みの形が違います（プラグインと吸い出し機の版が合っていないかもしれません）";
    case MRP1_E_UNKNOWN:     return "吸い出し機が知らないコマンドです（ファームウェアが古いかもしれません）";
    case MRP1_E_UNSUPPORTED: return "この機種・カート・領域には対応していません";
    case MRP1_E_NO_CART:     return "カートが読めません（挿し直して、端子をきれいにしてください）";
    case MRP1_E_RANGE:       return "範囲の外です（大きさが合いません）";
    case MRP1_E_VERIFY:      return "書いたあとの照合で違いがありました";
    case MRP1_E_ORDER:       return "手順の順番がおかしいです";
    case MRP1C_E_IO:         return "COM ポートの読み書きに失敗しました";
    case MRP1C_E_TIMEOUT:    return "吸い出し機が答えません";
    case MRP1C_E_CANCELLED:  return "中止しました";
    case MRP1C_E_PROTOCOL:   return "吸い出し機の答えの形がおかしいです";
    case MRP1C_E_TOO_SMALL:  return "受け取る場所が足りません";
    default:                 return "わからない失敗です";
    }
}

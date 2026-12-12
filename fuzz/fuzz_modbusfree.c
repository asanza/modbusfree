/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Coverage-guided fuzz target for modbusfree (libFuzzer, AFL++ or a plain
 * replay build). The input is a script that drives one instance through a
 * fake port, so the fuzzer explores frame contents and the order of
 * interrupts, polls and TCP data:
 *
 *   byte 0      mode = b % 3 (RTU, ASCII, TCP); bit 2: ignored (it chose
 *               buffered serial I/O, now a build option); bit 3: authorize()
 *               refuses some accesses; bit 4: TCP answers unit 1 only
 *   then ops    op = b % 7
 *     0 n data  serial: n characters arrive; TCP: n bytes from the client
 *     1         t3.5 / character timer expires
 *     2         one mb_poll()
 *     3         transmitter interrupt(s) until the response has left
 *     4 n data  serial: n characters as one frame (mb_port_on_rx_frame; in
 *               byte mode the characters, then in RTU the t3.5 timer);
 *               TCP: the client reconnects (n and data ignored)
 *     5         run: poll and transmit until nothing is pending
 *     6 k       the next k % 8 ops run inside the next data callback, as
 *               interrupts that arrive while a request executes (only ops
 *               0, 1 and 4 there)
 *
 * Besides AddressSanitizer and UBSan, the harness aborts if the stack breaks
 * a promise:
 *   - SR-05: callbacks get 1-based addresses, a count of at least 1, no wrap
 *     past 0xFFFF, and a buffer inside the frame buffer; write data lies
 *     inside the request.
 *   - SR-07: the request being executed is a complete, checked frame, and
 *     interrupts during its execution do not change it.
 *   - Every transmitted frame is well formed and carries our address.
 *   - SR-09: at the end, after the line goes quiet, a valid request is
 *     answered.
 *
 * Serial I/O is by characters; build with -DMB_SER_BUFFERED_IO=1 for the
 * buffered port interface (fuzz_modbusfree_buffered).
 *
 * libFuzzer:
 *   clang -g -O1 -fsanitize=fuzzer,address,undefined -Ifuzz -Iinclude -Isrc \
 *         fuzz/fuzz_modbusfree.c src/mb.c src/mb_*.c -o fuzz_modbusfree
 *   ./fuzz_modbusfree -dict=fuzz/modbus.dict corpus
 * Replay without libFuzzer (gcc, CI):
 *   gcc -g -DFUZZ_STANDALONE -fsanitize=address,undefined -Ifuzz -Iinclude -Isrc \
 *       fuzz/fuzz_modbusfree.c src/mb.c src/mb_*.c -o fuzz_replay && ./fuzz_replay corpus/[a-z]*
 */
#include "mb_crc.h"
#include <modbusfree.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLAVE_ADDRESS 10

#define CHECK(cond)                                                                                \
    do                                                                                             \
    {                                                                                              \
        if (!(cond))                                                                               \
        {                                                                                          \
            fprintf(stderr, "check failed: %s (%s:%d)\n", #cond, __FILE__, __LINE__);              \
            abort();                                                                               \
        }                                                                                          \
    } while (0)

typedef struct
{
    mb_t *mb;
    mb_mode_t mode;
    bool rx_en, tx_en, timer_en;
    uint8_t rx_byte;
    bool tx_busy; /* buffered transmission in progress */
    bool deny;    /* authorize() refuses some accesses */

    /* characters transmitted for the current response */
    uint8_t tx[1024];
    size_t txlen;
    unsigned responses;

    /* TCP data the stack has not taken yet */
    uint8_t tcp_pending[2048];
    size_t tcp_pending_len;

    /* script */
    const uint8_t *data;
    size_t size;
    size_t pos;
    unsigned in_callback_ops; /* ops to run inside the next callback */
    bool first_callback;      /* of the current poll */
} fuzz_t;

static uint16_t holding[65536];
static uint8_t coils[65536];

static void run_op(fuzz_t *fz, bool in_callback);

/* ------------------------- transmitted frames ------------------------- */

static int hex(uint8_t c)
{
    if (c >= '0' && c <= '9')
    {
        return c - '0';
    }
    if (c >= 'A' && c <= 'F')
    {
        return c - 'A' + 10;
    }
    return -1;
}

static void check_serial_response(fuzz_t *fz)
{
    if (fz->mode == MB_MODE_RTU)
    {
        CHECK(fz->txlen >= 4 && fz->txlen <= 256);
        CHECK(mb_crc16(fz->tx, (uint16_t)fz->txlen) == 0);
        CHECK(fz->tx[0] == SLAVE_ADDRESS);
    }
    else
    {
        CHECK(fz->txlen >= 9 && fz->tx[0] == ':');
        CHECK(fz->tx[fz->txlen - 2] == '\r' && fz->tx[fz->txlen - 1] == '\n');
        size_t digits = fz->txlen - 3;
        CHECK(digits % 2 == 0);
        uint8_t raw[300];
        for (size_t i = 0; i < digits / 2; i++)
        {
            int hi = hex(fz->tx[1 + 2 * i]);
            int lo = hex(fz->tx[2 + 2 * i]);
            CHECK(hi >= 0 && lo >= 0);
            raw[i] = (uint8_t)(hi << 4 | lo);
        }
        CHECK(mb_lrc(raw, (uint16_t)(digits / 2)) == 0);
        CHECK(raw[0] == SLAVE_ADDRESS);
    }
    fz->responses++;
}

/* ------------------------------ fake port ----------------------------- */

static bool p_serial_init(void *ctx, uint32_t b, uint8_t d, mb_parity_t p, uint8_t s)
{
    (void)ctx, (void)b, (void)d, (void)p, (void)s;
    return true;
}
static void p_serial_enable(void *ctx, bool rx, bool tx)
{
    fuzz_t *fz = ctx;
    if (fz->tx_en && !tx && fz->txlen > 0)
    {
        check_serial_response(fz); /* the response has been handed over */
        fz->txlen = 0;
    }
    fz->rx_en = rx;
    fz->tx_en = tx;
}
#if MB_SER_BUFFERED_IO
static bool p_serial_send(void *ctx, const uint8_t *data, uint16_t len)
{
    fuzz_t *fz = ctx;
    CHECK(fz->tx_en && !fz->tx_busy && len > 0 && fz->txlen + len <= sizeof(fz->tx));
    memcpy(&fz->tx[fz->txlen], data, len);
    fz->txlen += len;
    fz->tx_busy = true;
    return true;
}
#else
static bool p_get_byte(void *ctx, uint8_t *b)
{
    *b = ((fuzz_t *)ctx)->rx_byte;
    return true;
}
static bool p_put_byte(void *ctx, uint8_t b)
{
    fuzz_t *fz = ctx;
    CHECK(fz->tx_en && fz->txlen < sizeof(fz->tx));
    fz->tx[fz->txlen++] = b;
    return true;
}
#endif
static bool p_timer_init(void *ctx, uint16_t t)
{
    (void)ctx, (void)t;
    return true;
}
static void p_timer_enable(void *ctx)
{
    ((fuzz_t *)ctx)->timer_en = true;
}
static void p_timer_disable(void *ctx)
{
    ((fuzz_t *)ctx)->timer_en = false;
}
static bool p_tcp_init(void *ctx, uint16_t port)
{
    (void)ctx, (void)port;
    return true;
}
static bool p_tcp_send(void *ctx, const uint8_t *adu, uint16_t len)
{
    fuzz_t *fz = ctx;
    CHECK(len >= 9 && len <= MB_TCP_ADU_SIZE_MAX);
    CHECK(adu[2] == 0 && adu[3] == 0);
    CHECK(((unsigned)adu[4] << 8 | adu[5]) == (unsigned)len - 6);
    fz->responses++;
    return true;
}

static void p_critical(void *ctx)
{
    (void)ctx; /* no interrupts: the harness calls everything in turn */
}

static const mb_port_ops_t ops = {
    .serial_init = p_serial_init,
    .serial_enable = p_serial_enable,
#if MB_SER_BUFFERED_IO
    .serial_send = p_serial_send,
#else
    .serial_get_byte = p_get_byte,
    .serial_put_byte = p_put_byte,
#endif
    .timer_init = p_timer_init,
    .timer_enable = p_timer_enable,
    .timer_disable = p_timer_disable,
    .tcp_init = p_tcp_init,
    .tcp_send = p_tcp_send,
    .enter_critical = p_critical,
    .exit_critical = p_critical,
};

/* ------------------------------ callbacks ------------------------------ */

/* The request in the frame buffer: start and length. */
static const uint8_t *request_bytes(const fuzz_t *fz, size_t *len)
{
    const mb_t *mb = fz->mb;
    if (fz->mode == MB_MODE_TCP)
    {
        *len = mb->io.tcp.pos;
        return mb->io.tcp.buf;
    }
    *len = mb->io.ser.rx_pos;
    return mb->io.ser.buf;
}

static void check_buffer(const fuzz_t *fz, const uint8_t *buf, size_t n, bool write)
{
    const mb_t *mb = fz->mb;
    const uint8_t *lo, *hi;
    if (fz->mode == MB_MODE_TCP)
    {
        lo = mb->io.tcp.buf;
        hi = lo + MB_TCP_ADU_SIZE_MAX;
    }
    else
    {
        lo = mb->io.ser.buf;
        hi = lo + MB_SER_BUF_SIZE;
    }
    if (write && n == 1 && (buf < lo || buf >= hi))
    {
        return; /* FC05 passes the coil value in a local variable */
    }
    CHECK(buf >= lo && buf + n <= hi);
    if (write)
    {
        /* Write data comes from the request, not from stale bytes. */
        size_t len;
        const uint8_t *req = request_bytes(fz, &len);
        size_t trailer = fz->mode == MB_MODE_RTU ? 2 : fz->mode == MB_MODE_ASCII ? 1 : 0;
        CHECK(buf + n <= req + len - trailer);
    }
}

/* SR-07: the request being executed is a complete, checked frame, and
 * interrupts during its execution leave it alone. */
static void on_callback(fuzz_t *fz)
{
    if (!fz->first_callback)
    {
        return; /* later callbacks of the same request see the response */
    }
    fz->first_callback = false;
    size_t len;
    const uint8_t *req = request_bytes(fz, &len);
    if (fz->mode == MB_MODE_RTU)
    {
        CHECK(len >= 4 && len <= 256 && mb_crc16(req, (uint16_t)len) == 0);
    }
    else if (fz->mode == MB_MODE_ASCII)
    {
        CHECK(len >= 3 && len <= 255 && mb_lrc(req, (uint16_t)len) == 0);
    }
    else
    {
        CHECK(len >= 8 && len == 6u + ((unsigned)req[4] << 8 | req[5]));
    }
    uint8_t snap[MB_TCP_ADU_SIZE_MAX];
    memcpy(snap, req, len);
    while (fz->in_callback_ops > 0 && fz->pos < fz->size)
    {
        fz->in_callback_ops--;
        run_op(fz, true);
    }
    fz->in_callback_ops = 0;
    size_t len_after;
    const uint8_t *after = request_bytes(fz, &len_after);
    CHECK(len_after == len && memcmp(after, snap, len) == 0);
}

static void check_range(const mb_request_t *req)
{
    CHECK(req->count >= 1);
    if (req->table == MB_TABLE_FILE)
    {
        CHECK(req->file >= 1 && (uint32_t)req->address + req->count - 1 <= 9999);
        return;
    }
    CHECK(req->address >= 1);
    CHECK((uint32_t)req->address + req->count - 1 <= 0xFFFFu);
}

static mb_err_t on_authorize(void *user, const mb_request_t *req)
{
    fuzz_t *fz = user;
    check_range(req);
    CHECK(req->table != MB_TABLE_NONE);
    if (fz->deny && (req->address & 7) == 7)
    {
        return req->mode == MB_REG_WRITE ? MB_ENOREG : MB_EIO;
    }
    return MB_OK;
}

static mb_err_t on_data(void *user, const mb_request_t *req, uint8_t *buf)
{
    fuzz_t *fz = user;
    bool write = req->mode == MB_REG_WRITE;
    check_range(req);
    CHECK(!req->broadcast || write);
    bool bits = req->table == MB_TABLE_COILS || req->table == MB_TABLE_DISCRETE;
    size_t n = bits ? ((size_t)req->count + 7) / 8 : (size_t)req->count * 2;
    check_buffer(fz, buf, n, write);
    on_callback(fz);

    for (uint16_t i = 0; i < req->count; i++)
    {
        uint16_t a = (uint16_t)(req->address + i);
        if (bits)
        {
            if (write)
            {
                coils[a] = (uint8_t)((buf[i / 8] >> (i % 8)) & 1u);
            }
            else if (i % 8 == 0)
            {
                buf[i / 8] = 0;
            }
            if (!write && coils[a])
            {
                buf[i / 8] = (uint8_t)(buf[i / 8] | (1u << (i % 8)));
            }
        }
        else if (write)
        {
            holding[a] = (uint16_t)(buf[2 * i] << 8 | buf[2 * i + 1]);
        }
        else
        {
            buf[2 * i] = (uint8_t)(holding[a] >> 8);
            buf[2 * i + 1] = (uint8_t)holding[a];
        }
    }
    /* Exercise the exception paths too. */
    if ((req->address & 0x0F) == 0x0F)
    {
        return MB_ENOREG;
    }
    return (req->address & 0x1F) == 0x1E ? MB_ETIMEDOUT : MB_OK;
}

static const mb_callbacks_t callbacks = {
    .authorize = on_authorize,
    .input = on_data,
    .holding = on_data,
    .coils = on_data,
    .discrete = on_data,
    .file = on_data,
};

/* ------------------------------- driver -------------------------------- */

static void poll_once(fuzz_t *fz)
{
    fz->first_callback = true;
    (void)mb_poll(fz->mb);
}

static void tcp_feed(fuzz_t *fz)
{
    while (fz->tcp_pending_len > 0)
    {
        uint16_t n = (uint16_t)(fz->tcp_pending_len > 600 ? 600 : fz->tcp_pending_len);
        uint16_t taken = 0;
        mb_err_t st = mb_port_on_tcp_data(fz->mb, fz->tcp_pending, n, &taken);
        CHECK(taken <= n);
        if (st == MB_EIO)
        {
            fz->tcp_pending_len = 0; /* not Modbus TCP: close the connection */
            mb_port_on_tcp_reset(fz->mb);
            return;
        }
        memmove(fz->tcp_pending, &fz->tcp_pending[taken], fz->tcp_pending_len - taken);
        fz->tcp_pending_len -= taken;
        if (taken < n)
        {
            return;
        }
    }
}

static void transmit(fuzz_t *fz)
{
#if MB_SER_BUFFERED_IO
    for (int guard = 0; fz->tx_busy && guard < 64; guard++)
    {
        fz->tx_busy = false;
        (void)mb_port_on_tx_done(fz->mb);
    }
#else
    for (int guard = 0; fz->tx_en && guard < 1100; guard++)
    {
        (void)mb_port_on_tx_empty(fz->mb);
    }
#endif
}

static void run(fuzz_t *fz)
{
    for (int guard = 0; guard < 16; guard++)
    {
        if (!mb_event_pending(fz->mb) && !fz->tx_en && !fz->tx_busy)
        {
            break;
        }
        poll_once(fz);
        transmit(fz);
        if (fz->mode == MB_MODE_TCP)
        {
            tcp_feed(fz);
        }
    }
}

static void timer(fuzz_t *fz)
{
    if (fz->timer_en)
    {
        fz->timer_en = false; /* one-shot */
        (void)mb_port_on_timer(fz->mb);
    }
}

static void receive(fuzz_t *fz, const uint8_t *data, size_t n, bool frame)
{
    if (!fz->rx_en)
    {
        return; /* port contract: nothing is delivered while rx is disabled */
    }
#if MB_SER_BUFFERED_IO
    if (frame)
    {
        (void)mb_port_on_rx_frame(fz->mb, data, (uint16_t)n);
    }
    else if (n > 0)
    {
        (void)mb_port_on_rx_bytes(fz->mb, data, (uint16_t)n);
    }
#else
    for (size_t i = 0; i < n && fz->rx_en; i++)
    {
        fz->rx_byte = data[i];
        (void)mb_port_on_rx(fz->mb);
    }
    if (frame && fz->mode == MB_MODE_RTU)
    {
        timer(fz); /* the end of the frame */
    }
#endif
}

static void run_op(fuzz_t *fz, bool in_callback)
{
    uint8_t op = (uint8_t)(fz->data[fz->pos++] % 7);
    size_t n = 0;
    if (op == 0 || op == 4 || op == 6)
    {
        n = fz->pos < fz->size ? fz->data[fz->pos++] : 0;
        if (op == 6)
        {
            if (!in_callback)
            {
                fz->in_callback_ops = n % 8;
            }
            return;
        }
        if (n > fz->size - fz->pos)
        {
            n = fz->size - fz->pos;
        }
    }
    const uint8_t *data = &fz->data[fz->pos];
    fz->pos += n;
    if (in_callback && op != 0 && op != 1 && op != 4)
    {
        return; /* only interrupts can happen while a request executes */
    }
    switch (op)
    {
    case 0:
        if (fz->mode == MB_MODE_TCP)
        {
            if (fz->tcp_pending_len + n <= sizeof(fz->tcp_pending))
            {
                memcpy(&fz->tcp_pending[fz->tcp_pending_len], data, n);
                fz->tcp_pending_len += n;
            }
            tcp_feed(fz);
        }
        else
        {
            receive(fz, data, n, false);
        }
        break;
    case 1:
        timer(fz);
        break;
    case 2:
        poll_once(fz);
        break;
    case 3:
        transmit(fz);
        break;
    case 4:
        if (fz->mode == MB_MODE_TCP)
        {
            fz->tcp_pending_len = 0;
            mb_port_on_tcp_reset(fz->mb);
        }
        else
        {
            receive(fz, data, n, true);
        }
        break;
    default:
        run(fz);
        break;
    }
}

/* SR-09: once the line is quiet, a valid request is answered. */
static void check_still_answers(fuzz_t *fz)
{
    static const uint8_t pdu[] = {0x03, 0x00, 0x00, 0x00, 0x01};
    for (int i = 0; i < 3; i++)
    {
        run(fz);
        timer(fz);
    }
    run(fz);
    unsigned before = fz->responses;
    uint8_t frame[64];
    size_t n = 0;
    if (fz->mode == MB_MODE_TCP)
    {
        fz->tcp_pending_len = 0;
        mb_port_on_tcp_reset(fz->mb);
        uint8_t adu[] = {0x00, 0x01, 0x00, 0x00, 0x00, 0x06, 0x01, 0x03, 0x00, 0x00, 0x00, 0x01};
        memcpy(fz->tcp_pending, adu, sizeof(adu));
        fz->tcp_pending_len = sizeof(adu);
        tcp_feed(fz);
    }
    else
    {
        frame[n++] = SLAVE_ADDRESS;
        memcpy(&frame[n], pdu, sizeof(pdu));
        n += sizeof(pdu);
        if (fz->mode == MB_MODE_RTU)
        {
            uint16_t crc = mb_crc16(frame, (uint16_t)n);
            frame[n++] = (uint8_t)crc;
            frame[n++] = (uint8_t)(crc >> 8);
            receive(fz, frame, n, false);
            timer(fz);
        }
        else
        {
            uint8_t ascii[64] = {':'};
            size_t a = 1;
            frame[n] = mb_lrc(frame, (uint16_t)n);
            n++;
            for (size_t i = 0; i < n; i++)
            {
                a += (size_t)sprintf((char *)&ascii[a], "%02X", frame[i]);
            }
            ascii[a++] = '\r';
            ascii[a++] = '\n';
            receive(fz, ascii, a, false);
        }
    }
    run(fz);
    CHECK(fz->responses == before + 1);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 1)
    {
        return 0;
    }
    static const mb_mode_t modes[] = {MB_MODE_RTU, MB_MODE_ASCII, MB_MODE_TCP};

    fuzz_t *fz = calloc(1, sizeof(*fz));
    CHECK(fz != NULL);
    fz->mode = modes[data[0] % 3];
    fz->deny = (data[0] & 0x08) != 0;
    fz->data = data;
    fz->size = size;
    fz->pos = 1;
    fz->mb = malloc(sizeof(mb_t)); /* heap, so ASan sees overruns past the instance */
    CHECK(fz->mb != NULL);

    mb_config_t cfg = {
        .mode = fz->mode,
        .port = &ops,
        .port_ctx = fz,
        .callbacks = &callbacks,
        .user = fz,
        .slave_address = SLAVE_ADDRESS,
        .baud_rate = 19200,
        .parity = MB_PAR_EVEN,
        .tcp_unit_id = (data[0] & 0x10) != 0 ? 1 : 0,
    };
    CHECK(mb_init(fz->mb, &cfg) == MB_OK);
    static const uint8_t id_data[MB_FUNC_OTHER_REP_SLAVEID_BUF - 2] = {0};
    CHECK(mb_set_slave_id(fz->mb, 0x42, true, id_data, sizeof(id_data)) == MB_OK);
    CHECK(mb_enable(fz->mb) == MB_OK);
    timer(fz); /* RTU: finish start-up */
    run(fz);

    while (fz->pos < size)
    {
        run_op(fz, false);
    }
    check_still_answers(fz);

    (void)mb_disable(fz->mb);
    (void)mb_close(fz->mb);
    free(fz->mb);
    free(fz);
    return 0;
}

#ifdef FUZZ_STANDALONE
/* Replays inputs given as files, for builds without libFuzzer. */
int main(int argc, char **argv)
{
    static uint8_t buf[1 << 16];
    for (int a = 1; a < argc; a++)
    {
        FILE *f = fopen(argv[a], "rb");
        if (f == NULL)
        {
            perror(argv[a]);
            return 1;
        }
        size_t n = fread(buf, 1, sizeof(buf), f);
        fclose(f);
        (void)LLVMFuzzerTestOneInput(buf, n);
    }
    printf("replayed %d inputs\n", argc - 1);
    return 0;
}
#endif

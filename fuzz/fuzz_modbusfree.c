/*
 * Copyright (c) 2026 Diego Asanza
 * SPDX-License-Identifier: Apache-2.0
 *
 * Coverage-guided fuzz target for modbusfree (libFuzzer, AFL++ or a plain
 * replay build). The input is a script that drives one instance through a
 * fake port, so the fuzzer explores frame contents and the order of
 * interrupts and polls:
 *
 *   byte 0      mode = b % 3 (RTU, ASCII, TCP); bit 2: buffered serial I/O
 *   then ops    op = b % 6
 *     0 n data  receive n characters (byte mode or mb_port_on_rx_bytes)
 *     1         t3.5 / character timer expires
 *     2         one mb_poll()
 *     3         transmitter interrupt(s) until the response has left
 *     4 n data  serial: receive n characters as one frame (mb_port_on_rx_frame)
 *               TCP: hand n characters to the stack as one ADU
 *     5         run: poll and transmit until nothing is pending
 *
 * Besides AddressSanitizer and UBSan, the callbacks check what the stack
 * promises the application (SR-04, SR-05), and abort if it breaks them:
 *   - buffers lie inside the frame buffer, and write data inside the request
 *   - 1-based addresses, count >= 1, last item at 0xFFFF or below
 * Build with -DFUZZ_CHECK_FRAME_INTEGRITY to also check SR-07 (the request
 * executed is the request that was checked).
 *
 * libFuzzer:
 *   clang -g -O1 -fsanitize=fuzzer,address,undefined -Ifuzz -Iinclude -Isrc \
 *         fuzz/fuzz_modbusfree.c src/mb_*.c src/mb.c -o fuzz_modbusfree
 *   ./fuzz_modbusfree -dict=fuzz/modbus.dict fuzz/corpus
 * Replay without libFuzzer (gcc, CI):
 *   gcc -g -DFUZZ_STANDALONE -fsanitize=address,undefined -Ifuzz -Iinclude -Isrc \
 *       fuzz/fuzz_modbusfree.c src/mb_*.c src/mb.c -o fuzz_replay && ./fuzz_replay fuzz/corpus/[a-z]*
 */
#include <modbusfree.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TCP_BUF_SIZE 260 /* the size the port contract asks for */
#define SLAVE_ADDRESS 10

typedef struct
{
    mb_t *mb;
    bool buffered;
    bool rx_en, tx_en, timer_en;
    uint8_t rx_byte;
    /* buffered transmission in progress */
    bool tx_busy;
    /* TCP */
    uint8_t *tcp_buf; /* malloc'd, exactly TCP_BUF_SIZE, so ASan sees overruns */
    uint16_t tcp_len;
    bool tcp_have;
} fuzz_port_t;

static uint16_t holding[65536];
static uint8_t coils[65536];

#define CHECK(cond)                                                                                \
    do                                                                                             \
    {                                                                                              \
        if (!(cond))                                                                               \
        {                                                                                          \
            fprintf(stderr, "check failed: %s (%s:%d)\n", #cond, __FILE__, __LINE__);              \
            abort();                                                                               \
        }                                                                                          \
    } while (0)

/* ------------------------------ fake port ------------------------------ */

static bool p_serial_init(void *ctx, uint32_t b, uint8_t d, mb_parity_t p, uint8_t s)
{
    (void)ctx, (void)b, (void)d, (void)p, (void)s;
    return true;
}
static void p_serial_enable(void *ctx, bool rx, bool tx)
{
    fuzz_port_t *fp = ctx;
    fp->rx_en = rx;
    fp->tx_en = tx;
}
static bool p_get_byte(void *ctx, uint8_t *b)
{
    *b = ((fuzz_port_t *)ctx)->rx_byte;
    return true;
}
static bool p_put_byte(void *ctx, uint8_t b)
{
    (void)ctx, (void)b;
    return true;
}
static bool p_serial_send(void *ctx, const uint8_t *data, uint16_t len)
{
    fuzz_port_t *fp = ctx;
    CHECK(len > 0 && len <= MB_SER_BUF_SIZE * 2 + 3);
    volatile uint8_t sink = 0;
    for (uint16_t i = 0; i < len; i++)
    {
        sink ^= data[i]; /* ASan: the block must be readable */
    }
    (void)sink;
    fp->tx_busy = true;
    return true;
}
static bool p_timer_init(void *ctx, uint16_t t)
{
    (void)ctx, (void)t;
    return true;
}
static void p_timer_enable(void *ctx)
{
    ((fuzz_port_t *)ctx)->timer_en = true;
}
static void p_timer_disable(void *ctx)
{
    ((fuzz_port_t *)ctx)->timer_en = false;
}
static bool p_tcp_init(void *ctx, uint16_t port)
{
    (void)ctx, (void)port;
    return true;
}
static bool p_tcp_get_request(void *ctx, uint8_t **adu, uint16_t *len)
{
    fuzz_port_t *fp = ctx;
    if (!fp->tcp_have)
    {
        return false;
    }
    fp->tcp_have = false;
    *adu = fp->tcp_buf;
    *len = fp->tcp_len;
    return true;
}
static bool p_tcp_send(void *ctx, const uint8_t *adu, uint16_t len)
{
    fuzz_port_t *fp = ctx;
    CHECK(adu >= fp->tcp_buf && adu + len <= fp->tcp_buf + TCP_BUF_SIZE);
    return true;
}

static const mb_port_ops_t byte_ops = {
    .serial_init = p_serial_init,
    .serial_enable = p_serial_enable,
    .serial_get_byte = p_get_byte,
    .serial_put_byte = p_put_byte,
    .timer_init = p_timer_init,
    .timer_enable = p_timer_enable,
    .timer_disable = p_timer_disable,
    .tcp_init = p_tcp_init,
    .tcp_get_request = p_tcp_get_request,
    .tcp_send_response = p_tcp_send,
};

static const mb_port_ops_t buffered_ops = {
    .serial_init = p_serial_init,
    .serial_enable = p_serial_enable,
    .serial_send = p_serial_send,
    .timer_init = p_timer_init,
    .timer_enable = p_timer_enable,
    .timer_disable = p_timer_disable,
    .tcp_init = p_tcp_init,
    .tcp_get_request = p_tcp_get_request,
    .tcp_send_response = p_tcp_send,
};

/* ------------------------------ callbacks ------------------------------ */

/* The buffer handed to a callback must lie inside the frame buffer. */
static void check_buffer(fuzz_port_t *fp, const uint8_t *buf, size_t n, bool write)
{
    mb_t *mb = fp->mb;
    if (mb->mode == MB_MODE_TCP)
    {
        CHECK(buf >= fp->tcp_buf && buf + n <= fp->tcp_buf + TCP_BUF_SIZE);
    }
    else
    {
        CHECK(buf >= mb->ser.buf && buf + n <= mb->ser.buf + MB_SER_BUF_SIZE);
    }
    if (write)
    {
        /* Write data must come from the request, not from stale bytes. */
        CHECK(buf + n <= mb->frame + mb->frame_len);
    }
}

static void check_range(uint16_t address, uint16_t count)
{
    CHECK(count >= 1);
    CHECK(address >= 1);
    CHECK((uint32_t)address + count - 1 <= 0xFFFFu);
}

static mb_err_t cb_regs(fuzz_port_t *fp, uint8_t *buf, uint16_t address, uint16_t count, bool write)
{
    check_range(address, count);
    check_buffer(fp, buf, (size_t)count * 2, write);
    for (uint16_t i = 0; i < count; i++)
    {
        uint16_t a = (uint16_t)(address + i);
        if (write)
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
    return (address & 0x0F) == 0x0F ? MB_ENOREG : MB_OK;
}

static mb_err_t cb_bits(fuzz_port_t *fp, uint8_t *buf, uint16_t address, uint16_t count, bool write)
{
    check_range(address, count);
    size_t bytes = ((size_t)count + 7) / 8;
    mb_t *mb = fp->mb;
    bool in_serial = buf >= mb->ser.buf && buf < mb->ser.buf + MB_SER_BUF_SIZE;
    bool in_tcp = buf >= fp->tcp_buf && buf < fp->tcp_buf + TCP_BUF_SIZE;
    if (!(write && count == 1 && !in_serial && !in_tcp))
    {
        /* FC05 passes the coil value in a local buffer; everything else
         * must point into the frame. */
        check_buffer(fp, buf, bytes, write);
    }
    if (!write)
    {
        memset(buf, 0, bytes);
    }
    for (uint16_t i = 0; i < count; i++)
    {
        uint16_t a = (uint16_t)(address + i);
        if (write)
        {
            coils[a] = (uint8_t)((buf[i / 8] >> (i % 8)) & 1u);
        }
        else if (coils[a])
        {
            buf[i / 8] = (uint8_t)(buf[i / 8] | (1u << (i % 8)));
        }
    }
    return (address & 0x1F) == 0x1F ? MB_ETIMEDOUT : MB_OK;
}

static mb_err_t on_input(void *user, uint8_t *buf, uint16_t address, uint16_t count)
{
    return cb_regs(user, buf, address, count, false);
}
static mb_err_t on_holding(void *user, uint8_t *buf, uint16_t address, uint16_t count,
                           mb_reg_mode_t mode)
{
    return cb_regs(user, buf, address, count, mode == MB_REG_WRITE);
}
static mb_err_t on_coils(void *user, uint8_t *buf, uint16_t address, uint16_t count,
                         mb_reg_mode_t mode)
{
    return cb_bits(user, buf, address, count, mode == MB_REG_WRITE);
}
static mb_err_t on_discrete(void *user, uint8_t *buf, uint16_t address, uint16_t count)
{
    return cb_bits(user, buf, address, count, false);
}
static mb_err_t on_file(void *user, uint8_t *buf, uint16_t file, uint16_t record, uint16_t count,
                        mb_reg_mode_t mode)
{
    fuzz_port_t *fp = user;
    bool write = mode == MB_REG_WRITE;
    check_buffer(fp, buf, (size_t)count * 2, write);
    if (!write)
    {
        memset(buf, (uint8_t)(file ^ record), (size_t)count * 2);
    }
    return file == 0 ? MB_ENOREG : MB_OK;
}

static const mb_callbacks_t callbacks = {
    .input = on_input,
    .holding = on_holding,
    .coils = on_coils,
    .discrete = on_discrete,
    .file = on_file,
};

/* ------------------------------- driver -------------------------------- */

#ifdef FUZZ_CHECK_FRAME_INTEGRITY
static uint8_t snap[MB_PDU_SIZE_MAX];
static uint16_t snap_len;
static bool snap_valid;
#endif

static void poll_once(fuzz_port_t *fp)
{
    mb_t *mb = fp->mb;
#ifdef FUZZ_CHECK_FRAME_INTEGRITY
    if (snap_valid && mb->ev_pending && mb->ev == MB_EV_EXECUTE)
    {
        CHECK(mb->frame_len == snap_len && memcmp(mb->frame, snap, snap_len) == 0);
    }
    snap_valid = false;
#endif
    (void)mb_poll(mb);
#ifdef FUZZ_CHECK_FRAME_INTEGRITY
    if (mb->ev_pending && mb->ev == MB_EV_EXECUTE && mb->frame_len <= sizeof(snap))
    {
        memcpy(snap, mb->frame, mb->frame_len);
        snap_len = mb->frame_len;
        snap_valid = true;
    }
#endif
}

static void transmit(fuzz_port_t *fp)
{
    if (fp->buffered)
    {
        for (int guard = 0; fp->tx_busy && guard < 64; guard++)
        {
            fp->tx_busy = false;
            (void)mb_port_on_tx_done(fp->mb);
        }
        return;
    }
    for (int guard = 0; fp->tx_en && guard < 1100; guard++)
    {
        (void)mb_port_on_tx_empty(fp->mb);
    }
}

static void run(fuzz_port_t *fp)
{
    for (int guard = 0; guard < 8; guard++)
    {
        if (!mb_event_pending(fp->mb) && !fp->tx_en && !fp->tx_busy)
        {
            break;
        }
        poll_once(fp);
        transmit(fp);
    }
}

static void receive(fuzz_port_t *fp, const uint8_t *data, size_t n, bool frame)
{
    if (!fp->rx_en)
    {
        return; /* port contract: nothing is delivered while rx is disabled */
    }
    if (frame)
    {
        (void)mb_port_on_rx_frame(fp->mb, data, (uint16_t)n);
    }
    else if (fp->buffered && n > 0)
    {
        (void)mb_port_on_rx_bytes(fp->mb, data, (uint16_t)n);
    }
    else
    {
        for (size_t i = 0; i < n && fp->rx_en; i++)
        {
            fp->rx_byte = data[i];
            (void)mb_port_on_rx(fp->mb);
        }
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 1)
    {
        return 0;
    }
    static const mb_mode_t modes[] = {MB_MODE_RTU, MB_MODE_ASCII, MB_MODE_TCP};
    mb_mode_t mode = modes[data[0] % 3];

    fuzz_port_t fp;
    memset(&fp, 0, sizeof(fp));
    fp.buffered = mode != MB_MODE_TCP && (data[0] & 0x04) != 0;
    fp.tcp_buf = malloc(TCP_BUF_SIZE);
    fp.mb = malloc(sizeof(mb_t)); /* heap, so ASan sees overruns past the instance */
    CHECK(fp.tcp_buf != NULL && fp.mb != NULL);

    mb_config_t cfg = {
        .mode = mode,
        .port = fp.buffered ? &buffered_ops : &byte_ops,
        .port_ctx = &fp,
        .callbacks = &callbacks,
        .user = &fp,
        .slave_address = SLAVE_ADDRESS,
        .baud_rate = 19200,
        .parity = MB_PAR_EVEN,
    };
    CHECK(mb_init(fp.mb, &cfg) == MB_OK);
    static const uint8_t id_data[MB_FUNC_OTHER_REP_SLAVEID_BUF - 2] = {0};
    CHECK(mb_set_slave_id(fp.mb, 0x42, true, id_data, sizeof(id_data)) == MB_OK);
    CHECK(mb_enable(fp.mb) == MB_OK);
    if (mode == MB_MODE_RTU && fp.timer_en)
    {
        fp.timer_en = false;
        (void)mb_port_on_timer(fp.mb); /* finish start-up */
    }
    run(&fp);

    size_t i = 1;
    while (i < size)
    {
        uint8_t op = data[i++] % 6;
        size_t n = 0;
        if (op == 0 || op == 4)
        {
            n = i < size ? data[i++] : 0;
            if (op == 4 && mode == MB_MODE_TCP && i < size)
            {
                n = (n << 1) | (data[i++] & 1u); /* TCP ADUs up to 511 bytes */
            }
            if (n > size - i)
            {
                n = size - i;
            }
        }
        switch (op)
        {
        case 0:
            if (mode != MB_MODE_TCP)
            {
                receive(&fp, &data[i], n, false);
            }
            break;
        case 1:
            if (fp.timer_en)
            {
                fp.timer_en = false; /* one-shot */
                (void)mb_port_on_timer(fp.mb);
            }
            break;
        case 2:
            poll_once(&fp);
            break;
        case 3:
            transmit(&fp);
            break;
        case 4:
            if (mode == MB_MODE_TCP)
            {
                /* A port never hands over more than its buffer holds. */
                size_t len = n < TCP_BUF_SIZE ? n : TCP_BUF_SIZE;
                memcpy(fp.tcp_buf, &data[i], len);
                fp.tcp_len = (uint16_t)len;
                fp.tcp_have = true;
                (void)mb_port_post_event(fp.mb, MB_EV_FRAME_RECEIVED);
            }
            else
            {
                receive(&fp, &data[i], n, true);
            }
            break;
        default:
            run(&fp);
            break;
        }
        i += n;
    }
    run(&fp);

    (void)mb_disable(fp.mb);
    (void)mb_close(fp.mb);
    free(fp.mb);
    free(fp.tcp_buf);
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

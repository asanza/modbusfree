# modbusfree

[![CI](https://github.com/asanza/modbusfree/actions/workflows/ci.yml/badge.svg)](https://github.com/asanza/modbusfree/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/asanza/modbusfree?include_prereleases)](https://github.com/asanza/modbusfree/releases)
[![License: Apache-2.0](https://img.shields.io/badge/license-Apache--2.0-blue.svg)](LICENSE)

modbusfree is a Modbus server (slave) stack for embedded systems. It
implements the Modbus Application Protocol over serial line (RTU and ASCII)
and over TCP/IP.

It descends from [FreeModbus](https://www.embedded-solutions.at/en/freemodbus/)
by Christian Walter, and version 2.0 is a clean break from it:

- **Multiple instances.** Every stack is an `mb_t` that you allocate. Run several
  serial buses, a TCP server, or both, in one firmware.
- **No global state.** The hardware layer is a table of function pointers with
  a context pointer, so one driver can serve several UARTs.
- **One header.** Applications and ports include `<modbusfree.h>` and nothing
  else.
- **Configured with CMake options**, or with a single config file for builds
  without CMake.
- **C99, no dynamic allocation**, no compiler extensions. Clean with
  `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion`.
- **A request runs exactly as it was checked.** The frame buffer belongs to
  either the receiver or `mb_poll()`, never both. A request the master
  gives up on is dropped, and a request that arrives while another executes
  is answered "slave busy" (exception 06).
- **TCP framing in the stack.** The port passes the raw stream in; the stack
  checks every MBAP header before it takes the rest, in its own buffer.
- **Access control and counters.** An optional `authorize()` callback sees
  every access before any data is touched, and `mb_get_stats()` counts what
  happened on the bus, following the Modbus diagnostics counters.
- **Tested.** More than 500 Unity test cases check the wire behaviour of every
  function code in all three transports, plus parsing, timing, error handling
  and fault injection. They run under AddressSanitizer and UndefinedBehaviorSanitizer.
- Bugs from FreeModbus 1.x are fixed (see [Changelog.txt](Changelog.txt)).
  Valid requests get the same answers as in FreeModbus 1.x.

## Getting it

- **Releases:** [GitHub releases](https://github.com/asanza/modbusfree/releases)
  provide the source tree, and `modbusfree-<version>-embedded.zip` with only
  `src/`, `include/` and the license files, for adding to a firmware project.
- **CMake:** use `FetchContent` or `add_subdirectory` (see below).

## Building

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build          # host builds only
```

In your project:

```cmake
include(FetchContent)
FetchContent_Declare(modbusfree
    GIT_REPOSITORY https://github.com/asanza/modbusfree.git
    GIT_TAG v2.0.0)
set(MODBUSFREE_TCP ON)                  # options, before making it available
FetchContent_MakeAvailable(modbusfree)  # or add_subdirectory, or find_package(modbusfree 2)

target_link_libraries(app PRIVATE modbusfree::modbusfree)
```

Cross-compiling for Cortex-M:

```sh
cmake -S . -B build-arm -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/arm-none-eabi.cmake \
      -DMODBUSFREE_CPU_FLAGS="-mcpu=cortex-m4 -mthumb"
```

The library compiles to about 4.2 KB (TCP only), 5.4 KB (RTU only) or 7.4 KB
(all transports) of Cortex-M4 code at `-Os`. The library has no globals: its
RAM is one `mb_t` per instance, 388 bytes with the default configuration (RTU
and ASCII), mostly the 256-byte frame buffer; 356 bytes without ASCII; 340
bytes in a TCP-only build, where the port no longer needs a buffer of its own.
The built-in handlers live in flash. The counters take 22 bytes and about 300
bytes of code; `MODBUSFREE_STATS=OFF` removes them.

For a small data model, `MODBUSFREE_PDU_SIZE_MAX` shrinks the frame buffer:
an RTU-only instance with a 64-byte PDU, no custom handlers and no counters
takes 128 bytes. Reads whose response would not fit, and requests too long for
the buffer, are then answered with exception 03 (illegal data value).

## Configuration

Everything is a CMake option. The build writes the values into a generated
`modbusfree_config.h`, which is installed next to `modbusfree.h`, so the
library and the code using it always agree on the layout of `mb_t`.

| Option | Default | |
|---|---|---|
| `MODBUSFREE_RTU`, `MODBUSFREE_ASCII`, `MODBUSFREE_TCP` | `ON`, `ON`, `OFF` | Transports |
| `MODBUSFREE_FUNC_FC01` … `MODBUSFREE_FUNC_FC23` | `ON` (FC20 and FC21 `OFF`) | Built-in function codes 01, 02, 03, 04, 05, 06, 15, 16, 17, 20, 21, 23 |
| `MODBUSFREE_PDU_SIZE_MAX` | 253 | Largest PDU accepted and sent (12..253); the frame buffer is this plus 3 (serial) or 7 (TCP) bytes |
| `MODBUSFREE_HANDLERS_MAX` | 4 | Custom handlers per instance (0..127); the built-in ones need no slot |
| `MODBUSFREE_ASCII_TX_CHUNK` | 32 | Largest block passed to `serial_send()` in ASCII mode (1..513) |
| `MODBUSFREE_ASCII_TIMEOUT_SEC` | 1 | ASCII character timeout (1..3 s) |
| `MODBUSFREE_RTU_TX_COMPLETE_EMPTY` | `OFF` | Turn on if your UART interrupt means "transmission complete" rather than "transmit register empty" |
| `MODBUSFREE_ASSERT` | `ON` | Internal consistency checks with `assert()` |
| `MODBUSFREE_STATS` | `ON` | Per-instance counters for `mb_get_stats()` |
| `MODBUSFREE_BUILD_TESTS` | top level, not cross-compiling | Unity tests (fetched on configure) |
| `MODBUSFREE_WARNINGS_AS_ERRORS` | `OFF` | `-Werror` |
| `MODBUSFREE_INSTALL` | top level | Install rules |

**Without CMake** (Keil, IAR, MPLAB, a plain Makefile): copy
[`include/modbusfree_config.example.h`](include/modbusfree_config.example.h)
to `modbusfree_config.h` somewhere on your include path, edit it, and compile
the files in `src/` with `include/` on the include path. The example lists
every option with its default and the matching CMake option. CMake generates
its config from the same file, so the two cannot drift apart.

## Using the stack

```c
#include <modbusfree.h>

static uint16_t holding[100];

/* Addresses start at 1: protocol address 0 is passed as 1. */
static mb_err_t on_holding(void *user, const mb_request_t *req, uint8_t *buf)
{
    uint16_t *regs = user;
    if (req->address < 1 || req->address - 1 + req->count > 100)
    {
        return MB_ENOREG; /* sent as "illegal data address" */
    }
    for (uint16_t i = 0; i < req->count; i++, buf += 2)
    {
        uint16_t *r = &regs[req->address - 1 + i];
        if (req->mode == MB_REG_READ)
        {
            buf[0] = (uint8_t)(*r >> 8);
            buf[1] = (uint8_t)*r;
        }
        else
        {
            *r = (uint16_t)(buf[0] << 8 | buf[1]);
        }
    }
    return MB_OK;
}

/* Optional: writes only while the maintenance key is turned, never by
 * broadcast. Asked before any data is read or written. */
static mb_err_t authorize(void *user, const mb_request_t *req)
{
    (void)user;
    if (req->mode == MB_REG_WRITE && (req->broadcast || !maintenance_key_on()))
    {
        return MB_ENOREG;
    }
    return MB_OK;
}

static const mb_callbacks_t callbacks = {.authorize = authorize, .holding = on_holding};
static mb_t bus1;

int main(void)
{
    mb_config_t cfg = {
        .mode = MB_MODE_RTU,
        .port = &uart_port_ops,   /* your port, see below */
        .port_ctx = &uart1,
        .callbacks = &callbacks,
        .user = holding,
        .slave_address = 10,
        .baud_rate = 19200,
        .parity = MB_PAR_EVEN,
    };
    if (mb_init(&bus1, &cfg) != MB_OK || mb_enable(&bus1) != MB_OK)
    {
        error();
    }
    for (;;)
    {
        (void)mb_poll(&bus1);
    }
}
```

Every callback gets an `mb_request_t`: the function code, the unit it was
sent to, whether it is a broadcast, the table, read or write, the first
address, the count and, for file records, the file number. If a data callback
is not set (`NULL`), its function codes answer "illegal function". Callback
and `authorize()` errors map to exceptions:

- `MB_ENOREG` → illegal data address;
- `MB_ETIMEDOUT` → slave busy;
- anything else → slave device failure.

Registers are big endian in `buf`. Coils and discrete inputs are packed eight
per byte, with the lowest address in the least significant bit.

`authorize()` is asked for every access the built-in functions make, before
any data is touched: a request that needs several accesses (FC23, several
file records) is checked completely first, so a refused read never leaves a
write behind. Broadcasts only run write functions; reads by broadcast are
ignored.

A second bus is a second `mb_t` with its own `port_ctx`, callbacks and slave
address. Instances share nothing.

Other API calls:

- `mb_register_handler(mb, fc, handler)` adds or replaces a function code
  handler on one instance, and `NULL` removes it. Handlers get the request
  (`mb_request_t`) and the PDU. The built-in handlers (`mb_func_*`) are
  public, so you can wrap them. Each custom handler, including one that
  replaces a built-in, takes one of `MODBUSFREE_HANDLERS_MAX` slots; removing
  or restoring a built-in takes none. `authorize()` does not cover custom
  handlers.
- `mb_get_stats(mb, &stats)` and `mb_clear_stats(mb)` read and reset the
  counters: frames seen, checksum errors, exceptions sent, requests for this
  server, requests without a response, busy replies, overruns, requests
  cancelled because the master moved on, dropped responses, refused accesses,
  and port contract violations.
- `mb_set_slave_id(mb, data, len)` sets the Report Slave ID (FC17) answer:
  slave id, run indicator and additional data. The stack keeps a reference,
  so `data` must stay valid; update it in place to change the run indicator.
- `mb_disable()` and `mb_close()` stop the instance and release the port.
- `mb_event_pending()` tells a bare-metal main loop whether it may sleep.

## Porting

A port is an `mb_port_ops_t` table, usually `const`, plus calls from your
interrupt handlers into the stack. Every function receives the `port_ctx` from
the configuration. The port interface section of
[`modbusfree.h`](include/modbusfree.h) documents the full contract.

**Serial (RTU and ASCII):**

| Operation | |
|---|---|
| `serial_init(ctx, baud, data_bits, parity, stop_bits)` | Configure the UART (8 data bits for RTU, 7 for ASCII) |
| `serial_enable(ctx, rx, tx)` | Enable or disable the receive and transmit-empty interrupts |
| `serial_get_byte` / `serial_put_byte` | Read or write the data register (byte mode) |
| `serial_send(ctx, data, len)` | Optional: buffered transmission, replaces `serial_put_byte` |
| `timer_init(ctx, timeout_50us)` | Prepare a one-shot timer in 50 µs ticks |
| `timer_enable` / `timer_disable` | Start (or restart) or stop the timer |
| `serial_close`, `timer_close` | Optional, called by `mb_close()` |
| `delay_ms` | Optional, needed if `tx_delay_ms` is set |

From your interrupt handlers, call:

```c
void USART1_IRQHandler(void)
{
    if (rx_not_empty) mb_port_on_rx(&bus1);        /* stack calls serial_get_byte */
    if (tx_empty)     mb_port_on_tx_empty(&bus1);  /* stack calls serial_put_byte */
}
void TIM2_IRQHandler(void)
{
    clear_flag();
    mb_port_on_timer(&bus1);
}
```

Each returns `true` when an event was posted, so an RTOS port can request a
context switch.

**Buffered serial I/O (DMA, FIFOs):** a port can move whole blocks instead of
taking one interrupt per character, for either direction or both.

- *Transmit:* provide `serial_send`. The stack hands over an RTU frame in one
  block, and an ASCII frame in blocks of up to `MB_SER_TX_CHUNK` characters
  (`MODBUSFREE_ASCII_TX_CHUNK`, 32 by default). Call `mb_port_on_tx_done(mb)` when a block has completely left
  the transmitter, including the last stop bit, so that an RS-485 driver can
  be switched back safely.
- *Receive:* call `mb_port_on_rx_bytes(mb, data, len)` with whatever has
  arrived, for example on a FIFO threshold or an idle-line interrupt. It is the
  same as one `mb_port_on_rx()` per character. If the hardware detects the end
  of a frame itself (an RTU receiver timeout of 3.5 characters), call
  `mb_port_on_rx_frame(mb, data, len)` instead, and the frame is processed
  without waiting for the t3.5 timer.

```c
void USART1_IRQHandler(void)            /* idle line: DMA has the frame */
{
    uint16_t len = RX_BUF_SIZE - dma_rx_remaining();
    mb_port_on_rx_frame(&bus1, rx_buf, len);
    dma_rx_restart();
}
void DMA1_TX_Complete_IRQHandler(void)  /* wait for TC before releasing RS-485 */
{
    mb_port_on_tx_done(&bus1);
}
```

**TCP:** the stack frames the stream itself, so a port only moves bytes.
1. `tcp_init(ctx, port)` starts listening.
2. Pass whatever the client sends to `mb_port_on_tcp_data()`. The stack
   checks each MBAP header before it takes the rest of the ADU into its own
   buffer. It takes nothing while a request waits for its response and stops
   after each complete request, so keep what it did not take and offer it
   again after `mb_poll()`. `MB_EIO` means the data is not Modbus TCP: close
   the connection.
3. Call `mb_port_on_tcp_reset(mb)` when a client connects or disconnects.
4. `mb_poll()` executes the request and hands the response to `tcp_send()`.

```c
void on_receive(struct conn *c, const uint8_t *data, uint16_t len)
{
    uint16_t taken;
    if (mb_port_on_tcp_data(&c->mb, data, len, &taken) == MB_EIO)
    {
        conn_close(c);
        return;
    }
    conn_keep(c, data + taken, len - taken); /* offer again after mb_poll() */
}
```

An instance serves one connection at a time. For several clients, give each
connection its own instance; they can share the callbacks and the `user`
pointer. Set `tcp_unit_id` in the configuration to answer only one unit
identifier, for example in a gateway.

**Requests that overlap (serial):** the receiver stays on while a request
waits for `mb_poll()` and while it executes. A new frame that starts before
`mb_poll()` has picked up the request cancels it: the master has given up on
it. A frame that arrives while the request executes is not stored; the
stack checks it as it goes by, and if it is a valid request for this slave
it is answered with exception 06 (slave busy) once the line is free. Either
way, the response to a request the master has stopped waiting for is
dropped.

**Events and critical sections:**
- By default, each instance has a one-slot event store that a main loop polls.
- With an RTOS, provide `event_post` and `event_get` (for example a queue that
  `event_get` blocks on) and run `mb_poll()` in a task.
- Provide `enter_critical` and `exit_critical` to mask the instance's
  interrupts while the stack changes shared state.

## Migrating from FreeModbus 1.x

| FreeModbus 1.x | modbusfree 2.0 |
|---|---|
| `#include "mb.h"`, `port.h`, `mbconfig.h` | `#include <modbusfree.h>`; settings are CMake options or `modbusfree_config.h` |
| `eMBInit(mode, addr, port, baud, parity)`, `eMBTCPInit(port)` | `mb_init(&mb, &cfg)` |
| `eMBEnable`, `eMBDisable`, `eMBClose`, `eMBPoll` | `mb_enable`, `mb_disable`, `mb_close`, `mb_poll`, all taking `mb_t *` |
| `eMBSetSlaveID` | `mb_set_slave_id` |
| `eMBRegisterCB(fc, handler)` | `mb_register_handler(mb, fc, handler)`; handlers get `mb_t *` |
| global `eMBRegInputCB`, `eMBRegHoldingCB`, `eMBRegCoilsCB`, `eMBRegDiscreteCB` | `mb_callbacks_t` members `(user, const mb_request_t *req, buf)`; address, count and direction are in `req` (addresses are still 1-based) |
| handlers `eMBException fn(UCHAR *frame, USHORT *len)` | `mb_exception_t fn(mb_t *mb, const mb_request_t *req, uint8_t *pdu, uint16_t *len)` |
| `xMBTCPPortGetRequest`, `xMBTCPPortSendResponse`, framing in the port | `mb_port_on_tcp_data()`, `mb_port_on_tcp_reset()`, `tcp_send` op; the stack frames requests |
| `xMBPortSerialInit`, `vMBPortSerialEnable`, `xMBPortSerialGetByte`, ... | `mb_port_ops_t` members |
| `pxMBFrameCBByteReceived()`, `pxMBFrameCBTransmitterEmpty()`, `pxMBPortCBTimerExpired()` | `mb_port_on_rx(mb)`, `mb_port_on_tx_empty(mb)`, `mb_port_on_timer(mb)` |
| `xMBPortEventPost`, `xMBPortEventGet` | built in, or `event_post` / `event_get` ops |
| `ENTER_CRITICAL_SECTION`, `EXIT_CRITICAL_SECTION` | `enter_critical` / `exit_critical` ops |
| `MB_ASCII_TIMEOUT_WAIT_BEFORE_SEND_MS`, `MB_RTU_TIMEOUT_WAIT_BEFORE_SEND_MS` | `mb_config_t.tx_delay_ms` |
| `eMBErrorCode` values `MB_ENOERR`, ... | `mb_err_t` values `MB_OK`, ... (same numbering) |

## Tests

The tests in [`tests/`](tests) drive the stack through a simulated port, one
byte at a time.
- **Three flavours:** each test file is built three times: with the built-in
  event slot, with a port-provided event queue, and with buffered serial I/O.
- **Reduced configurations:** the `config_*` checks build the stack with
  single transports, no functions, small tables and so on. One of them builds
  from the example config, the way a non-CMake project does.
- **Pinned to FreeModbus:** the behavioural suite was first run against
  FreeModbus 1.6 to pin down its wire behaviour. Tests marked "Behaviour
  change" cover the 1.x bugs fixed here.

## Security

Modbus has no authentication, so anyone who can reach the bus or the TCP port
can read and write whatever your callbacks expose. The stack makes sure a
malformed request cannot do more than a well-formed one; protecting the
network and deciding what may be written is up to the product.

[SECURITY-REQUIREMENTS.md](SECURITY-REQUIREMENTS.md) has the threat model,
the requirements the stack meets and the tests that check them, and the
things a product that uses the stack must do (read the IA-xx items before
writing a port or callbacks). [`fuzz/`](fuzz) has a libFuzzer target that
runs on every pull request. To report a vulnerability, see
[SECURITY.md](SECURITY.md).

## Releasing

1. Set the version in `project()` in `CMakeLists.txt` and in the
   `MB_VERSION_*` macros in `include/modbusfree.h`. Configuring fails if they
   disagree.
2. Replace the first line of `Changelog.txt` with `YYYY-MM-DD modbusfree X.Y.Z`.
3. Commit, then tag and push: `git tag vX.Y.Z && git push origin vX.Y.Z`.

The Release workflow checks the tag against the project version and the
changelog, runs the full CI, and publishes a GitHub release with the source
archives, the embedded zip and their SHA-256 checksums. A tag with a suffix,
such as `v2.1.0-rc1`, is published as a pre-release and does not need a dated
changelog entry.

## License

modbusfree is licensed under the [Apache License 2.0](LICENSE).

It is derived from FreeModbus, Copyright (c) 2006-2018 Christian Walter, which
is distributed under the [BSD 3-Clause license](LICENSES/BSD-3-Clause.txt).
Files derived from FreeModbus keep that notice, and its terms continue to
apply to the code that came from it. See [NOTICE](NOTICE).

## References

- [FreeModbus](https://www.embedded-solutions.at/en/freemodbus/), the original
  project
- [Modbus specifications](https://modbus.org/specs.php)

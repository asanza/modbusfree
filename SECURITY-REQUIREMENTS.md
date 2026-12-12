# Security requirements and threat model

This file says what modbusfree has to protect, what it can be attacked with,
and what it must do about it. Every requirement has an ID (SR-xx for the
stack, IA-xx for the people who integrate it) and a list of the tests that
check it. CI runs `.github/scripts/check-trace.py`, which fails when a test
named here no longer exists, so the list cannot quietly go out of date.

Revision 0.2, 12 December 2026, for modbusfree 2.0.0.

## What the stack is

modbusfree is the first code in a device that touches bytes coming from an
RS-485 bus or a TCP connection. It frames and checks requests, then calls the
application's callbacks to read or write the data model.

Modbus itself has no authentication and no encryption. Anyone who can put
bytes on the bus or open a connection to the port can read and write whatever
the application exposes. The stack cannot change that. What it can do is make
sure that no request, however malformed, does more than a well-formed request
would.

## What we protect

| ID | Asset |
|---|---|
| A1 | Memory and control flow of the device. No input may write or read outside the buffers or change what code runs. |
| A2 | Availability. No input may crash, hang or reset the device, or leave the Modbus interface stuck. |
| A3 | Integrity of the data model. Only requests that passed every check reach the application, and exactly as they were received. |
| A4 | Memory contents. A response carries only what the application put in it for this request. |

## Who attacks, and how

The attacker is anyone who can send characters on the serial line or open a
TCP connection to the server. No credentials are needed, because Modbus has
none.

| ID | Threat | Assets |
|---|---|---|
| T1 | Malformed frames: wrong lengths, counts, byte counts or address ranges, aimed at overrunning a buffer | A1, A2, A4 |
| T2 | Oversized, truncated or endless frames, and noise | A2 |
| T3 | Characters sent while a request is being processed, to change it after it was checked | A3 |
| T4 | A flood of requests | A2 |
| T5 | Legitimate requests that write things the attacker should not write | A3 |
| T6 | Bugs in the port layer that each integrator writes (both published FreeModbus CVEs were in a port) | A1, A2 |

T5 is outside what a protocol stack can solve. It belongs to the network
design and to the application (IA-01, IA-03). T6 is covered by the port
contract in `modbusfree.h` and by IA-04 and IA-05.

Also out of scope are Modbus/TCP Security (TLS on port 802, not implemented),
confidentiality on the wire, physical attacks, and the code inside the
application's callbacks.

## Requirements on the stack

### SR-01 Frame size limits

The stack accepts RTU frames of 4 to 256 bytes, ASCII frames of 3 to 255
decoded bytes and TCP ADUs of 8 to 260 bytes. It drops anything else without
a response and without writing past the frame buffer. Threats T1 and T2,
IEC 62443-4-2 CR 3.5.

Met today. Checked by these tests:

- `tests/test_rtu.c` → test_frame_shorter_than_4_bytes_is_dropped, test_256_byte_frame_is_accepted, test_257_byte_frame_is_dropped
- `tests/test_ascii.c` → test_frame_shorter_than_3_bytes_is_dropped, test_maximum_frame_is_accepted, test_oversized_frame_is_dropped
- `tests/test_buffered_io.c` → test_rtu_oversized_frame
- `tests/test_tcp.c` → test_adu_without_function_code_is_dropped, test_maximum_pdu
- `fuzz/fuzz_modbusfree.c` (AddressSanitizer)

There is no unit test yet for a TCP ADU longer than 260 bytes. The fuzzer
covers it.

### SR-02 Checksum and address before anything else

The stack checks the RTU CRC or the ASCII LRC before it uses any field of a
frame, and it ignores frames addressed to another slave. Threats T1 and T2,
CR 3.5.

Met today. Checked by these tests:

- `tests/test_rtu.c` → test_bad_crc_is_dropped, test_frames_without_gap_merge_and_fail_crc
- `tests/test_ascii.c` → test_bad_lrc_is_dropped, test_invalid_hex_character_drops_frame
- `tests/test_buffered_io.c` → test_rtu_rx_frame_with_bad_crc
- `tests/test_dispatch.c` → test_request_for_other_slave_is_ignored

### SR-03 MBAP header

On TCP, the protocol identifier must be 0 and the length field must equal
the number of bytes received after it. Otherwise the ADU is dropped. Threat
T1, CR 3.5.

Met today. Checked by these tests:

- `tests/test_tcp.c` → test_non_modbus_protocol_id_is_dropped, test_mbap_length_must_match

### SR-04 Request fields

Before calling the application, each built-in function checks the request
length, the quantity and the byte count. The byte count must match both the
quantity and the number of bytes actually in the frame. A wrong quantity or
length is answered with exception 03. Threat T1, CR 3.5 and CR 3.7.

| Function | Quantity allowed |
|---|---|
| 01 Read coils, 02 Read discrete inputs | 1 to 2000 |
| 03 Read holding, 04 Read input registers | 1 to 125 |
| 05 Write single coil | value 0xFF00 or 0x0000 only |
| 15 Write multiple coils | 1 to 1968 |
| 16 Write multiple registers | 1 to 123 |
| 23 Read/write registers | read 1 to 125, write 1 to 121 |
| 20, 21 File records | one sub-request, reference type 6, up to 123 records |

Met today. Checked by these tests:

- `tests/test_func_holding.c` → test_fc03_read_126_registers_is_rejected, test_fc03_read_zero_registers_is_rejected, test_fc03_wrong_request_length_is_rejected, test_fc16_byte_count_must_match_register_count, test_fc16_byte_count_must_match_frame_length, test_fc23_write_count_122_is_rejected, test_fc23_byte_count_must_match_frame_length
- `tests/test_func_coils.c` → test_fc01_count_limits, test_fc05_invalid_value_is_rejected, test_fc15_count_limits, test_fc15_byte_count_must_match_frame_length
- `tests/test_func_input.c` → test_fc04_count_limits
- `tests/test_func_other.c` → test_fc20_record_length_overflow_is_rejected, test_fc21_data_must_match_frame_length, test_fc21_record_length_overflow_is_rejected
- `tests/test_robustness.c` → test_plausible_requests
- `fuzz/fuzz_modbusfree.c` (write data must lie inside the request)

### SR-05 Address range

A request whose last item would lie past protocol address 0xFFFE is answered
with exception 02 and never wraps around to 0. Callbacks always receive a
1-based address, a count of at least 1, and a buffer that holds exactly the
data for that count. Threat T1, CR 3.5.

Met today. Checked by these tests:

- `tests/test_func_holding.c` → test_fc03_last_address_does_not_wrap_to_zero, test_fc03_address_plus_count_beyond_64k_is_rejected
- `tests/test_func_coils.c` → test_coil_address_wrap_is_rejected
- `tests/test_func_input.c` → test_fc04_address_wrap_is_rejected
- `fuzz/fuzz_modbusfree.c` (callbacks abort on a bad address, count or buffer)

### SR-06 Responses fit the buffer

No response is longer than a 253-byte PDU. If a handler reports an impossible
length, the stack sends exception 04 instead. Threat T1, CR 3.5.

Met today. Checked by these tests:

- `tests/test_api_extended.c` → test_invalid_handler_response_becomes_device_failure
- `tests/test_func_holding.c` → test_fc03_read_125_registers_is_the_maximum
- `tests/test_func_other.c` → test_fc17_maximum_slave_id
- `fuzz/fuzz_modbusfree.c` (TCP buffer is exactly 260 bytes on the heap, so ASan sees any overrun)

### SR-07 Execute exactly what was checked

The request passed to the application is, byte for byte, the request that
passed SR-01 to SR-05. Characters that arrive between the check and the
execution must not change it. Threat T3, CR 3.1 and CR 3.5.

Met since revision 0.2. When a serial frame is complete, the stack holds
it. Characters that arrive before it has been answered or dropped are not
stored. If the master starts talking in that window, the request is still
executed exactly as it was checked, the response is dropped because the
master has moved on, and the new frame is lost (the master will repeat it).
A frame that is not going to be answered (bad checksum, another slave,
broadcast) frees the buffer straight away. The hold uses one byte that used
to be padding, so `sizeof(mb_t)` has not changed.

Before the fix, the receiver went back to idle as soon as a frame was
complete and stored new characters over the request still waiting to run.
Six characters with no CRC, addressed to another slave, could make the stack
write to a register that only that unchecked frame named. It did not need an
attacker. A master that timed out and moved on to the next slave, or a
second master on the bus, opened the same window. FreeModbus 1.x has the
same flaw, and so does the current EE-freemodbus `mbrtu.c`.

Checked by these tests:

- `tests/test_security_shared_buffer.c` → test_bytes_received_before_execution_do_not_change_the_request, test_response_is_dropped_and_the_next_request_answered, test_dropped_frames_release_the_buffer
- `fuzz/fuzz_modbusfree.c` (built with `-DFUZZ_CHECK_FRAME_INTEGRITY`)

### SR-08 Bounded work and memory

The stack uses no dynamic memory and no recursion. The work done per
character and per frame has a fixed upper bound that does not depend on
values inside the request. A flood can keep the stack busy but cannot
exhaust memory. Threat T4, CR 7.1 and CR 7.2.

Met today. Checked by:

- Code review (no `malloc`, no recursion, loops bounded by the frame size)
- `fuzz/fuzz_modbusfree.c` (libFuzzer's timeout and memory limits)

### SR-09 Recovery from any input

Whatever came before (noise, aborted frames, oversized frames, timeouts), the
next valid request is answered. Threat T2, CR 7.1.

Met today. Checked by these tests:

- `tests/test_robustness.c` → test_random_noise_on_the_line
- `tests/test_rtu.c` → test_noise_then_request
- `tests/test_ascii.c` → test_cr_without_lf_discards_frame, test_timeout_after_aborted_frame

### SR-10 No assertion reachable from the line

As long as the port keeps the port contract, no sequence of received data
and timer events can make an `assert()` fire. On a device an assertion is a
reset, which is a denial of service. Threats T1 and T2, CR 7.1.

Met today. Checked by:

- `fuzz/fuzz_modbusfree.c` (built with assertions on)
- `tests/test_robustness.c` → test_random_bytes

### SR-11 Known vulnerabilities

Each release is checked against published vulnerabilities and fixes in
FreeModbus and in similar stacks. Today there are two, CVE-2024-31504 and
CVE-2026-71263, both in the FreeModbus LINUXTCP demo port. modbusfree ships
no ports, so neither applies, but both are the kind of bug IA-04 asks port
writers to avoid. Threat T6, IEC 62443-4-1 SVV-3.

Met today. Checked by:

- Code review before each release

## Requirements on the integrator

The stack can only do its part. These are the things a product that uses it
must do. They also belong in the product's own threat model.

**IA-01 Protect the network.** Modbus has no authentication, so anyone who
reaches the bus or TCP port 502 can write. Put the device in a protected zone
(IEC 62443-3-3) and never expose the port to an untrusted network.

**IA-02 Check ranges in the callbacks.** The stack checks the protocol; the
application checks its own data model. A callback must refuse addresses it
does not have (return `MB_ENOREG`) and, on a read, fill exactly `count * 2`
bytes for registers or `(count + 7) / 8` bytes for bits, with unused bits
zero. File and record numbers for functions 20 and 21 are passed as
received, so the file callback must check them itself (the specification
allows record numbers 0 to 9999 only).

**IA-03 Decide what may be written.** The stack does not know which registers
matter for safety or configuration. The application refuses writes it does
not want.

**IA-04 Write the TCP port carefully.** The receive buffer must hold at least
260 bytes, because the response is built in place and the stack cannot check
its size. Check the MBAP length field against the buffer before reading the
rest of the ADU, and close the connection if it does not fit. Never report
more bytes than were received. Limit the number of connections and close idle
ones.

**IA-05 Respect the receiver switch.** Do not deliver characters while the
stack has the receiver disabled, including the echo of an RS-485 transceiver
whose receiver stays on while sending. Otherwise an assertion fires, or the
response being sent is overwritten.

**IA-06 Custom handlers check their own input.** A handler added with
`mb_register_handler()` gets the raw PDU and must apply SR-04 to SR-06 itself.

**IA-07 Plan for assertions.** `MODBUSFREE_ASSERT` is on by default, so an
internal inconsistency resets the device. Keep a watchdog, and decide whether
release builds keep assertions.

**IA-08 Broadcasts call read callbacks.** A request to address 0 is executed
but never answered, and this includes read functions. A read callback with
side effects (clear on read, for example) can therefore be triggered by a
broadcast.

**IA-09 TCP answers every unit ID.** A gateway that routes by unit ID must
filter it in its own code.

## How the stack is tested

| Layer | What it finds | Where it runs | IEC 62443-4-1 |
|---|---|---|---|
| Unit tests, 400+ cases under ASan and UBSan | Each requirement above, at its boundaries | CI, every push | SVV-1 |
| Coverage-guided fuzzing (`fuzz/`) | Memory errors, reachable assertions, broken callback promises, and SR-07 when built for it | ClusterFuzzLite on every pull request, 10 minutes; corpus replay in CI on every push | SVV-3 |
| Static analysis | Defects that need no input to show | clang analyzer, gcc `-fanalyzer` and cppcheck by hand today; CodeQL is free for public repositories and worth adding | SVV-3 |
| Black-box fuzzing and flood tests on hardware | Port bugs, timing, watchdog behaviour | Each product, with its real port | SVV-3 |
| Penetration test, independent testers | What the developers did not think of | Each product | SVV-4, SVV-5 |

## Results of the review on 12 December 2026

- All 54 test programs (the unit tests in their three flavours plus the
  configuration checks) pass with gcc under AddressSanitizer and UBSan.
- Five minutes of fuzzing on two cores ran about 26 million inputs across RTU,
  ASCII and TCP, byte and buffered I/O, with no crash, no assertion and no
  broken callback promise. The corpus reached about 88 % of the code regions.
  Most of what it missed is configuration and API error handling, which the
  unit tests cover.
- clang `--analyze`, gcc `-fanalyzer` and cppcheck report nothing.
- SR-07 was not met. The fuzzer found it on its own after about 22,000
  inputs (well under a second) once `FUZZ_CHECK_FRAME_INTEGRITY` was on.
- After the fix, all 57 test programs pass, and four more minutes of fuzzing
  with and without `FUZZ_CHECK_FRAME_INTEGRITY` (about 27 million inputs in
  total) found nothing.

## Keeping this file current

When a feature or a function code is added, add or change the requirement,
list its tests here, and let CI check that the tests exist. Read the file
again before each release, together with any new FreeModbus fixes.

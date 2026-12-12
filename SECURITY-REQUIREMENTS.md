# Security requirements and threat model

This file says what modbusfree has to protect, what it can be attacked with,
and what it must do about it. Every requirement has an ID (SR-xx for the
stack, IA-xx for the people who integrate it) and a list of the tests that
check it. CI runs `.github/scripts/check-trace.py`, which fails when a test
named here no longer exists, so the list cannot quietly go out of date.

Revision 0.3, 12 December 2026, for modbusfree 2.0.0.

## What the stack is

modbusfree is the first code in a device that touches bytes coming from an
RS-485 bus or a TCP connection. It frames and checks requests, then calls the
application's callbacks to read or write the data model.

Modbus itself has no authentication and no encryption. Anyone who can put
bytes on the bus or open a connection to the port can send any request. The
stack cannot change that. What it can do is make sure that no request,
however malformed, does more than a well-formed request would, and give the
application one place to decide which accesses it allows.

## What we protect

| ID | Asset |
|---|---|
| A1 | Memory and control flow of the device. No input may write or read outside the buffers or change what code runs. |
| A2 | Availability. No input may crash, hang or reset the device, or leave the Modbus interface stuck. |
| A3 | Integrity of the data model. Only requests that passed every check reach the application, exactly as they were received, and only the accesses the application allows. |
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

The stack gives the application a hook against T5 (SR-12), but deciding what
may be written belongs to the product and the network design (IA-01, IA-03).
Against T6, the stack now frames TCP itself (SR-03), so a port only moves
bytes, and it tolerates the most common serial port mistake (SR-10).

Out of scope are Modbus/TCP Security (TLS on port 802, not implemented),
confidentiality on the wire, physical attacks, and the code inside the
application's callbacks.

## Requirements on the stack

### SR-01 Frame size limits

The stack accepts RTU frames of 4 to 256 bytes, ASCII frames of 3 to 255
decoded bytes and TCP ADUs of 8 to 260 bytes. It drops anything else without
a response and without writing past the frame buffer. Threats T1 and T2,
IEC 62443-4-2 CR 3.5.

With `MODBUSFREE_PDU_SIZE_MAX` below 253, the frame buffer is smaller. A
frame within the limits above that does not fit it is not stored: it is
followed to its end, and a serial frame is checked with a running CRC or
LRC. If it is a valid request for this server, it is answered with exception
03 without being executed; otherwise it is dropped. Reads whose response
would not fit are answered with exception 03 before any data is accessed.

Met. Checked by these tests:

- `tests/test_rtu.c` → test_frame_shorter_than_4_bytes_is_dropped, test_256_byte_frame_is_accepted, test_257_byte_frame_is_dropped
- `tests/test_ascii.c` → test_frame_shorter_than_3_bytes_is_dropped, test_maximum_frame_is_accepted, test_oversized_frame_is_dropped
- `tests/test_buffered_io.c` → test_rtu_oversized_frame
- `tests/test_tcp.c` → test_adu_without_function_code_closes_the_connection, test_oversized_length_closes_the_connection, test_maximum_pdu
- `tests/small/test_small_pdu.c` → test_write_too_long_is_answered_without_executing, test_longest_modbus_request_is_answered, test_too_long_with_a_bad_checksum_is_dropped, test_longer_than_modbus_is_one_overrun, test_register_reads_are_limited_by_the_pdu, test_bit_reads_are_limited_by_the_pdu
- `fuzz/fuzz_modbusfree.c` (AddressSanitizer, buffer checks in the callbacks)

### SR-02 Checksum and address before anything else

The stack checks the RTU CRC or the ASCII LRC before it uses any field of a
frame, and it ignores frames addressed to another slave. Threats T1 and T2,
CR 3.5.

Met. Checked by these tests:

- `tests/test_rtu.c` → test_bad_crc_is_dropped, test_frames_without_gap_merge_and_fail_crc
- `tests/test_ascii.c` → test_bad_lrc_is_dropped, test_invalid_hex_character_drops_frame
- `tests/test_buffered_io.c` → test_rtu_rx_frame_with_bad_crc
- `tests/test_dispatch.c` → test_request_for_other_slave_is_ignored

### SR-03 TCP framing in the stack

The port hands the stack the raw TCP stream. The stack keeps the ADU in its
own buffer (260 bytes, or `MODBUSFREE_PDU_SIZE_MAX` + 7) and checks each MBAP header (protocol identifier 0,
length 2 to 254) before it takes the rest of the ADU. A bad header makes it
return `MB_EIO`, and the port closes the connection, because a TCP stream
cannot be resynchronised. The port never needs a buffer of its own, so the
kind of bug in both FreeModbus CVEs cannot happen in a port any more.
Threats T1 and T6, CR 3.5.

Met. Checked by these tests:

- `tests/test_tcp.c` → test_non_modbus_protocol_id_closes_the_connection, test_mbap_length_frames_the_stream, test_byte_by_byte_and_split_headers, test_pipelined_requests_wait_their_turn, test_reset_drops_a_partial_request
- `fuzz/fuzz_modbusfree.c` (TCP data in random blocks, resets)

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
| 20 Read file record | 1 to 35 sub-requests of 1 to 123 records, response at most 253 bytes |
| 21 Write file record | sub-requests that fill the frame exactly, at least 1 record each |

Every sub-request of a file record request is checked before any of them is
executed.

Met. Checked by these tests:

- `tests/test_func_holding.c` → test_fc03_read_126_registers_is_rejected, test_fc03_read_zero_registers_is_rejected, test_fc03_wrong_request_length_is_rejected, test_fc16_byte_count_must_match_register_count, test_fc16_byte_count_must_match_frame_length, test_fc23_write_count_122_is_rejected, test_fc23_byte_count_must_match_frame_length
- `tests/test_func_coils.c` → test_fc01_count_limits, test_fc05_invalid_value_is_rejected, test_fc15_count_limits, test_fc15_byte_count_must_match_frame_length
- `tests/test_func_input.c` → test_fc04_count_limits
- `tests/test_func_other.c` → test_fc20_response_must_fit, test_fc20_record_length_overflow_is_rejected, test_fc21_data_must_match_frame_length, test_fc21_record_length_overflow_is_rejected, test_fc21_nothing_is_written_if_a_sub_request_is_bad
- `tests/test_robustness.c` → test_plausible_requests
- `fuzz/fuzz_modbusfree.c` (write data must lie inside the request)

### SR-05 Address range

A request whose last item would lie past protocol address 0xFFFE is answered
with exception 02 and never wraps around to 0. File numbers must be 1 to
65535 and record numbers 0 to 9999, or the request gets exception 02. The
callbacks always receive a 1-based address, a count of at least 1, and a
buffer that holds exactly the data for that count. Threat T1, CR 3.5.

Met. Checked by these tests:

- `tests/test_func_holding.c` → test_fc03_last_address_does_not_wrap_to_zero, test_fc03_address_plus_count_beyond_64k_is_rejected
- `tests/test_func_coils.c` → test_coil_address_wrap_is_rejected
- `tests/test_func_input.c` → test_fc04_address_wrap_is_rejected
- `tests/test_func_other.c` → test_fc20_file_and_record_ranges
- `fuzz/fuzz_modbusfree.c` (callbacks abort on a bad address, count, file or buffer)

### SR-06 Responses fit the buffer

No response is longer than a 253-byte PDU. If a handler reports an impossible
length, the stack sends exception 04 instead. Threat T1, CR 3.5.

Met. Checked by these tests:

- `tests/test_api_extended.c` → test_invalid_handler_response_becomes_device_failure
- `tests/test_func_holding.c` → test_fc03_read_125_registers_is_the_maximum
- `tests/test_func_other.c` → test_fc17_maximum_slave_id, test_fc20_several_sub_requests
- `fuzz/fuzz_modbusfree.c` (the instance is on the heap, so ASan sees any overrun past it; every transmitted frame is checked)

### SR-07 Execute exactly what was checked

The request passed to the application is, byte for byte, the request that
passed SR-01 to SR-05. Characters that arrive before it has been answered
must not change it. Threat T3, CR 3.1 and CR 3.5.

Met since revision 0.3. The frame buffer has one owner at a time: the
receiver, or `mb_poll()` from the moment it picks up a request until the
response has been handed over. `mb_poll()` checks, executes and answers a
request in one step.

- On a serial line, a frame that starts while a request still waits for
  `mb_poll()` cancels that request and is received normally. The master has
  given up on the old request, so not running it is correct.
- A frame that arrives while a request executes is not stored. The stack
  follows it with a running checksum, and if it is a valid request for this
  slave, it is answered with exception 06 (slave busy) once the line is
  free. The response to the request that was executing is dropped, because
  the master has moved on.
- On TCP, the stack takes no data while a request is held, so pipelined
  requests wait with the port. A connection reset during execution drops the
  response.

FreeModbus 1.x has the flaw this fixes, and so does the current EE-freemodbus
`mbrtu.c`: there, characters that arrive before the request is executed are
stored over it.

Checked by these tests:

- `tests/test_security_shared_buffer.c` → test_new_frame_cancels_a_waiting_request, test_unchecked_characters_never_run, test_characters_during_execution_do_not_change_the_request, test_request_during_execution_is_answered_busy, test_request_still_arriving_after_execution_is_answered_busy, test_request_for_another_slave_during_execution_is_ignored, test_broadcast_during_execution_is_counted_as_cancelled, test_dropped_frames_release_the_buffer
- `tests/test_rtu.c` → test_request_is_dropped_when_master_sends_again
- `tests/test_tcp.c` → test_reset_during_execution_drops_the_response
- `fuzz/fuzz_modbusfree.c` (interrupts injected while callbacks run; the request must be a complete, checked frame and must not change)

### SR-08 Bounded work and memory

The stack uses no dynamic memory and no recursion. The work done per
character and per frame has a fixed upper bound that does not depend on
values inside the request. A flood can keep the stack busy but cannot
exhaust memory. The largest stack use is reading up to 35 file record
sub-requests, which copies 210 bytes; FC20 is off by default. Threat T4,
CR 7.1 and CR 7.2.

Met. Checked by:

- Code review (no `malloc`, no recursion, loops bounded by the frame size)
- `fuzz/fuzz_modbusfree.c` (libFuzzer's timeout and memory limits)

### SR-09 Recovery from any input

Whatever came before (noise, aborted frames, oversized frames, timeouts,
overlapping requests, resets), the next valid request is answered once the
line has been quiet. Threat T2, CR 7.1.

Met. Checked by these tests:

- `tests/test_robustness.c` → test_random_noise_on_the_line
- `tests/test_rtu.c` → test_noise_then_request
- `tests/test_ascii.c` → test_cr_without_lf_discards_frame, test_timeout_after_aborted_frame
- `fuzz/fuzz_modbusfree.c` (after every input, a valid request must be answered)

### SR-10 No assertion reachable from the line or from a port mistake

As long as the port keeps the port contract, no sequence of received data
and timer events can make an `assert()` fire. The most common contract
violation, characters delivered while the stack transmits (the echo of an
RS-485 transceiver whose receiver stays on), is dropped and counted instead
of asserted on. On a device an assertion is a reset, which is a denial of
service. Threats T1, T2 and T6, CR 7.1.

Met. Checked by:

- `tests/test_stats.c` → test_characters_while_transmitting_are_dropped_and_counted
- `fuzz/fuzz_modbusfree.c` (built with assertions on)
- `tests/test_robustness.c` → test_random_bytes

### SR-11 Known vulnerabilities

Each release is checked against published vulnerabilities and fixes in
FreeModbus and in similar stacks. Today there are two, CVE-2024-31504 and
CVE-2026-71263, both in the FreeModbus LINUXTCP demo port. modbusfree ships
no ports and frames TCP itself (SR-03), so neither applies. Threat T6,
IEC 62443-4-1 SVV-3.

Met. Checked by:

- Code review before each release

### SR-12 Access control hook

Before any data is read or written, the built-in functions ask the
application's optional `authorize()` callback about every access: the
table, read or write, the address range, the unit and whether it is a
broadcast. A request that needs several accesses (FC23, several file
records) is authorized completely before any of them is made, so a refused
read never leaves a write behind. A refusal is answered with the exception
the callback chooses and counted. Threat T5, CR 2.1.

Met. Checked by these tests:

- `tests/test_authorize.c` → test_callbacks_and_authorize_see_the_access, test_denials_map_to_exceptions, test_fc23_is_authorized_completely_before_the_write, test_file_writes_are_authorized_completely_first, test_broadcast_writes_can_be_refused, test_custom_handlers_get_the_request

### SR-13 Broadcasts only write

A request to serial address 0 is never answered, so the built-in read
functions (01, 02, 03, 04, 17, 20, 23) do nothing for it, and no read
callback is called. Threats T3 and T5, CR 3.5.

Met. Checked by these tests:

- `tests/test_authorize.c` → test_broadcast_reads_are_not_executed
- `tests/test_dispatch.c` → test_broadcast_write_is_executed_without_response, test_broadcast_errors_are_not_answered
- `fuzz/fuzz_modbusfree.c` (a read callback for a broadcast aborts)

### SR-14 Counters for monitoring

Each instance counts what it sees, following the counters of the Modbus
diagnostics function where one exists: frames, checksum errors, exceptions,
requests for this server, requests without a response, busy replies,
overruns, cancelled requests, dropped responses, refused accesses and port
contract violations. The application reads them with `mb_get_stats()`, so a
product can notice an attack or a wiring fault. The stack does not offer
FC08 itself, because its "force listen only mode" lets anyone on the bus
silence a device. CR 6.2 and CR 2.8.

Met. Checked by these tests:

- `tests/test_stats.c` → test_counters_follow_the_traffic, test_bad_frames_are_counted, test_clear
- `tests/test_tcp.c` → test_unit_id_filter

## Requirements on the integrator

The stack can only do its part. These are the things a product that uses it
must do. They also belong in the product's own threat model.

**IA-01 Protect the network.** Modbus has no authentication, so anyone who
reaches the bus or TCP port 502 can send requests. Put the device in a
protected zone (IEC 62443-3-3) and never expose the port to an untrusted
network.

**IA-02 Check ranges in the callbacks.** The stack checks the protocol,
including file and record numbers; the application checks its own data
model. A callback must refuse addresses it does not have (return
`MB_ENOREG`) and, on a read, fill exactly `count * 2` bytes for registers
and records, or `(count + 7) / 8` bytes for bits, with unused bits zero.

**IA-03 Decide what may be written.** The stack does not know which registers
matter for safety or configuration. Use `authorize()` to refuse the writes
the product does not want, for example everything except during
maintenance, and writes by broadcast.

**IA-04 Feed TCP correctly.** Pass the client's data to
`mb_port_on_tcp_data()`, keep what it did not take and offer it again after
`mb_poll()`, close the connection when it returns `MB_EIO`, and call
`mb_port_on_tcp_reset()` on every connect and disconnect. Use one instance
per connection, limit the number of connections, and close idle ones.

**IA-05 Respect the receiver switch.** Do not deliver characters while the
stack has the receiver disabled. The stack drops them and counts them
(SR-10), but they still cost interrupt time, and a port that does this
probably has other timing problems.

**IA-06 Custom handlers check their own input.** A handler added with
`mb_register_handler()` gets the raw PDU and must apply SR-04 to SR-06
itself. `authorize()` does not cover it, and it must do nothing for a
broadcast if it only reads.

**IA-07 Plan for assertions.** `MODBUSFREE_ASSERT` is on by default, so an
internal inconsistency resets the device. Keep a watchdog, and decide whether
release builds keep assertions.

**IA-08 Watch the counters.** A rising count of checksum errors, overruns,
cancelled requests or refused accesses means an attack, a wiring fault or a
misconfigured master. Read them with `mb_get_stats()` and report them where
the product reports other events.

**IA-09 Set the TCP unit identifier where it matters.** By default the
server answers every unit identifier. A gateway, or a device that shares an
address space with others, sets `tcp_unit_id` so it ignores requests for
units it does not serve.

## How the stack is tested

| Layer | What it finds | Where it runs | IEC 62443-4-1 |
|---|---|---|---|
| Unit tests, 500+ cases under ASan and UBSan | Each requirement above, at its boundaries | CI, every push | SVV-1 |
| Coverage-guided fuzzing (`fuzz/`) | Memory errors, reachable assertions, broken callback promises, requests changed during execution, malformed responses, a stack that stops answering | ClusterFuzzLite on every pull request, 10 minutes; corpus replay in CI on every push | SVV-3 |
| Static analysis | Defects that need no input to show | clang analyzer, gcc `-fanalyzer` and cppcheck by hand today; CodeQL is free for public repositories and worth adding | SVV-3 |
| Black-box fuzzing and flood tests on hardware | Port bugs, timing, watchdog behaviour | Each product, with its real port | SVV-3 |
| Penetration test, independent testers | What the developers did not think of | Each product | SVV-4, SVV-5 |

## Review results

**12 December 2026, revision 0.1.** All 54 test programs passed with gcc
under AddressSanitizer and UBSan. Five minutes of fuzzing (about 26 million
inputs) found no crash. clang `--analyze`, gcc `-fanalyzer` and cppcheck
reported nothing. SR-07 was not met: the fuzzer found the shared buffer
flaw on its own, after about 22,000 inputs, once it checked for it.

**12 December 2026, revision 0.3.** After the design changes (one owner of
the frame buffer, busy replies, TCP framing in the stack, `authorize()`,
counters, broadcast and file record rules), all 64 test programs pass with
gcc and clang under ASan and UBSan, and in a Release build. The library
builds without warnings for Cortex-M0+, M4 and M33. Five minutes of fuzzing
on two cores (about 18 million inputs), with interrupts injected while
requests execute and every oracle above on, found nothing. The fuzz corpus
reaches 99 % of the regions of the new serial ownership code and 89 % of the
library.

## Keeping this file current

When a feature or a function code is added, add or change the requirement,
list its tests here, and let CI check that the tests exist. Read the file
again before each release, together with any new FreeModbus fixes.

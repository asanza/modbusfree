# Security policy

## Reporting a vulnerability

Please report security problems privately, through GitHub's "Report a
vulnerability" button on the Security tab of this repository. Do not open a
public issue for them.

Include the version or commit, the transport (RTU, ASCII or TCP), and the
bytes that trigger the problem if you have them. A fuzzer input or a failing
test is ideal.

You can expect an answer within 14 days. Fixed vulnerabilities are published
as GitHub security advisories, with a CVE where one is warranted, and the
reporter is credited unless they prefer not to be.

## Supported versions

| Version | Security fixes |
|---|---|
| 2.x | Yes |
| FreeModbus 1.x | No, use 2.x |

## What counts as a vulnerability

Anything that lets a Modbus request, or characters on the line, break the
requirements in [SECURITY-REQUIREMENTS.md](SECURITY-REQUIREMENTS.md). That
includes reading or writing outside a buffer, crashing or hanging the stack,
hitting an assertion, and executing a request other than the one checked. Bugs in a
port or an application's callbacks are not vulnerabilities in modbusfree,
but please tell us if the port contract made them easy to write.

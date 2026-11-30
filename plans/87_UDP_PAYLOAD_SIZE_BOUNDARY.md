# UDP payload size boundary

## Decision

Use a single runtime payload ceiling of 65,507 bytes for UDP sends and receives.
This is the maximum UDP payload that fits in a normal IPv4 packet after the
minimum IPv4 header (20 bytes) and UDP header (8 bytes) are accounted for.

Although the UDP length field permits a 65,527-byte payload in isolation, that
upper range is not portable to ordinary IPv4 datagrams. A single cross-family
limit avoids a destination-family-dependent public contract and avoids
accepting data that the local IPv4 stack must reject with `EMSGSIZE`/
`WSAEMSGSIZE`. IPv6 jumbograms are outside this runtime contract.

## Runtime behavior

- Payloads up to and including 65,507 bytes are eligible for send and receive.
- A send larger than the limit is rejected synchronously before native socket
  I/O or queue insertion. No partial datagram is accepted.
- Receive storage uses the same maximum. A datagram exceeding the receive
  capacity is discarded and reported as `truncated`; partial bytes are never
  published as a complete event.
- Rejection of an oversized send does not close or poison the socket.

## Regression

`flvm#136` verifies a byte-exact 65,507-byte inbound event, a byte-exact
65,507-byte outbound datagram, rejection of 65,508 bytes, and successful
subsequent small-datagram delivery using the same socket.

## Validation boundary

The native harness is validated on the current POSIX workspace. Termux and
Windows/Winsock execution remain separate validation items.

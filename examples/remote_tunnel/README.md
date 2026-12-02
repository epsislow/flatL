
## Remote UDP echo

`remote_udp_echo_tunnel.fl` sends a UDP datagram through the FLEditor Remote Tunnel and verifies the `pong:ping` reply. Configure an exact UDP route for `127.0.0.1:8053` to Remote Tunnel and allow that destination in the relay policy.

## Multiple simultaneous UDP sockets

`remote_udp_multiplex_tunnel.fl` opens two independent UDP sockets, sends one request from each before waiting for either reply, and verifies that both responses return to the correct socket over separate FLT1 channels.

'use strict';

const net = require('node:net');

const host = process.env.FLAT_TUNNEL_ECHO_HOST || '127.0.0.1';
const port = Number(process.env.FLAT_TUNNEL_ECHO_PORT || 8000);

if (!Number.isInteger(port) || port < 1 || port > 65535) {
  console.error(`Invalid FLAT_TUNNEL_ECHO_PORT: ${process.env.FLAT_TUNNEL_ECHO_PORT}`);
  process.exit(2);
}

const server = net.createServer((socket) => {
  const peer = `${socket.remoteAddress || 'unknown'}:${socket.remotePort || 0}`;
  console.log(`Client connected: ${peer}`);

  socket.on('data', (data) => {
    console.log(`Received ${data.length} bytes from ${peer}: ${data.toString('utf8')}`);
    // Echo the exact bytes; do not add a prefix or assume message boundaries.
    if (!socket.write(data)) {
      console.log(`Backpressure while echoing to ${peer}`);
    }
  });

  socket.on('end', () => console.log(`Client half-closed: ${peer}`));
  socket.on('close', () => console.log(`Client disconnected: ${peer}`));
  socket.on('error', (error) => console.error(`Client socket error (${peer}): ${error.message}`));
});

server.on('error', (error) => {
  console.error(`TCP echo server error: ${error.message}`);
  process.exitCode = 1;
});

server.listen(port, host, () => {
  console.log(`TCP echo listening on ${host}:${port}`);
  console.log('Echo mode: exact byte-for-byte response. Press Ctrl+C to stop.');
});

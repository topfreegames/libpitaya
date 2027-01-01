const net = require('net');
const tls = require('tls');
const fs = require('fs');
const zlib = require('zlib');
const pkt = require('./packet.js');
const message = require('./message.js');

const HOST = '127.0.0.1';
const TCP_PORT = 4600;
const TLS_PORT = TCP_PORT+1;
const HEARTBEAT_INTERVAL = 6;

const RESPONSE = 0x02 << 1;
const PUSH = 0x03 << 1;
const ROUTE_COMPRESSED = 0x01;
const GZIP = 0x10;

// The answer to a request, by the route of the request: a message that the client can not decode.
const MALFORMED_MESSAGES = {
    // The header of zlib, and then no valid block.
    'response.broken_compression': (id) => [RESPONSE | GZIP, id, 0x78, 0x9C, 0xFF, 0xFF, 0xFF, 0xFF],
    // All of the body, and not the checksum at its end.
    'response.cut_compression': (id) => [RESPONSE | GZIP, id, ...zlib.deflateSync('{"a": 1}').slice(0, -4)],
    'push.broken_compression': () => [PUSH | GZIP, 1, 'a'.charCodeAt(0), 0x78, 0x9C, 0xFF, 0xFF, 0xFF, 0xFF],
    // The client has no dictionary of routes.
    'push.unknown_route_code': () => [PUSH | ROUTE_COMPRESSED, 0, 4, '{'.charCodeAt(0), '}'.charCodeAt(0)],
    // The route is shorter than the message, but longer than what is left of it after the first two bytes.
    'push.route_too_long': () => [PUSH, 3, 'a'.charCodeAt(0), 'b'.charCodeAt(0)],
};

function processPacket(packet, clientSocket) {
    switch (packet.type) {
    case pkt.PacketType.Handshake:
        pkt.sendHandshakeResponse(clientSocket);
        break;

    case pkt.PacketType.Data:
        const [msg, decodeError] = message.decode(packet.data);
        if (decodeError) {
            throw decodeError;
        }
        console.log(`Sending the malformed message ${msg.route}`);
        clientSocket.write(pkt.encode(pkt.PacketType.Data, Buffer.from(MALFORMED_MESSAGES[msg.route](msg.id))));
        break;

    case pkt.PacketType.Heartbeat:
        pkt.sendHeartbeat(clientSocket);
        break;
    }
}

function onConnection(socket) {
    console.log('======= New Connection ========');

    socket.on('data', (buffer) => {
        for (const p of new pkt.RawPackets(buffer).decode()) {
            processPacket(p, socket);
        }
    });

    socket.on('end', () => console.log('Client disconnected'));
    socket.on('error', () => console.log('Client disconnected with error'));
}

const tlsOptions = {
    key: fs.readFileSync('../../fixtures/server/pitaya.key'),
    cert: fs.readFileSync('../../fixtures/server/pitaya.crt'),
    rejectUnauthorized: false,
};

net.createServer(onConnection).listen(TCP_PORT, HOST, () => {
    console.log(`TCP server on ${HOST}:${TCP_PORT}`);
});

tls.createServer(tlsOptions, onConnection).listen(TLS_PORT, HOST, () => {
    console.log(`TLS server on ${HOST}:${TLS_PORT}`);
});

pkt.encodeHanshakeAndHeartbeatResponse(HEARTBEAT_INTERVAL);

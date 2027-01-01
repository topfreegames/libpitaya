const net = require('net');
const tls = require('tls');
const fs = require('fs');
const pkt = require('./packet.js');
const message = require('./message.js');

const HOST = '127.0.0.1';
const TCP_PORT = 4700;
const TLS_PORT = TCP_PORT+1;
// The client closes a connection that is silent for 6 heartbeats.
const HEARTBEAT_INTERVAL = 1;

const RESPONSE = 0x02 << 1;
const ERROR = 0x20;
const PIECES = 30;

// How many clients sent the handshake of Pitaya.
let handshakes = 0;
// How many messages with the route 'many' came.
let many = 0;

// What a route of a request does. A request with a different route gets no answer.
const ROUTES = {
    'handshakes': (connection, id) => {
        connection.socket.write(response(id, Buffer.from(`${handshakes}`)));
    },
    'echo': (connection, id) => connection.socket.write(response(id, Buffer.from('{}'))),
    'empty.error': (connection, id) => connection.socket.write(response(id, Buffer.alloc(0), ERROR)),
    'many': () => many++,
    'many.count': (connection, id) => {
        connection.socket.write(response(id, Buffer.from(`${many}`)));
        many = 0;
    },
    // One message that takes 9 seconds: no heartbeat can go out between its pieces.
    'slow.answer': (connection, id) => {
        connection.stopHeartbeats();
        const whole = response(id, Buffer.alloc(PIECES * 1000, 'a'));
        const size = Math.ceil(whole.length / PIECES);
        let sent = 0;
        connection.timer = setInterval(() => {
            connection.socket.write(whole.slice(sent, sent + size));
            sent += size;
            if (sent >= whole.length) {
                connection.startHeartbeats();
            }
        }, 300);
    },
    'silence': (connection) => connection.stopHeartbeats(),
};

function response(id, body, flags = 0) {
    const head = [RESPONSE | flags];
    // 7 bits of the id in each byte, the low ones first.
    for (; id > 0x7f; id >>= 7) {
        head.push((id & 0x7f) | 0x80);
    }
    head.push(id);
    return pkt.encode(pkt.PacketType.Data, Buffer.concat([Buffer.from(head), body]));
}

class Connection {
    constructor(socket) {
        this.socket = socket;
        this.buffer = Buffer.alloc(0);
        // Without it, the system keeps the second of two short answers until the client confirms the first one: 40 ms.
        socket.setNoDelay(true);
        socket.on('data', (buffer) => {
            this.buffer = Buffer.concat([this.buffer, buffer]);
            this.readPackets();
        });
        socket.on('close', () => this.stopHeartbeats());
        socket.on('error', () => console.log('Client disconnected with error'));
    }

    // A packet can come in more than one part.
    readPackets() {
        while (this.buffer.length >= pkt.HEADER_LENGTH) {
            const end = pkt.HEADER_LENGTH + this.buffer.readIntBE(1, 3);
            if (this.buffer.length < end) {
                return;
            }
            this.process({type: this.buffer[0], data: this.buffer.slice(pkt.HEADER_LENGTH, end)});
            this.buffer = this.buffer.slice(end);
        }
    }

    process(packet) {
        switch (packet.type) {
        case pkt.PacketType.Handshake:
            handshakes++;
            this.answerHandshake(JSON.parse(packet.data).user);
            break;

        case pkt.PacketType.HandshakeAck:
            this.startHeartbeats();
            break;

        case pkt.PacketType.Data:
            const [msg, decodeError] = message.decode(packet.data);
            if (decodeError) {
                throw decodeError;
            }
            if (ROUTES[msg.route]) {
                ROUTES[msg.route](this, msg.id);
            }
            break;
        }
    }

    // What the client puts into `user` tells what it gets. Something else there gets no answer.
    answerHandshake(user) {
        if (!user) {
            pkt.sendHandshakeResponse(this.socket);
        } else if (user.answer) {
            this.socket.write(pkt.encode(pkt.PacketType.Handshake, Buffer.from(user.answer, 'hex')));
        } else if (user.depth) {
            this.socket.write(pkt.encode(pkt.PacketType.Handshake, Buffer.alloc(user.depth, '[')));
        } else if (user.kicks) {
            this.socket.write(Buffer.concat(Array(user.kicks).fill(pkt.encode(pkt.PacketType.Kick))));
        }
    }

    // As the real server: it does not answer a heartbeat, it sends its own ones.
    startHeartbeats() {
        this.stopHeartbeats();
        this.timer = setInterval(() => pkt.sendHeartbeat(this.socket), HEARTBEAT_INTERVAL * 1000);
    }

    stopHeartbeats() {
        clearInterval(this.timer);
    }
}

const tlsOptions = {
    key: fs.readFileSync('../../fixtures/server/pitaya.key'),
    cert: fs.readFileSync('../../fixtures/server/pitaya.crt'),
    rejectUnauthorized: false,
};

net.createServer((socket) => new Connection(socket)).listen(TCP_PORT, HOST, () => {
    console.log(`TCP server on ${HOST}:${TCP_PORT}`);
});

tls.createServer(tlsOptions, (socket) => new Connection(socket)).listen(TLS_PORT, HOST, () => {
    console.log(`TLS server on ${HOST}:${TLS_PORT}`);
});

pkt.encodeHanshakeAndHeartbeatResponse(HEARTBEAT_INTERVAL);

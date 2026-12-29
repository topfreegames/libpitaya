"""A Pitaya server with TLS 1.3, for test_pitaya_key.gd: tls_server.py <folder with pitaya.crt and pitaya.key> <process of the test>

It gives itself and the threads that the test starts later one processor together, and comes before them: thus it can answer before a client waits for
the answer. It writes its port, accepts each handshake, ends a connection at its first message, and ends when the test closes its input."""
import os
import socketserver
import ssl
import sys
import threading

HANDSHAKE, DATA = 1, 4
ANSWER = b'{"code":200,"sys":{"dict":{},"serializer":"json"}}'


class Connection(socketserver.StreamRequestHandler):
    def handle(self):
        while head := self.rfile.read(4):
            self.rfile.read(int.from_bytes(head[1:], "big"))
            if head[0] == HANDSHAKE:
                self.wfile.write(bytes([HANDSHAKE]) + len(ANSWER).to_bytes(3, "big") + ANSWER)
            elif head[0] == DATA:
                return


class Server(socketserver.ThreadingTCPServer):
    daemon_threads = True
    request_queue_size = 100

    def finish_request(self, request, address):
        request.settimeout(20)
        with context.wrap_socket(request, server_side=True) as connection:
            super().finish_request(connection, address)

    def handle_error(self, request, address):
        """A client that refuses the key ends the connection in its own way."""


context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
context.minimum_version = ssl.TLSVersion.TLSv1_3
context.load_cert_chain(sys.argv[1] + "/pitaya.crt", sys.argv[1] + "/pitaya.key")
test = int(sys.argv[2])
with open("/proc/self/stat") as stat:
    # The one where it is now: it was free.
    processor = {int(stat.read().split()[38])}
os.sched_setaffinity(0, processor)
os.sched_setaffinity(test, processor)
os.setpriority(os.PRIO_PROCESS, test, os.getpriority(os.PRIO_PROCESS, 0) + 9)
server = Server(("127.0.0.1", 0), Connection)
print(server.server_address[1], flush=True)
threading.Thread(target=server.serve_forever, daemon=True).start()
sys.stdin.read()

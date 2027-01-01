# Changelog

The version has the number of the libpitaya that is inside.

## 4.8.0-alpha.4

### Changed

- `docs/start.md` tells more about the order of the events at the end of a connection, a message whose route has no action, a message that the game holds until the connection is ready, and the heartbeat of the server.

### Fixed

- A game that called `disconnect_from_host()` at the moment when its connection became ready could still get `NETWORK_STATE_CONNECTED`. Now it gets only `NETWORK_STATE_DISCONNECTED`. A kick or a lost connection at the same moment gives no signal of its own either.
- An error of the server with an empty body wrote a failed assertion into the log.

## 4.8.0-alpha.3

### Fixed

- An answer to the handshake with a list in the place of an object, or with very many lists inside each other, ended the app. Now the client does not crash, and an answer that it cannot use fails with "Handshake Error".
- The client still used the data that came together with the end of a connection: two kicks gave their signals two times.

## 4.8.0-alpha.2

### Fixed

- The client could read and write behind the end of the answer to the handshake, if the JSON in it was broken. Now the connection fails with "Handshake Error".
- A compressed body whose end is missing counted as complete. Now the connection ends with "Decode Error".
- A kick before the connection was ready wrote a failed assertion into the log.
- An error of the server with a body that nobody can read wrote a word of the body into the log.

## 4.8.0-alpha.1

The first version: libpitaya for Godot, with the names of its client for Unity. [`docs/upgrade.md`](docs/upgrade.md) tells what is different.

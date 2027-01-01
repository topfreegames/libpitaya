# Changelog

The version has the number of the libpitaya that is inside.

## 4.8.0-alpha.2

### Fixed

- The client could read and write behind the end of the answer to the handshake, if the JSON in it was broken. Now the connection fails with "Handshake Error".
- A compressed body whose end is missing counted as complete. Now the connection ends with "Decode Error".
- A kick before the connection was ready wrote a failed assertion into the log.
- An error of the server with a body that nobody can read wrote a word of the body into the log.

## 4.8.0-alpha.1

The first version: libpitaya for Godot, with the names of its client for Unity. [`docs/upgrade.md`](docs/upgrade.md) tells what is different.

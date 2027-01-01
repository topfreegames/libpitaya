# Pitaya: rules for agents of a game

This folder is a package that the game installed. **Do not change a file here**: the next install takes the change away, and the libraries in `bin/` do not
get it. Change the game. If the package does not do what its documents tell, write an [issue](https://github.com/topfreegames/libpitaya/issues) with the version of the
package, the system, and steps with no name or address of the game: each person can read it.

| To know | Read |
|---|---|
| how to connect, send and receive, and what you must know first | [`docs/start.md`](docs/start.md) |
| each class, function, signal and constant | `source/extension/doc_classes/*.xml`, the same text as the help of the editor (F1) |
| TLS, and a pinned key | [`docs/certificates.md`](docs/certificates.md) |
| what is different from the client for Unity | [`docs/upgrade.md`](docs/upgrade.md) |
| what the code really does | [`source/README.md`](source/README.md): the source of the libraries in `bin/`. The game does not compile it |
| what changed in each version | [`CHANGELOG.md`](CHANGELOG.md) |

- The classes are `PitayaClient`, `PitayaError` and `PitayaNetworkError`. They come from the library, so no script declares them, and no autoload is necessary.
- A game has one object for each connection. The connection ends with the last reference to the object, so keep it in a variable.
- The package has no rule of its own for a message, a time limit or a reconnection: each one is a rule of libpitaya, the same as in Unity.
- The editor does not show `docs/` and `source/`, and no export takes them.

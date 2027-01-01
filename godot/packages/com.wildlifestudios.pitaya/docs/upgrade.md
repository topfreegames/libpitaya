# From the client for Unity

The names are the same, in the form of Godot. This table has only what a game must do in a different way.

| Unity | Godot | Why |
|---|---|---|
| `new PitayaClient(enableReconnect, certificateName, connectionTimeout)` | `PitayaClient.new()`, then `enable_reconnect`, `set_certificate_path()` and `connection_timeout` | A class of a GDExtension has no arguments in `new()` |
| `Connect(host, port, handshakeOpts)` | `connect_to_host(host, port, handshake_opts)` | `connect()` is a function of each object in Godot. `handshake_opts` is a `Dictionary` |
| `Disconnect()` | `disconnect_from_host()` | The same for `disconnect()` |
| `Dispose()` | Nothing, or `client = null` | The connection ends with the last reference |
| At `Dispose()`, each request with no answer gets the error `PIT-LIB-INT` | At `client = null`, it gets nothing. If the game needs the error, call `disconnect_from_host()`, and let the object go after `NETWORK_STATE_DISCONNECTED`: the request gets `PC_RC_RESET` | No signal comes from an object that is not there |
| `NetWorkStateChangedEvent` | The signal `network_state_changed` | |
| `PitayaNetWorkState`, `PitayaClientState`, `PitayaLogLevel` | The enums `NetworkState`, `State` and `LogLevel`, with the same numbers | |
| `Request()`, `Notify()` and `OnRoute()` with a `string`, an `object` or an `IMessage` | `request()`, `notify()` and `on_route()` with a `PackedByteArray` | The game reads and writes the body. `serializer` tells the format |
| No way to know that a notify failed | The signal `notify_failed` | libpitaya tells it |
| No way to know what `enableReconnect` does | The signals `reconnect_started` and `reconnect_failed` | libpitaya tells it |
| `StaticPitayaBinding.SetCertificateName("server.crt")` | `set_certificate_path("res://server.crt")` | |
| `MainQueueDispatcher` | `auto_poll` and `poll()` | No object in the scene |
| The options of a reconnection and of the compression: only in C | `reconnect_*` and `disable_compression` | libpitaya has them |

At a kick, the two states come as in Unity: `NETWORK_STATE_KICKED`, then `NETWORK_STATE_DISCONNECTED`.

`PitayaError` and `PitayaNetworkError` have the same fields. The name of an error of libpitaya is in `code`, for example `PC_RC_TIMEOUT`.
An error of the server with a body that nobody can read has the code `PC_RC_SERVER_ERROR`. In Unity, the request gets nothing then.

The handshake tells the server the same values as in Unity: the platform, the version and the build number of the app. `libVersion` is the version of this package.

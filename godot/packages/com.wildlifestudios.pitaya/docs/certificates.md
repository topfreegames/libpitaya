# TLS and pinned keys

```gdscript
client.set_certificate_path("res://server.crt")
client.connect_to_host("game.example.com", 443)
```

`set_certificate_path()` turns TLS on and tells libpitaya which certificates to trust. The file has one certificate or more, in the PEM format
(`-----BEGIN CERTIFICATE-----`). A server is good if its certificate, or the issuer of it, is in the file.

- **Is the file in the app?** Godot takes a file `*.crt` into the app by itself. For a different ending, for example `*.pem`, write it into the filter for other files
  of the export preset. If the file is not there, `set_certificate_path()` gives an error.
- **The trust is for all objects of the app**, and a second call adds to it. There is no function to take one away.
- **libpitaya does not compare the name in the certificate with the host.** So a server with any certificate of a trusted issuer is good. Do not trust a public issuer,
  which gives a certificate to everybody. Trust the one of your own servers, or pin the key too.
- **The system does not help.** libpitaya does not use the certificates of the phone.

## Pin the key of the server

```gdscript
PitayaClient.add_pinned_public_key_from_certificate_file("res://server.crt")
```

With one key or more, a connection with TLS is good only if the server has one of these keys. The keys are for all objects of the app, and there is place for 10. Add the
next key of the server before the server changes to it: an old app cannot connect after the change without it.

`skip_key_pin_check(true)` stops the check. After `clear_pinned_public_keys()` the check is still on, and no server is good.

**Known defect:** libpitaya can accept a server with a different key if its first answer comes very early
([#112](https://github.com/topfreegames/libpitaya/issues/112)). The check of the certificate itself is not affected.

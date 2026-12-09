# Release configuration template

`SPLITWEB.INI` in this directory is the clean configuration shipped with a binary release
(`docs/RELEASING.md`). It holds only the `[network]` keys the client reads (`transport`,
`server`, `port`); `home` is omitted, so the client starts without requesting a page (its
default is empty). The file has no comments: the client reads it through the Windows profile
functions and comment syntax was not verified for the template.

| Key | Value | Meaning |
|---|---|---|
| `transport` | `plaintext` | the only transport in this version; not encrypted |
| `server` | `127.0.0.1` | placeholder: set it to the address of the machine running the Splitweb server |
| `port` | `8091` | development port of the plaintext channel |

Rules:

- The user sets `server` on an isolated development network (Settings, Connection, or by
  editing the file).
- Never ship private addresses, host names or synthetic fixture homes (for example
  `scene.invalid/...`) in a release.
- The unencrypted connection is for isolated development networks only: never for the
  Internet, credentials or sensitive browsing.

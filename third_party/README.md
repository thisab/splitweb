# Third-party code

Code from other projects, vendored unchanged and kept apart from Splitweb's MIT-licensed
code. Each directory keeps its upstream licence and notices, a `PROVENANCE` file (source,
version, SHA-256, files kept and excluded, local changes) and an `UPSTREAM.sha256` manifest
of the upstream files. Policy: `THIRD_PARTY.md`, D-129, D-132.

| Directory | Component | Licence | Use |
|---|---|---|---|
| `zlib/` | zlib 1.3.2, inflate subset | Zlib | DEFLATE decoding (from C2d) |
| `libjpeg/` | IJG libjpeg 9f, decompressor subset | IJG | JPEG decoding (from C2d) |

`make check` compiles both subsets (set `WATCOM` for the OpenWatcom builds); `make verify`
checks the upstream files against their manifests. Upstream files are never edited: a
needed change goes into a configuration header or a compiler definition, recorded in
PROVENANCE.

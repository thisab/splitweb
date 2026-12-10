# Frozen protocol 0.3 scene generator (temporary)

A byte-identical copy of `client-win32/tests/gen_scenes.py` as it was at protocol 0.3, kept
while checkpoint C2 migrates the repository to protocol 0.4 one component at a time
(`docs/IMAGES.md` §10). The Win32 client's own fixtures moved to protocol 0.4 in C2f; the
synthetic server (`tools/synthetic/server.py`) and the network script generator
(`client-win32/tests/gen_net.py`) serve the same scenes over protocol 0.3 sessions and import
this copy until their migration in C2g. Do not change it; it is removed when C2 completes. It
lives one directory below `client-win32`, like `tests/`, so that its repository-relative paths
are unchanged.

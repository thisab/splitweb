#!/bin/sh
# Started by the driver in the browser's place (D-254, D-261): landlock.py restricts itself, then becomes the browser,
# with the same process number, open pipes and arguments.
exec "$SPLITWEB_START_PYTHON" -I -S -B "$SPLITWEB_START_PROGRAM" "$@"

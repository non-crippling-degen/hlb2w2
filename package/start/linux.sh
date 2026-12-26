#!/bin/sh
app=$(dirname "$(readlink -f "$0")")/app
exec "$app/python/bin/python3" -B "$app/launcher.py" "$@"

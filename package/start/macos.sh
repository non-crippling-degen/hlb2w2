#!/bin/sh
app=$(cd "$(dirname "$0")/../Resources/app" && pwd)
exec "$app/python/bin/python3" -B "$app/launcher.py" "$@"

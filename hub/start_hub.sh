#!/bin/sh
cd "$(dirname "$0")"
exec python3 saverelay_hub.py "$@"

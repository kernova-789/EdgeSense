#!/usr/bin/env bash
set -eu
cd -- "$(dirname -- "$0")/frontend"
exec ./start.sh "$@"

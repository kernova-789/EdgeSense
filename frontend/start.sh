#!/usr/bin/env bash
set -eu
cd -- "$(dirname -- "$0")"

edgesense_node="$(command -v node || true)"
if [ -z "$edgesense_node" ]; then
  for candidate in "$HOME"/.vscode-server/cli/servers/*/server/node; do
    if [ -x "$candidate" ] && "$candidate" -e 'const [a,b]=process.versions.node.split(".").map(Number);process.exit(a>=22||(a===20&&b>=19)?0:1)' 2>/dev/null; then
      edgesense_node="$candidate"
      break
    fi
  done
fi
if [ -z "$edgesense_node" ]; then
  echo "请安装 Node.js 22.12+，然后运行 npm ci 与 npm run dev。" >&2
  exit 1
fi
if [ ! -f node_modules/vite/bin/vite.js ]; then
  echo "请先运行 npm ci 安装前端依赖。" >&2
  exit 1
fi
exec "$edgesense_node" node_modules/vite/bin/vite.js --host 0.0.0.0 "$@"

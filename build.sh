#!/usr/bin/env bash
set -euo pipefail

mkdir -p public api
cp web/index.html web/styles.css web/app.js public/

if command -v g++ >/dev/null 2>&1; then
  echo "Compiling C++17 NNUE engine for Linux..."
  g++ -std=c++17 -O3 -msse4.2 -pthread engine/src/*.cpp -o api/engine
  chmod 755 api/engine
  ls -lh api/engine
else
  echo "WARNING: g++ not found in build environment"
  exit 1
fi

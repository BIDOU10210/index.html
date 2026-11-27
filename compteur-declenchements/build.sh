#!/usr/bin/env bash
# Compile les tests (machine locale) puis l'exécutable Windows (MinGW-w64).
#   Ubuntu/Debian : sudo apt install g++ g++-mingw-w64-x86-64-posix
set -euo pipefail
cd "$(dirname "$0")"

g++ -std=c++17 -Wall -Wextra -o /tmp/test_protocol tests/test_protocol.cpp
/tmp/test_protocol

x86_64-w64-mingw32-g++ -std=c++17 -O2 -Wall -Wextra -municode \
  -static -static-libgcc -static-libstdc++ \
  -o CompteurDeclenchements.exe src/main.cpp \
  -lole32 -loleaut32 -luuid -lshell32
x86_64-w64-mingw32-strip CompteurDeclenchements.exe
sha256sum CompteurDeclenchements.exe

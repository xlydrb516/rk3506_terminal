#!/bin/sh
set -eu

PROJECT="rk3506_terminal"
VERSION="${VERSION:-final}"
OUT_DIR="${OUT_DIR:-dist}"
PACKAGE="$OUT_DIR/${PROJECT}-${VERSION}.tar.gz"

mkdir -p "$OUT_DIR"
make clean

tar \
  --exclude="$OUT_DIR" \
  --exclude=".git" \
  --exclude="*.o" \
  --exclude="$PROJECT" \
  -czf "$PACKAGE" \
  README.md LICENSE Makefile src tools scripts ${EXTRA_DIRS:-}

echo "$PACKAGE"

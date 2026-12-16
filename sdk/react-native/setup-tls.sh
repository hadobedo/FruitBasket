#!/usr/bin/env bash
# Build mbedTLS for standalone apps and the T3 client.
set -eu
umask 077
: "${TMPDIR:?Set TMPDIR to a disk-backed scratch directory}"
sdk=${PS5_PAYLOAD_SDK:-"$HOME/.local/opt/ps5-payload-sdk"}
export LLVM_CONFIG=${LLVM_CONFIG:-$(command -v llvm-config)}
root="${RNPS5:-$TMPDIR/rnps5}/t3tls"
mkdir -p "$root"
cd "$root"
if [[ ! -f mbedtls-3.6.8.tar.bz2 ]]; then
  curl -fsSL https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.8/mbedtls-3.6.8.tar.bz2 -o mbedtls-3.6.8.tar.bz2
fi
echo 'bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b  mbedtls-3.6.8.tar.bz2' | sha256sum -c -
for target in host ps5; do
  if [[ ! -f "$target/library/Makefile" ]]; then
    mkdir -p "$target"
    tar -xjf mbedtls-3.6.8.tar.bz2 --strip-components=1 -C "$target"
  fi
done
make -C host/library -j4 static
make -C ps5/library -j4 static CC="$sdk/bin/prospero-clang" AR="$sdk/bin/prospero-ar" \
    CFLAGS='-O2 -ffunction-sections -fdata-sections -DMBEDTLS_NO_PLATFORM_ENTROPY'

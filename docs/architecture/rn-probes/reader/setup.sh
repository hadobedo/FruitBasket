#!/usr/bin/env bash
# Run once per test session. Keep private keys out of the source tree.
set -eu
umask 077
: "${TMPDIR:?Set TMPDIR to a disk-backed scratch directory}"
sdk=${PS5_PAYLOAD_SDK:-"$HOME/.local/opt/ps5-payload-sdk"}
export LLVM_CONFIG=${LLVM_CONFIG:-$(command -v llvm-config)}
base=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$TMPDIR/rnps5/mobile-deps"
cp "$base"/mobile-deps/package*.json "$TMPDIR/rnps5/mobile-deps/"
npm ci --prefix "$TMPDIR/rnps5/mobile-deps" --ignore-scripts --no-audit --no-fund
"$base/../../../../sdk/react-native/setup-tls.sh"
cd "$TMPDIR/rnps5/t3tls"
# Direct connections only need libmbedcrypto for the WebSocket handshake.
if [[ "${DIRECT:-0}" == 1 ]]; then exit 0; fi
mkdir -p session
cd session
if [[ ! -e key.pem && ! -e cert.pem ]]; then
  openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -keyout key.pem -out cert.pem -nodes \
    -days 1 -subj '/CN=fruitbasket.test' -addext 'subjectAltName=DNS:fruitbasket.test'
fi
openssl x509 -in cert.pem -checkend 1800 -noout || { echo 'Archive the expired session directory and rerun.'; exit 1; }
openssl x509 -in cert.pem -outform der | xxd -i -n pinned_cert >pin.h

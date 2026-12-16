#!/usr/bin/env bash
set -eu
R=$TMPDIR/rnps5; cd "$R"
export LLVM_CONFIG=/usr/bin/llvm-config; S=~/.local/opt/ps5-payload-sdk; RC=src/rn/packages/react-native/ReactCommon; CP=src/rn/packages/react-native/ReactCxxPlatform
OUT=${OUT:-$(mktemp -d "$R/probe/fabric.XXXXXXXX")}; mkdir -p "$OUT"; echo "Results: $OUT"
FL="-DFOLLY_NO_CONFIG=1 -DFOLLY_HAVE_CLOCK_GETTIME=1 -DFOLLY_USE_LIBCPP=1 -DFOLLY_CFG_NO_COROUTINES=1 -DFOLLY_MOBILE=1 -DFOLLY_HAVE_PTHREAD=1 -DFOLLY_HAVE_XSI_STRERROR_R=1 -DFMT_HEADER_ONLY=1 -DHERMES_V1_ENABLED=1 -DNDEBUG"
INC="-Icodegen/generated -I$RC -I$RC/jsi -I$RC/yoga -I$RC/callinvoker -I$RC/runtimeexecutor -I$RC/react/renderer/graphics/platform/cxx -I$RC/react/renderer/components/view/platform/cxx -I$RC/react/renderer/components/text/platform/cxx -I$RC/react/renderer/textlayoutmanager/platform/cxx -I$RC/react/renderer/components/scrollview/platform/cxx -I$RC/react/nativemodule/core -I$RC/reactperflogger -I$RC/logger -I$RC/oscompat -I$RC/jsiexecutor -I$RC/jsitooling -I$RC/jsinspector-modern/.. -I$RC/jserrorhandler/.. -I$RC/react/utils/platform/cxx -I$RC/react/renderer/imagemanager/platform/cxx -I$RC/runtimeexecutor/platform/cxx -I$CP -Isrc/hermes/API -Isrc/hermes/public -Isrc/folly -Isrc/fmt/include -Iinc-fabric2 -Iinc -Isrc/fast_float/include -I$RC/react/renderer/imagemanager -isystem inc-fabric2 -isystem inc"
DIRS="$*"; if [ -n "${FILES:-}" ]; then cp "$FILES" $OUT/files.txt; DIRS=; fi
[ -n "$DIRS" ] && for d in $DIRS; do find $d -name '*.cpp' -not -path '*/tests/*' -not -path '*/test/*' -not -path '*/platform/android/*' -not -path '*/platform/ios/*' -not -path '*/platform/tvos/*' -not -path '*/platform/macos/*' -not -path '*/jni/*' -not -name '*Test*.cpp' -not -name '*Benchmark*'; done | sort -u > $OUT/files.txt
wc -l < $OUT/files.txt
export S FL INC OUT
xargs -P 8 -I{} bash -c 'o=$OUT/$(echo {} | md5sum | cut -c1-10); if $S/bin/prospero-clang++ -std=c++20 -O1 -fexceptions -frtti -w $FL $INC -c {} -o $o.o 2> $o.err; then echo "OK {}"; else echo "FAIL {} $o.err"; fi' < $OUT/files.txt > $OUT/result.txt
echo "ok $(grep -c ^OK $OUT/result.txt) fail $(grep -c ^FAIL $OUT/result.txt)"

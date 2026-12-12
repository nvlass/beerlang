#!/bin/sh
# Build, test and (optionally) package one release variant. Used by CI and
# the release workflow; runs the same way locally.
#
#   scripts/ci-build.sh plain|cffi|static [dist]
#
#   plain   no CFFI
#   cffi    CFFI=1 (libffi linked statically on Linux)
#   static  STATIC=1: fully static musl binary; run it on Alpine
set -eu

variant="${1:?usage: ci-build.sh plain|cffi|static [dist]}"
package="${2:-}"

if [ -f /etc/alpine-release ]; then
    # busybox mktemp/env differ from what the tests use: add coreutils
    apk add --no-cache build-base bash perl coreutils >/dev/null
fi

case "$variant" in
    plain)  flags="" ; dist_variant="" ;;
    cffi)   flags="CFFI=1" ; dist_variant=""
            [ "$(uname -s)" = Linux ] && { flags="$flags FFI_STATIC=1"; dist_variant=cffi; } ;;
    static) flags="STATIC=1" ; dist_variant=static ;;
    *) echo "unknown variant: $variant" >&2; exit 2 ;;
esac

jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)

# shellcheck disable=SC2086
make -j"$jobs" $flags
./bin/beerlang --version
# shellcheck disable=SC2086
make -j"$jobs" test $flags
bash tests/smoke_test.sh
bash tests/spawned_io_test.sh
# shellcheck disable=SC2086
make test-install $flags

if [ "$package" = dist ]; then
    # shellcheck disable=SC2086
    make dist $flags DIST_VARIANT="$dist_variant"
fi

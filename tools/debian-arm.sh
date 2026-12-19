#!/bin/sh
# Optional, unprivileged toolchain for Debian 13 amd64. No system install.
set -eu
cd "$(dirname "$0")/.."
mkdir -p .local/deb .local/tmp
get() {
    url="https://deb.debian.org/debian/pool/main/$1"
    file=".local/$2.deb"
    if ! printf '%s  %s\n' "$3" "$file" | sha256sum -c --status; then
        curl --fail --location --retry 3 "$url" -o "$file"
    fi
    printf '%s  %s\n' "$3" "$file" | sha256sum -c -
    dpkg-deb -x "$file" .local/deb
}
get b/binutils-arm-none-eabi/binutils-arm-none-eabi_2.44-3+23+b1_amd64.deb binutils-arm-none-eabi c9c4944e54de852536b4f6a238a682c38a6243cdc2843dd1c4f587e046c0615b
get g/gcc-arm-none-eabi/gcc-arm-none-eabi_14.2.rel1-1_amd64.deb gcc-arm-none-eabi 99252fdda02ad134e8c3c344d3c843f7aa5c0d006e92a5b3d53daf4bd935b5d3
get n/newlib/libnewlib-arm-none-eabi_4.5.0.20241231-1_all.deb libnewlib-arm-none-eabi b444760d62896f03db89d6db94936929f300b72445763557fa94da32b7732f51
get n/newlib/libnewlib-dev_4.5.0.20241231-1_all.deb libnewlib-dev feb2ed49a464b0346e42c3506088a41025273bff5f8e6bc5777afeac3704b3c1
cd .local/deb/usr/lib/arm-none-eabi
test -e include || ln -s ../../include/newlib include
test -e lib || ln -s newlib lib

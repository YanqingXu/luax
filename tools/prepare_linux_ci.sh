#!/usr/bin/env bash
# The local runner is provisioned explicitly; jobs never upgrade its toolchain.
set -euo pipefail

source /etc/os-release
[[ "$ID" == ubuntu && "$VERSION_ID" == 24.04 ]] || {
    echo 'Luax CI requires Ubuntu 24.04.' >&2
    exit 1
}
[[ "$(uname -m)" == x86_64 && "$(uname -r)" == *microsoft-standard-WSL2* ]] || {
    echo 'Luax CI requires the local x86_64 WSL2 runner.' >&2
    exit 1
}
for tool in gcc-14 g++-14 clang-18 clang++-18 clang-19 clang++-19 \
    llvm-cov-18 llvm-profdata-18 clang-format clang-tidy cmake ninja python3 pwsh gh \
    git curl readelf sha256sum tar; do
    command -v "$tool" >/dev/null || { echo "Missing CI tool: $tool" >&2; exit 1; }
done
command -v clang-format-diff >/dev/null || command -v clang-format-diff-18 >/dev/null || {
    echo 'Missing clang-format-diff helper.' >&2
    exit 1
}
for package in libc++-18-dev libc++abi-18-dev libfuzzer-19-dev; do
    [[ "$(dpkg-query -W -f='${Status}' "$package")" == 'install ok installed' ]] || exit 1
done
python3 -c 'import sys; assert sys.version_info >= (3, 10), "Python 3.10+ required"'
printf 'Luax local CI: %s; %s\n' "$PRETTY_NAME" "$(uname -r)"
gcc-14 -dumpfullversion
clang++-18 --version | head -n 1
cmake --version | head -n 1

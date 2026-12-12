#!/usr/bin/env bash
# Only provision disposable GitHub VMs. Release and soak use prepare_linux_ci.sh.
set -euo pipefail

source /etc/os-release
if [[ ${RUNNER_ENVIRONMENT:-} != github-hosted || $ID != ubuntu || $VERSION_ID != 24.04 || $(uname -m) != x86_64 ]]; then
    echo 'Expected a GitHub-hosted Ubuntu 24.04 x64 runner.' >&2
    exit 1
fi

packages=(ninja-build)
case "${1:-}" in
    gcc-14)
        packages+=(gcc-14 g++-14)
        ;;
    clang-18)
        packages+=(clang-18 libc++-18-dev libc++abi-18-dev libclang-rt-18-dev)
        case "$GITHUB_JOB" in
            linux-coverage) packages+=(llvm-18) ;;
            linux-lint) packages+=(clang-format-18 clang-tidy-18) ;;
        esac
        ;;
    clang-19)
        packages+=(clang-19 libclang-rt-19-dev libfuzzer-19-dev)
        ;;
    *)
        echo 'Expected gcc-14, clang-18 or clang-19.' >&2
        exit 1
        ;;
esac

sudo apt-get -o Acquire::Retries=3 update
sudo apt-get -o Acquire::Retries=3 install --yes --no-install-recommends "${packages[@]}"
"$1" --version
cmake --version
ninja --version
python3 -c 'import sys; assert sys.version_info >= (3, 10), "Python 3.10+ required"'

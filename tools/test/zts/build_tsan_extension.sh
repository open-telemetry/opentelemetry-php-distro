#!/usr/bin/env bash
set -e -u -o pipefail
#set -x

source "tools/shared.sh"
verify_running_from_repo_root

PHP_VERSION="8.5"
NCPU="4"
# Keep in sync with the image used by tools/build/build_native.sh (moving the versions to project.properties is a separate follow-up)
NATIVE_BUILD_IMAGE="otel/opentelemetry-php-distro-dev:native-build-linux-x86-64-gcc15.2.0-v0.0.2-conancache-v0.0.2"

show_help() {
    echo "Usage: $0 [--php_version <version>] [--ncpu <n>]"
    echo
    echo "Builds the ZTS extension for one PHP version with ThreadSanitizer (-fsanitize=thread) in prod/native/_build/linux-x86-64-tsan"
    echo "and copies libtsan of the build image there. The debug symbols are not stripped, so that TSan reports are readable."
    echo "Used by test_threads.sh --tsan. Uses the same docker image and conan dependencies as ./tools/build/build_native.sh."
}

while [[ "$#" -gt 0 ]]; do
    case $1 in
        --php_version) PHP_VERSION="$2"; shift ;;
        --ncpu) NCPU="$2"; shift ;;
        --help) show_help; exit 0 ;;
        *) echo "Unknown parameter passed: $1"; show_help; exit 1 ;;
    esac
    shift
done

PHP_VERSION_NO_DOT="${PHP_VERSION//./}"
TSAN_FLAGS="-fsanitize=thread -fno-omit-frame-pointer"

# The repo is mounted at its host path (the existing build directories were configured there) and at /source.
# CMAKE_OBJCOPY=true: the post build step that strips the debug symbols into a separate file does nothing.
docker run --rm \
    -e CONAN_HOME=/home/build/.conan2 \
    -v "${PWD}:${PWD}" -v "${PWD}:/source" -w "${PWD}/prod/native" \
    "${NATIVE_BUILD_IMAGE}" sh -c "
        set -e
        bash ./building/install_dependencies.sh --build_output_path _build/linux-x86-64-release --build_preset linux-x86-64-release --build_type Release > /dev/null
        rm -rf _build/linux-x86-64-tsan
        mkdir -p _build/linux-x86-64-tsan
        cp -r _build/linux-x86-64-release/build _build/linux-x86-64-tsan/build
        cmake --preset linux-x86-64-release -B _build/linux-x86-64-tsan -DSKIP_CONAN_INSTALL=ON -DCMAKE_OBJCOPY=/bin/true \
            -DCMAKE_C_FLAGS='${TSAN_FLAGS}' -DCMAKE_CXX_FLAGS='${TSAN_FLAGS}'
        cmake --build _build/linux-x86-64-tsan --target opentelemetry_php_distro_${PHP_VERSION_NO_DOT}_zts -j${NCPU}
        cp -L /opt/php-distro-build-gcc/lib64/libtsan.so.2 _build/linux-x86-64-tsan/libtsan.so.2
    "

ls -la "prod/native/_build/linux-x86-64-tsan/extension/code/opentelemetry_php_distro_${PHP_VERSION_NO_DOT}_zts.so" "prod/native/_build/linux-x86-64-tsan/libtsan.so.2"

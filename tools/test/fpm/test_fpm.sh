#!/usr/bin/env bash
set -e -u -o pipefail
#set -x

source "tools/shared.sh"
verify_running_from_repo_root

BUILD_ARCHITECTURE="linux-x86-64"
PHP_VERSION="8.5"

show_help() {
    echo "Usage: $0 [--php_version <version>] [--build_architecture <arch>]"
    echo
    echo "Loads the (non-thread-safe) extension into PHP-FPM from the official php:<version>-fpm image and checks that telemetry reaches a mock collector"
    echo "with clear_env=yes (the default, FPM clears the environment of its workers) and with clear_env=no."
    echo
    echo "Requires the native build and _BUILT/php_code_for_packages."
    echo "Default: --php_version ${PHP_VERSION} --build_architecture ${BUILD_ARCHITECTURE}"
}

parse_args() {
    while [[ "$#" -gt 0 ]]; do
        case $1 in
            --php_version) PHP_VERSION="$2"; shift ;;
            --build_architecture) BUILD_ARCHITECTURE="$2"; shift ;;
            --help) show_help; exit 0 ;;
            *) echo "Unknown parameter passed: $1"; show_help; exit 1 ;;
        esac
        shift
    done
}

parse_args "$@"

PHP_VERSION_NO_DOT="${PHP_VERSION//./}"
BUILD_DIR="${PWD}/prod/native/_build/${BUILD_ARCHITECTURE}-release"
PHP_CODE_DIR="${PWD}/_BUILT/php_code_for_packages"
TEST_DIR="${PWD}/tools/test/fpm"

for _required in "${BUILD_DIR}/loader/code/opentelemetry_php_distro_loader.so" "${BUILD_DIR}/extension/code/opentelemetry_php_distro_${PHP_VERSION_NO_DOT}.so" "${BUILD_DIR}/extension/code/opentelemetry_php_distro_${PHP_VERSION_NO_DOT}_zts.so" "${PHP_CODE_DIR}/bootstrap_php_part.php"; do
    if [[ ! -e "${_required}" ]]; then
        echo "Missing ${_required} - build the native part and the php code first"
        exit 1
    fi
done

STAGE_DIR="$(mktemp -d)"
trap 'rm -rf "${STAGE_DIR}"' EXIT
cp "${BUILD_DIR}/loader/code/opentelemetry_php_distro_loader.so" "${BUILD_DIR}/extension/code/opentelemetry_php_distro_${PHP_VERSION_NO_DOT}.so" "${BUILD_DIR}/extension/code/opentelemetry_php_distro_${PHP_VERSION_NO_DOT}_zts.so" "${STAGE_DIR}/" # the loader picks the library that matches the thread safety of the PHP image (the official 8.6 FPM image is ZTS)

docker run --rm -e OTEL_PHP_BOOTSTRAP_PHP_PART_FILE=/code/bootstrap_php_part.php \
    -v "${STAGE_DIR}:/otel:ro" -v "${PHP_CODE_DIR}:/code:ro" -v "${TEST_DIR}:/test:ro" \
    "php:${PHP_VERSION}-fpm" sh /test/run_in_container.sh

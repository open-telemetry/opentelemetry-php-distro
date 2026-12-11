#!/usr/bin/env bash
set -e -u -o pipefail
#set -x

source "tools/shared.sh"
verify_running_from_repo_root

BUILD_ARCHITECTURE="linux-x86-64"
PHP_VERSION="8.5"
USE_TSAN="false"

show_help() {
    echo "Usage: $0 [--php_version <version>] [--build_architecture <arch>] [--long_lived_threads <n>] [--short_lived_threads_per_batch <n>] [--short_lived_batches <n>] [--inferred_spans] [--tsan]"
    echo
    echo "Loads the ZTS build of the extension (prod/native/_build/<arch>-release, php code from _BUILT/php_code_for_packages) into a ZTS PHP with the parallel"
    echo "extension and runs PHP code in many threads: long lived ones, and batches of short lived ones. Checks that every thread goes through the whole"
    echo "extension lifecycle, telemetry reaches a mock collector, and nothing is logged as a problem."
    echo
    echo "--tsan loads the ThreadSanitizer build (tools/test/zts/build_tsan_extension.sh) with libtsan preloaded and reports the data races TSan found."
    echo
    echo "Requires the native build and _BUILT/php_code_for_packages (build_php_code_for_packages.sh)."
    echo "Default: --php_version ${PHP_VERSION} --build_architecture ${BUILD_ARCHITECTURE}"
}

parse_args() {
    while [[ "$#" -gt 0 ]]; do
        case $1 in
            --php_version) PHP_VERSION="$2"; shift ;;
            --build_architecture) BUILD_ARCHITECTURE="$2"; shift ;;
            --long_lived_threads) export ZTS_TEST_LONG_LIVED_THREADS="$2"; shift ;;
            --short_lived_threads_per_batch) export ZTS_TEST_SHORT_LIVED_THREADS_PER_BATCH="$2"; shift ;;
            --short_lived_batches) export ZTS_TEST_SHORT_LIVED_BATCHES="$2"; shift ;;
            --inferred_spans) export ZTS_TEST_INFERRED_SPANS=true ;;
            --tsan) USE_TSAN=true ;;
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
TEST_DIR="${PWD}/tools/test/zts"

SO_DIR="${BUILD_DIR}/extension/code"
if [[ "${USE_TSAN}" == "true" ]]; then
    TSAN_BUILD_DIR="${PWD}/prod/native/_build/${BUILD_ARCHITECTURE}-tsan"
    SO_DIR="${TSAN_BUILD_DIR}/extension/code"
    if [[ ! -e "${TSAN_BUILD_DIR}/libtsan.so.2" ]]; then
        echo "Missing ${TSAN_BUILD_DIR}/libtsan.so.2 - run tools/test/zts/build_tsan_extension.sh first"
        exit 1
    fi
    export ZTS_TEST_TSAN=true
fi

for _required in "${BUILD_DIR}/loader/code/opentelemetry_php_distro_loader.so" "${SO_DIR}/opentelemetry_php_distro_${PHP_VERSION_NO_DOT}_zts.so" "${PHP_CODE_DIR}/bootstrap_php_part.php"; do
    if [[ ! -e "${_required}" ]]; then
        echo "Missing ${_required} - build the native part and the php code first"
        exit 1
    fi
done

STAGE_DIR="$(mktemp -d)"
trap 'rm -rf "${STAGE_DIR}"' EXIT
cp "${BUILD_DIR}/loader/code/opentelemetry_php_distro_loader.so" "${SO_DIR}/opentelemetry_php_distro_${PHP_VERSION_NO_DOT}_zts.so" "${STAGE_DIR}/"
if [[ "${USE_TSAN}" == "true" ]]; then
    cp "${TSAN_BUILD_DIR}/libtsan.so.2" "${STAGE_DIR}/"
fi

PHP_IMAGE="$(get_zts_php_docker_image "${PHP_VERSION}" glibc)"
TEST_IMAGE="otel-php-distro-zts-threads-test:${PHP_VERSION}"

docker build --build-arg "PHP_IMAGE=${PHP_IMAGE}" -t "${TEST_IMAGE}" "${TEST_DIR}"

docker_env_args=()
for _name in ZTS_TEST_LONG_LIVED_THREADS ZTS_TEST_SHORT_LIVED_THREADS_PER_BATCH ZTS_TEST_SHORT_LIVED_BATCHES ZTS_TEST_INFERRED_SPANS ZTS_TEST_TSAN ZTS_TEST_DUMP; do
    if [[ -n "${!_name:-}" ]]; then docker_env_args+=(-e "${_name}=${!_name}"); fi
done

# TSan needs personality(ADDR_NO_RANDOMIZE), which the default seccomp profile blocks
docker_extra_args=()
if [ "${USE_TSAN:-}" = "true" ]; then docker_extra_args+=(--security-opt seccomp=unconfined); fi
docker run --rm "${docker_env_args[@]}" "${docker_extra_args[@]}" \
    -v "${STAGE_DIR}:/otel:ro" -v "${PHP_CODE_DIR}:/code:ro" -v "${TEST_DIR}:/test:ro" \
    "${TEST_IMAGE}" sh /test/run_in_container.sh

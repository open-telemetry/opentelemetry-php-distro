#!/usr/bin/env bash
set -e -u -o pipefail
#set -x

source "tools/shared.sh"
verify_running_from_repo_root

BUILD_ARCHITECTURE="linux-x86-64"
PHP_VERSION="8.5"

show_help() {
    echo "Usage: $0 [--php_version <version>] [--build_architecture <arch>] [--requests <n>] [--concurrency <n>] [--log_features <FEATURE=LEVEL,...>] [--inferred_spans] [--queue_send_timeout <duration, e.g. 10ms>]"
    echo
    echo "Loads the ZTS build of the extension into Apache with mpm_event (mod_php built from a ZTS PHP), sends concurrent requests with a graceful restart"
    echo "in the middle, and checks that worker threads go through the extension lifecycle, forked children register at the coordinator, and nothing crashes."
    echo
    echo "Requires the native build and _BUILT/php_code_for_packages. The first run builds PHP from sources for the image (several minutes)."
    echo "Default: --php_version ${PHP_VERSION} --build_architecture ${BUILD_ARCHITECTURE}"
}

parse_args() {
    while [[ "$#" -gt 0 ]]; do
        case $1 in
            --php_version) PHP_VERSION="$2"; shift ;;
            --build_architecture) BUILD_ARCHITECTURE="$2"; shift ;;
            --requests) export ZTS_TEST_APACHE_REQUESTS="$2"; shift ;;
            --concurrency) export ZTS_TEST_APACHE_CONCURRENCY="$2"; shift ;;
            --log_features) export ZTS_TEST_LOG_FEATURES="$2"; shift ;;
            --inferred_spans) export ZTS_TEST_INFERRED_SPANS=true ;;
            --queue_send_timeout) export ZTS_TEST_QUEUE_SEND_TIMEOUT="$2"; shift ;;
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

for _required in "${BUILD_DIR}/loader/code/opentelemetry_php_distro_loader.so" "${BUILD_DIR}/extension/code/opentelemetry_php_distro_${PHP_VERSION_NO_DOT}_zts.so" "${PHP_CODE_DIR}/bootstrap_php_part.php"; do
    if [[ ! -e "${_required}" ]]; then
        echo "Missing ${_required} - build the native part and the php code first"
        exit 1
    fi
done

STAGE_DIR="$(mktemp -d)"
trap 'rm -rf "${STAGE_DIR}"' EXIT
cp "${BUILD_DIR}/loader/code/opentelemetry_php_distro_loader.so" "${BUILD_DIR}/extension/code/opentelemetry_php_distro_${PHP_VERSION_NO_DOT}_zts.so" "${STAGE_DIR}/"

PHP_IMAGE="$(get_zts_php_docker_image "${PHP_VERSION}" glibc)"
TEST_IMAGE="otel-php-distro-zts-apache-test:${PHP_VERSION}"

docker build --build-arg "PHP_IMAGE=${PHP_IMAGE}" -f "${TEST_DIR}/Dockerfile.apache" -t "${TEST_IMAGE}" "${TEST_DIR}"

docker_env_args=()
for _name in ZTS_TEST_APACHE_REQUESTS ZTS_TEST_APACHE_CONCURRENCY ZTS_TEST_LOG_FEATURES ZTS_TEST_INFERRED_SPANS ZTS_TEST_QUEUE_SEND_TIMEOUT; do
    if [[ -n "${!_name:-}" ]]; then docker_env_args+=(-e "${_name}=${!_name}"); fi
done

docker run --rm "${docker_env_args[@]}" \
    -v "${STAGE_DIR}:/otel:ro" -v "${PHP_CODE_DIR}:/code:ro" -v "${TEST_DIR}:/test:ro" \
    "${TEST_IMAGE}" sh /test/run_apache_in_container.sh

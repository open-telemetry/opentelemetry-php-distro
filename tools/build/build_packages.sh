#!/usr/bin/env bash
set -e -u -o pipefail
#set -x


source "tools/shared.sh"
verify_running_from_repo_root
source "tools/helpers/array_helpers.sh"
source "tools/read_properties.sh"
read_properties "project.properties" _PROJECT_PROPERTIES

PACKAGE_SHA="unknown"

show_help() {
    echo "Usage: $0 --package_version <version> --build_architecture <architecture> --package_goarchitecture <goarchitecture> [--package_sha <sha>] --package_types <types>"
    echo
    echo "Arguments:"
    echo "  --package_version        Required. Version of the package."
    echo "  --build_architecture     Required. Architecture of the native build. (eg. linux-x86-64)"
    echo "  --package_goarchitecture Required. Architecture of the package in Golang convention. (eg. amd64)"
    echo "  --package_sha            Optional. SHA of the package. Default is fetch from git commit hash or unknown if got doesn't exists."
    echo "  --package_types          Required. List of package types separated by spaces (e.g., 'deb rpm')."
    echo
    echo "Example:"
    echo "  $0 --package_version 1.0.0 --build_architecture linux-x86-64 --package_goarchitecture amd64 --package_types 'deb rpm'"
}

# Function to parse arguments
parse_args() {
    while [[ "$#" -gt 0 ]]; do
        case $1 in
            --package_version)
                PACKAGE_VERSION="$2"
                shift
                ;;
            --build_architecture)
                BUILD_ARCHITECTURE="$2"
                shift
                ;;
            --package_goarchitecture)
                PACKAGE_GOARCHITECTURE="$2"
                shift
                ;;
            --package_sha)
                PACKAGE_SHA="$2"
                shift
                ;;
            --package_types)
                PACKAGE_TYPES=($2)
                shift
                ;;
            --help)
                show_help
                exit 0
                ;;
            *)
                echo "Unknown parameter passed: $1"
                show_help
                exit 1
                ;;
        esac
        shift
    done
}

parse_args "$@"

if [[ -z "${PACKAGE_VERSION+x}" ]] || [[ -z "${BUILD_ARCHITECTURE+x}" ]] || [[ -z "${PACKAGE_GOARCHITECTURE+x}" ]] || [[ -z "${PACKAGE_TYPES+x}" ]]; then
    echo "Error: Missing required arguments."
    show_help
    exit 1
fi

sanitize_package_version_for_type() {
    local version="${1:?}"
    local pkg_type="${2:?}"

    case "${pkg_type}" in
        "deb")
            # Debian version field does not allow underscore characters.
            echo "${version//_/-}"
            ;;
        *)
            echo "${version}"
            ;;
    esac
}

test_package() {
    local -r _PKG_TYPE="$1"
    local -r _PKG_FILENAME="$2"
    local -r _DOCKER_PLATFORM="$3"
    local -r _SCOPE_NAME="$4"
    local -r _PHP_VERSION_NO_DOT="$5"
    local -r _THREAD_SAFETY="${6:-nts}" # nts or zts
    local -r _PHP_VERSION=$(convert_no_dot_to_dot_separated_version "${_PHP_VERSION_NO_DOT}")

    get_php_docker_image() {
        local -r _libc="$1"
        local -r _official_nts_image="$2"
        if [ "${_THREAD_SAFETY}" == "zts" ]; then
            get_zts_php_docker_image "${_PHP_VERSION}" "${_libc}"
        else
            get_nts_php_docker_image "${_PHP_VERSION}" "${_libc}" "${_official_nts_image}"
        fi
    }

    echo "${_PKG_FILENAME}"

    echo "Starting ${_PKG_FILENAME} smoke test on PHP ${_PHP_VERSION} (${_THREAD_SAFETY})"
    echo "Running on platform ${_DOCKER_PLATFORM}";

    local TEST_LICENSE_FILES="sh /source/packaging/test/checkLicenseFiles.sh"

    case "${_PKG_TYPE}" in
        "apk")
            local INSTALL_SMOKE="apk add --allow-untrusted --verbose --no-cache  /source/_BUILT/packages/${_PKG_FILENAME} && php /source/packaging/test/smokeTest.php ${_SCOPE_NAME}"
            local UNINSTALL_SMOKE="apk del --verbose --no-cache opentelemetry-php-distro && php /source/packaging/test/smokeTestUninstalled.php ${_SCOPE_NAME}"
            docker run --rm \
                --platform "${_DOCKER_PLATFORM}" \
                -v "${PWD}:/source" \
                -e OTEL_PHP_LOG_LEVEL_STDERR=error \
                "$(get_php_docker_image musl "php:${_PHP_VERSION}-alpine")" sh -c "ls /source/_BUILT/packages && ${INSTALL_SMOKE} && ${TEST_LICENSE_FILES} && ${UNINSTALL_SMOKE} && ls -alR /opt/opentelemetry/php/distro"
        ;;
        "deb")
            local INSTALL_SMOKE="dpkg -i  /source/_BUILT/packages/${_PKG_FILENAME} && php /source/packaging/test/smokeTest.php ${_SCOPE_NAME}"
            local UNINSTALL_SMOKE="dpkg --purge opentelemetry-php-distro && php /source/packaging/test/smokeTestUninstalled.php ${_SCOPE_NAME}"
            docker run --rm \
                --platform "${_DOCKER_PLATFORM}" \
                -v "${PWD}:/source" \
                -e OTEL_PHP_LOG_LEVEL_STDERR=error \
                "$(get_php_docker_image glibc "php:${_PHP_VERSION}")" sh -c "ls /source/_BUILT/packages && ${INSTALL_SMOKE} && ${TEST_LICENSE_FILES} && ${UNINSTALL_SMOKE} && ls -alR /opt/opentelemetry/php/distro"
        ;;
        "rpm")
            if [ "${_THREAD_SAFETY}" == "zts" ]; then
                echo -e "\033[0;33mrpm smoke test on ZTS PHP is not implemented\033[0;39m"
                return 0
            fi
            local INSTALL_PHP="cat /etc/redhat-release \
            && dnf install -y https://dl.fedoraproject.org/pub/epel/epel-release-latest-9.noarch.rpm \
            && dnf install -y https://rpms.remirepo.net/enterprise/remi-release-9.rpm \
            && for f in /etc/yum.repos.d/remi*.repo; do \
                sed -ri 's/\\\$releasever_major/9/g' \"\$f\"; \
                sed -ri 's|^mirrorlist=|#mirrorlist=|g' \"\$f\"; \
                sed -ri 's|^#baseurl=|baseurl=|g' \"\$f\"; \
                done \
            && dnf clean all \
            && dnf install --setopt=install_weak_deps=False -y php${_PHP_VERSION_NO_DOT} php${_PHP_VERSION_NO_DOT}-syspaths"

            local INSTALL_SMOKE="rpm -ivh /source/_BUILT/packages/${_PKG_FILENAME} && php /source/packaging/test/smokeTest.php ${_SCOPE_NAME}"
            local UNINSTALL_SMOKE="rpm -ve opentelemetry-php-distro && php /source/packaging/test/smokeTestUninstalled.php ${_SCOPE_NAME}"

            docker run --rm \
                --platform "${_DOCKER_PLATFORM}" \
                -v "${PWD}:/source" \
                -e OTEL_PHP_LOG_LEVEL_STDERR=error \
                rockylinux:9 sh -c "ls /source/_BUILT/packages && ${INSTALL_PHP} && ${INSTALL_SMOKE} && ${TEST_LICENSE_FILES} && ${UNINSTALL_SMOKE} && ls -alR /opt/opentelemetry/php/distro"
        ;;
        *)
            echo -e "\033[0;33mPackage ${_PKG_FILENAME} can't be tested because smoke test is not implemented\033[0;39m"
        ;;
    esac

    # SC2181: Check exit code directly with e.g. 'if ! mycmd;', not indirectly with $?.
    # shellcheck disable=SC2181
    if [ $? -ne 0 ]; then
        echo -e "\033[0;31mPackage ${_PKG_FILENAME} smoke test on PHP ${_PHP_VERSION} (${_THREAD_SAFETY}) FAILED\033[0;39m"
        exit 1
    fi

}

if [ "${PACKAGE_SHA}" == "unknown" ]; then
    GITCMD=$(command -v git)
    # SC2181: Check exit code directly with e.g. 'if ! mycmd;', not indirectly with $?.
    # shellcheck disable=SC2181
    if [ $? -eq 0 ]; then
        PACKAGE_SHA=$( ${GITCMD} rev-parse HEAD )
    fi
fi

echo "PACKAGE_VERSION: $PACKAGE_VERSION"
echo "BUILD_ARCHITECTURE: $BUILD_ARCHITECTURE"
echo "PACKAGE_GOARCHITECTURE: $PACKAGE_GOARCHITECTURE"
echo "PACKAGE_SHA: $PACKAGE_SHA"
echo "PACKAGE_TYPES: $PACKAGE_TYPES"

export PACKAGE_VERSION="${PACKAGE_VERSION}"
export BUILD_ARCHITECTURE="${BUILD_ARCHITECTURE}"
export PACKAGE_GOARCHITECTURE="${PACKAGE_GOARCHITECTURE}"
export PACKAGE_SHA="${PACKAGE_SHA}"

export SCOPE_NAME="${_PROJECT_PROPERTIES_PHP_SCOPER_PREFIX}"

# Each PHP version has its own scoped vendor tree, so test both ends of the supported range.
# SC2086: Double quote to prevent globbing and word splitting.
# shellcheck disable=SC2086
SMOKE_TEST_PHP_VERSIONS_NO_DOT=(
    "$(get_array_min_value ${_PROJECT_PROPERTIES_SUPPORTED_PHP_VERSIONS})"
    "$(get_array_max_value ${_PROJECT_PROPERTIES_SUPPORTED_PHP_VERSIONS})"
)

DOCKER_PLATFORM="linux/x86_64"
if [[ -n "${BUILD_ARCHITECTURE}" ]] && [[ "${BUILD_ARCHITECTURE}" =~ arm64$ ]]; then
     DOCKER_PLATFORM="linux/arm64"
fi
echo "Running on platform ${DOCKER_PLATFORM}";

mkdir -p "${PWD}/_BUILT/packages"

for pkg_type in "${PACKAGE_TYPES[@]}"
do
    EFFECTIVE_PACKAGE_VERSION="$(sanitize_package_version_for_type "${PACKAGE_VERSION}" "${pkg_type}")"

    echo "Building package type: ${pkg_type}"
    echo "Effective package version for ${pkg_type}: ${EFFECTIVE_PACKAGE_VERSION}"

    PACKAGE_VERSION="${EFFECTIVE_PACKAGE_VERSION}" envsubst <packaging/nfpm.yaml > "${PWD}/_BUILT/packages/nfpm.yaml"

    docker run --rm \
        --platform ${DOCKER_PLATFORM} \
        -e PACKAGE_VERSION="${EFFECTIVE_PACKAGE_VERSION}" \
        -e BUILD_ARCHITECTURE="${BUILD_ARCHITECTURE}" \
        -e PACKAGE_GOARCHITECTURE="${PACKAGE_GOARCHITECTURE}" \
        -e PACKAGE_SHA="${PACKAGE_SHA}" \
        -v "${PWD}:/source" \
        -w /source/packaging goreleaser/nfpm package -f /source/_BUILT/packages/nfpm.yaml -t "/source/_BUILT/packages" -p "${pkg_type}" | tee /tmp/nfpm_output.txt

    PKG_FILENAME=$(grep "created package: " /tmp/nfpm_output.txt | sed 's/^.*: \/source\/_BUILT\/packages\///')

    if [ -z "${PKG_FILENAME}" ]; then
        echo "Error creating package"
        exit 1
    fi

    # create sha512 file
    pushd "${PWD}/_BUILT/packages"
    sha512sum "${PKG_FILENAME}" >"${PKG_FILENAME}".sha512
    popd

    for php_version_no_dot in "${SMOKE_TEST_PHP_VERSIONS_NO_DOT[@]}"
    do
        test_package "${pkg_type}" "${PKG_FILENAME}" "${DOCKER_PLATFORM}" "${SCOPE_NAME}" "${php_version_no_dot}"
        test_package "${pkg_type}" "${PKG_FILENAME}" "${DOCKER_PLATFORM}" "${SCOPE_NAME}" "${php_version_no_dot}" zts
    done

done

rm "${PWD}/_BUILT/packages/nfpm.yaml"

echo "Creating debug symbols artifacts"
DBGSYM_FILE="opentelemetry-php-distro-debugsymbols-${BUILD_ARCHITECTURE}.tar.gz"
DBGSYM_PATH="${PWD}/_BUILT/packages/${DBGSYM_FILE}"

pushd "prod/native/_build/${BUILD_ARCHITECTURE}-release"
tar --transform 's/.*\///g' -zcvf "${DBGSYM_PATH}" extension/code/*.debug loader/code/*.debug
popd

pushd "${PWD}/_BUILT/packages"
sha512sum "${DBGSYM_FILE}" >"${DBGSYM_FILE}.sha512"
popd
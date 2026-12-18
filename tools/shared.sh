#!/usr/bin/env bash
set -e -u -o pipefail
#set -x

# return the repo root dir if the script is run from the repo root dir
function verify_running_from_repo_root() {
    if [ ! -e "${PWD}/.git" ]; then
        echo "Error: This script must be run from the repository root directory"
        echo "Current directory: ${PWD}"
        echo "Expected: A directory containing a .git subdirectory (or .git file for submodules)"
        exit 1
    fi
    echo "$(realpath ${PWD})"
}


function convert_no_dot_to_dot_separated_version() {
    local no_dot_version=${1:?}
    local no_dot_version_str_len=${#no_dot_version}

    if [ "${no_dot_version_str_len}" -ne 2 ]; then
        echo "Dot version should have length 2"
        exit 1
    fi

    echo "${no_dot_version:0:1}.${no_dot_version:1:1}"
}

function convert_dot_separated_to_no_dot_version() {
    local dot_separated_version=${1:?}
    echo "${dot_separated_version/\./}"
}

function adapt_architecture_to_package_type() {
    # architecture must be either arm64 or x86_64 regardless of package_type
    local architecture=${1:?}
    local package_type=${2:?}

    local adapted_arm64
    local adapted_x86_64
    case "${package_type}" in
        apk)
            # Example for package file names:
            #    opentelemetry-php-distro_0.3.0_aarch64.apk
            #    opentelemetry-php-distro_0.3.0_x86_64.apk
            adapted_arm64=aarch64
            adapted_x86_64=x86_64
            ;;
        deb)
            # Example for package file names:
            #    opentelemetry-php-distro_0.3.0_amd64.deb
            #    opentelemetry-php-distro_0.3.0_arm64.deb
            adapted_arm64=arm64
            adapted_x86_64=amd64
            ;;
        rpm)
            # Example for package file names:
            #    opentelemetry-php-distro-0.3.0-1.aarch64.rpm
            #    opentelemetry-php-distro-0.3.0-1.x86_64.rpm
            adapted_arm64=aarch64
            adapted_x86_64=x86_64
            ;;
        *)
            echo "Unknown package type: ${package_type}"
            exit 1
            ;;
    esac

    case "${architecture}" in
        arm64)
            echo "${adapted_arm64}"
            ;;
        x86_64)
            echo "${adapted_x86_64}"
            ;;
        *)
            echo "Unknown architecture: ${architecture}"
            exit 1
            ;;
    esac
}

function select_otel_package_file() {
    local packages_dir=${1:?}
    local package_type=${2:?}
    # architecture must be either arm64 or x86_64 regardless of package_type
    local architecture=${3:?}

    # Example for package file names:
    #    opentelemetry-php-distro-0.3.0-1.aarch64.rpm
    #    opentelemetry-php-distro-0.3.0-1.x86_64.rpm
    #    opentelemetry-php-distro_0.3.0_aarch64.apk
    #    opentelemetry-php-distro_0.3.0_amd64.deb
    #    opentelemetry-php-distro_0.3.0_arm64.deb
    #    opentelemetry-php-distro_0.3.0_x86_64.apk

    local architecture_adapted_to_package_type
    architecture_adapted_to_package_type=$(adapt_architecture_to_package_type "${architecture}" "${package_type}")

    local found_files=""
    local found_files_count=0
    for current_file in "${packages_dir}"/*"${architecture_adapted_to_package_type}.${package_type}"; do
        if [[ -n "${found_files}" ]]; then # -n is true if string is not empty
            found_files="${found_files} ${current_file}"
        else
            found_files="${current_file}"
        fi
        ((++found_files_count))
    done

    if [ "${found_files_count}" -ne 1 ]; then
        echo "Number of found files should be 1, found_files_count: ${found_files_count}, found_files: ${found_files}"
        exit 1
    fi

    echo "${found_files}"
}

function ensure_dir_exists_and_empty() {
    local dir_to_clean="${1:?}"

    if [ -d "${dir_to_clean}" ]; then
        rm -rf "${dir_to_clean}"
        if [ -d "${dir_to_clean}" ]; then
            echo "Directory ${dir_to_clean} still exists. Directory content:"
            ls -l "${dir_to_clean}"
            exit 1
        fi
    fi

    mkdir -p "${dir_to_clean}"
}

#
# How to use set_set_x_setting and get_current_set_x_setting
#
#   Before the section for which you would like to enable/disable tracing:
#
#       local saved_set_x_setting
#       saved_set_x_setting=$(get_current_set_x_setting)
#       set -x # to enable tracing
#       set +x # to disable tracing
#
#   After the section:
#
#       set_set_x_setting "${saved_set_x_setting}"
#
function get_current_set_x_setting() {
    local current_setting=${-//[^x]/}
    if [[ -n "${current_setting}" ]] ; then
        echo "on"
    else
        echo "off"
    fi
}

function set_set_x_setting() {
    local set_x_setting="$1"
    if [ "${set_x_setting}" == "on" ] ; then
        set -x
    else
        set +x
    fi
}

function start_github_workflow_log_group() {
    local group_name="${1:?}"
    echo "::group::${group_name}"
}

function end_github_workflow_log_group() {
    local group_name="${1:?}"
    echo "::endgroup::${group_name}"
}

function build_generated_composer_json_file_name() {
    local env_kind="${1:?}"

    echo "${env_kind}.json"
}

function build_generated_composer_lock_file_name() {
    local env_kind="${1:?}"
    local PHP_version_no_dot="${2:?}"

    echo "${env_kind}_${PHP_version_no_dot}.lock"
}

function build_light_PHP_docker_image_name_for_version_no_dot() {
    local PHP_version_no_dot="${1:?}"

    local PHP_version_dot_separated
    PHP_version_dot_separated=$(convert_no_dot_to_dot_separated_version "${PHP_version_no_dot}")

    echo "php:${PHP_version_dot_separated}-cli-alpine"
}

function copy_file() {
    local src_file="${1:?}"
    local dst_file="${2:?}"

    echo "Copying file ${src_file} to ${dst_file} ..."
    cp "${src_file}" "${dst_file}"
}


function delete_dir_contents() {
    local dir_contents_to_delete="${1:?}"

    if [ -d "${dir_contents_to_delete}" ]; then
        echo "Deleting contents of ${dir_contents_to_delete}/ ..."
        rm -rf "${dir_contents_to_delete:?}/"*
    fi
}

function delete_temp_dir() {
    local dir_to_delete="${1:?}"

    if [ -n "${OTEL_PHP_TOOLS_KEEP_TEMP_FILES+x}" ] && [ "${OTEL_PHP_TOOLS_KEEP_TEMP_FILES}" == "true" ]; then
        echo "Keeping temporary directory ${dir_to_delete}/"
        return
    fi

    echo "Deleting temporary directory ${dir_to_delete}/ ..."
    rm -rf "${dir_to_delete:?}/"
}

function should_pass_env_var_to_docker () {
    env_var_name_to_check="${1:?}"

    if [[ ${env_var_name_to_check} == "OTEL_PHP_"* ]] || [[ ${env_var_name_to_check} == "OTEL_"* ]]; then
        echo "true"
        return
    fi

    echo "false"
}

function build_docker_env_vars_command_line_part () {
    # $1 should be the name of the environment variable to hold the result
    # local -n makes `result_var' reference to the variable named by $1
    local -n result_var=${1:?}
    result_var=()
    # Iterate over environment variables
    # The code is copied from https://stackoverflow.com/questions/25765282/bash-loop-through-variables-containing-pattern-in-name
    while IFS='=' read -r env_var_name env_var_value ; do
        should_pass=$(should_pass_env_var_to_docker "${env_var_name}")
        if [ "${should_pass}" == "false" ] ; then
            continue
        fi
        echo "Passing env var to docker: name: ${env_var_name}, value: ${env_var_value}"
        result_var+=(-e "${env_var_name}=${env_var_value}")
    done < <(env)
}

# The default official php:8.6 docker images (php:8.6-cli, php:8.6-alpine, ...) are ZTS builds (docker-library/php#1686)
# and the scripts that use this function test the NTS build. NTS images for 8.6 are published as separate variants (php:8.6-nts, php:8.6-nts-alpine),
# they come without php-fpm.
#
# Prints the docker image to use for running the distro with the given PHP version.
#   $1 - PHP version, dot separated (e.g. 8.6)
#   $2 - libc: glibc | musl
#   $3 - official image to use when it is NTS (e.g. php:8.4-cli-alpine)
function get_nts_php_docker_image() {
    local PHP_version_dot_separated="${1:?}"
    local libc="${2:?}"
    local official_image="${3:?}"

    case "${PHP_version_dot_separated}" in
        8.6)
            if [[ "${libc}" == "musl" ]]; then
                echo "php:${PHP_version_dot_separated}-nts-alpine"
            else
                echo "php:${PHP_version_dot_separated}-nts"
            fi
            ;;
        *)
            echo "${official_image}"
            ;;
    esac
}

# Prints the docker image to use for running the distro with the given PHP version built as ZTS (thread safe).
# The official php:8.6-* images are ZTS by default, for the older versions ZTS has its own -zts variants.
#   $1 - PHP version, dot separated (e.g. 8.5)
#   $2 - libc: glibc | musl
function get_zts_php_docker_image() {
    local PHP_version_dot_separated="${1:?}"
    local libc="${2:?}"

    case "${PHP_version_dot_separated}" in
        8.6)
            if [[ "${libc}" == "musl" ]]; then
                echo "php:${PHP_version_dot_separated}-alpine"
            else
                echo "php:${PHP_version_dot_separated}-cli"
            fi
            ;;
        *)
            if [[ "${libc}" == "musl" ]]; then
                echo "php:${PHP_version_dot_separated}-zts-alpine"
            else
                echo "php:${PHP_version_dot_separated}-zts"
            fi
            ;;
    esac
}

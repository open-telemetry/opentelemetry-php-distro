#!/bin/sh
# Runs inside the php:<version>-fpm container started by test_fpm.sh. Mounts: /otel (loader and extension), /code (php code of the distro), /test (this directory).
set -u

FAILED=0
check() { # $1 - description, $2 - condition result (0 = ok)
    if [ "$2" -eq 0 ]; then echo "PASS: $1"; else echo "FAIL: $1"; FAILED=1; fi
}

apt-get update -qq > /dev/null 2>&1 && apt-get install -y -qq libfcgi-bin procps > /dev/null 2>&1
if ! command -v cgi-fcgi > /dev/null; then echo "FAIL: cgi-fcgi could not be installed"; exit 1; fi

echo 'extension=/otel/opentelemetry_php_distro_loader.so' > /usr/local/etc/php/conf.d/zz-otel-test.ini

mkdir -p /collector /var/www/html
cp /test/collector.php /collector/index.php
php -n -S 127.0.0.1:8082 -t /collector /collector/index.php > /tmp/collector.out 2>&1 &
COLLECTOR_PID=$!

cat > /var/www/html/index.php <<'PHP'
<?php
echo 'autoload=', var_export(getenv('OTEL_PHP_AUTOLOAD_ENABLED'), true), "\n";
PHP

for CLEAR_ENV in yes no; do
    pkill php-fpm 2> /dev/null
    sleep 1
    cat > /usr/local/etc/php-fpm.d/zz-test.conf <<CONF
[www]
listen = 127.0.0.1:9000
clear_env = ${CLEAR_ENV}
env[OTEL_PHP_BOOTSTRAP_PHP_PART_FILE] = /code/bootstrap_php_part.php
env[OTEL_EXPORTER_OTLP_ENDPOINT] = http://127.0.0.1:8082
CONF
    : > /tmp/collector.log
    php-fpm -D 2> "/tmp/fpm_${CLEAR_ENV}.err"
    sleep 2
    OUTPUT=""
    for _ in 1 2 3; do
        OUTPUT="$(SCRIPT_FILENAME=/var/www/html/index.php REQUEST_METHOD=GET cgi-fcgi -bind -connect 127.0.0.1:9000 2>&1 | tail -n 1)"
    done
    sleep 6
    COLLECTOR_REQUESTS=$(wc -l < /tmp/collector.log 2> /dev/null || echo 0)
    echo "clear_env=${CLEAR_ENV}: ${OUTPUT}, collector requests: ${COLLECTOR_REQUESTS}"
    check "clear_env=${CLEAR_ENV}: the SDK autoload variable is visible to the application" "$([ "${OUTPUT}" = "autoload='true'" ]; echo $?)"
    check "clear_env=${CLEAR_ENV}: telemetry reached the collector (${COLLECTOR_REQUESTS})" "$([ "${COLLECTOR_REQUESTS}" -gt 0 ]; echo $?)"
done

pkill php-fpm 2> /dev/null
kill "${COLLECTOR_PID}" 2> /dev/null
exit "${FAILED}"

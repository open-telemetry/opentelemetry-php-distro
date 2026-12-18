#!/bin/sh
# Runs inside the container started by test_apache.sh. Mounts: /otel (loader and *_zts.so), /code (php code of the distro), /test (this directory).
set -u

REQUESTS="${ZTS_TEST_APACHE_REQUESTS:-3000}"
CONCURRENCY="${ZTS_TEST_APACHE_CONCURRENCY:-20}"
FAILED=0
APACHE_LOG=/tmp/apache_error.log

export OTEL_PHP_BOOTSTRAP_PHP_PART_FILE=/code/bootstrap_php_part.php
# The test counts some DEBUG lines (MODULE: thread lifecycle, COORDINATOR: worker registrations); the rest is kept quiet so that logging does not slow down the
# coordinator. Override with ZTS_TEST_LOG_FEATURES (OTEL_PHP_LOG_FEATURES format).
export OTEL_PHP_LOG_LEVEL_STDERR=DEBUG
export OTEL_PHP_LOG_FEATURES="${ZTS_TEST_LOG_FEATURES:-ALL=INFO,MODULE=DEBUG,COORDINATOR=DEBUG,TRANSPORT=WARNING}"
if [ -n "${ZTS_TEST_QUEUE_SEND_TIMEOUT:-}" ]; then
    export OTEL_PHP_COORDINATOR_QUEUE_SEND_TIMEOUT="${ZTS_TEST_QUEUE_SEND_TIMEOUT}"
fi
if [ "${ZTS_TEST_INFERRED_SPANS:-}" = "true" ]; then
    # every worker thread that runs a request with inferred spans enabled gets its own sampling thread
    export OTEL_PHP_INFERRED_SPANS_ENABLED=true
    export OTEL_PHP_INFERRED_SPANS_SAMPLING_INTERVAL=5ms
fi
export OTEL_EXPORTER_OTLP_ENDPOINT=http://127.0.0.1:8082

mkdir -p /collector && cp /test/collector.php /collector/index.php
rm -f /tmp/collector.log
php -n -S 127.0.0.1:8082 -t /collector /collector/index.php > /tmp/collector.out 2>&1 &
COLLECTOR_PID=$!

echo 'extension=/otel/opentelemetry_php_distro_loader.so' > /usr/local/etc/php/conf.d/zz-otel-test.ini
cp /test/index.php /var/www/html/index.php
rm -f /var/www/html/index.html

set +u
. /etc/apache2/envvars
set -u
mkdir -p "${APACHE_RUN_DIR}" "${APACHE_LOCK_DIR}" "${APACHE_LOG_DIR}"
rm -f "${APACHE_LOG}"
apache2 -k start
sleep 3
if ! pgrep -x apache2 > /dev/null; then
    echo "FAIL: Apache did not start"
    cat "${APACHE_LOG}" 2>/dev/null | tail -n 40
    exit 1
fi

check() { # $1 - description, $2 - condition result (0 = ok)
    if [ "$2" -eq 0 ]; then echo "PASS: $1"; else echo "FAIL: $1"; FAILED=1; fi
}

echo "mpm: $(apache2 -V | grep -i 'Server MPM')"
curl -s http://127.0.0.1/ | head -n 1

# load, with a graceful restart in the middle (new child processes are forked, old ones finish their threads)
ab -n "${REQUESTS}" -c "${CONCURRENCY}" -q http://127.0.0.1/index.php > /tmp/ab.out 2>&1 &
AB_PID=$!
sleep 2
apache2 -k graceful
wait "${AB_PID}"
sleep 2
apache2 -k graceful-stop
# live processes only: exited children that were not reaped yet (zombies, state Z) do not count
live_apache() { ps -eo stat,comm | awk '$2 == "apache2" && $1 !~ /^Z/' | wc -l; }
for i in $(seq 1 30); do [ "$(live_apache)" -eq 0 ] && break; sleep 1; done
APACHE_STILL_RUNNING=$(live_apache)
sleep 2
kill "${COLLECTOR_PID}" 2>/dev/null

count() { grep -a -c -E "$1" "${APACHE_LOG}"; }
FAILED_REQUESTS=$(grep -a 'Failed requests' /tmp/ab.out | awk '{print $3}')
FAILED_REQUESTS=${FAILED_REQUESTS:-unknown}
NON_2XX_RESPONSES=$(grep -a 'Non-2xx responses' /tmp/ab.out | awk '{print $3}')
NON_2XX_RESPONSES=${NON_2XX_RESPONSES:-0} # ab does not print the line when all responses are 2xx; HTTP errors are not counted as failed requests
COMPLETE_REQUESTS=$(grep -a 'Complete requests' /tmp/ab.out | awk '{print $3}')
COMPLETE_REQUESTS=${COMPLETE_REQUESTS:-0}
THREAD_STARTUPS=$(count 'threadStartup entered')
GSHUTDOWNS=$(count 'GSHUTDOWN called')
PHP_FATALS=$(grep -a -c -E 'PHP (Fatal|Parse) error' "${APACHE_LOG}")
CRASHES=$(grep -a -c -i -E 'segmentation|exit signal|terminate called|assertion' "${APACHE_LOG}")
# The native and PHP parts of local builds can come from different commits (the version mismatch warning is ignored below).
# Dropped telemetry because the coordinator queue is full is a known overload effect, reported as a number but not a failure
DROPS=$(count 'Dropping payload|failed to send EstablishConnectionCommand')
PROBLEMS=$(grep -a -E '\[WARNING \]|\[ERROR   \]|\[CRITICAL\]' "${APACHE_LOG}" | grep -a -v -c -E 'Dropping payload|failed to send EstablishConnectionCommand|Native part and PHP part versions do NOT match')
REGISTERED_CHILDREN=$(grep -a 'sent worker registration message' "${APACHE_LOG}" | sed -E 's/.*\] \[([0-9]+)\/[0-9]+\].*/\1/' | sort -u | wc -l)
REGISTRATIONS_AT_COORDINATOR=$(grep -a 'WorkerRegistry: registering worker' "${APACHE_LOG}" | sed -E 's/.*process id ([0-9]+) and.*/\1/' | sort -u | wc -l)
COLLECTOR_REQUESTS=$(wc -l < /tmp/collector.log 2>/dev/null || echo 0)

echo "ab complete: ${COMPLETE_REQUESTS}, failed: ${FAILED_REQUESTS}; threads started: ${THREAD_STARTUPS}, GSHUTDOWN: ${GSHUTDOWNS}; children registered as workers: ${REGISTERED_CHILDREN}, registrations seen by coordinator: ${REGISTRATIONS_AT_COORDINATOR}; collector requests: ${COLLECTOR_REQUESTS}; crash markers: ${CRASHES}; warnings/errors: ${PROBLEMS}; drop warnings: ${DROPS}; non-2xx responses: ${NON_2XX_RESPONSES}; PHP fatal errors: ${PHP_FATALS}"

check "Apache runs with a threaded MPM" "$(apache2 -V | grep -q 'Server MPM: *event'; echo $?)"
check "all requests completed (${COMPLETE_REQUESTS} of ${REQUESTS})" "$([ "${COMPLETE_REQUESTS}" = "${REQUESTS}" ]; echo $?)"
check "no failed requests (${FAILED_REQUESTS})" "$([ "${FAILED_REQUESTS}" = "0" ]; echo $?)"
check "all responses were 2xx (non-2xx: ${NON_2XX_RESPONSES})" "$([ "${NON_2XX_RESPONSES}" = "0" ]; echo $?)"
check "no PHP fatal errors in the Apache error log (${PHP_FATALS})" "$([ "${PHP_FATALS}" -eq 0 ]; echo $?)"
check "worker threads went through the extension lifecycle (threads started: ${THREAD_STARTUPS})" "$([ "${THREAD_STARTUPS}" -gt 1 ]; echo $?)"
check "child processes registered themselves as workers, also after the graceful restart (${REGISTERED_CHILDREN} >= 3)" "$([ "${REGISTERED_CHILDREN}" -ge 3 ]; echo $?)"
check "the coordinator process saw the worker registrations (${REGISTRATIONS_AT_COORDINATOR} >= ${REGISTERED_CHILDREN})" "$([ "${REGISTRATIONS_AT_COORDINATOR}" -gt 0 ] && [ "${REGISTRATIONS_AT_COORDINATOR}" -ge "${REGISTERED_CHILDREN}" ]; echo $?)"
check "telemetry reached the collector (${COLLECTOR_REQUESTS})" "$([ "${COLLECTOR_REQUESTS}" -gt 0 ]; echo $?)"
check "Apache finished the graceful stop (live processes left: ${APACHE_STILL_RUNNING})" "$([ "${APACHE_STILL_RUNNING}" -eq 0 ]; echo $?)"
check "no crashes (segfault, exit signal, assertion)" "$([ "${CRASHES}" -eq 0 ]; echo $?)"
check "no warnings, errors or critical messages in the distro log" "$([ "${PROBLEMS}" -eq 0 ]; echo $?)"

if [ "${PROBLEMS}" -gt 0 ]; then
    echo "--- warnings, errors and critical messages:"
    grep -a -E '\[WARNING \]|\[ERROR   \]|\[CRITICAL\]' "${APACHE_LOG}" | grep -a -v -E 'Dropping payload|failed to send EstablishConnectionCommand|Native part and PHP part versions do NOT match' | cut -c1-4000 | head -n 5
fi

if [ "${CRASHES}" -gt 0 ]; then
    echo "--- crash lines of the Apache error log (with the 3 lines before):"
    grep -a -n -i -B3 -E 'segmentation|exit signal|terminate called|assertion' "${APACHE_LOG}" | cut -c1-240 | head -n 40
fi

if [ "${FAILED}" -ne 0 ]; then
    echo "--- last 20 lines of the ab output:"
    tail -n 20 /tmp/ab.out | cut -c1-240
    echo "--- last 40 lines of the Apache error log:"
    tail -n 40 "${APACHE_LOG}" | cut -c1-240
fi
exit "${FAILED}"

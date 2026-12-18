#!/bin/sh
# Runs inside the container started by test_threads.sh. Mounts: /otel (loader and *_zts.so), /code (php code of the distro), /test (this directory).
set -u

LOG=/tmp/threads.out
FAILED=0

export OTEL_PHP_BOOTSTRAP_PHP_PART_FILE=/code/bootstrap_php_part.php
export OTEL_PHP_LOG_LEVEL_STDERR=DEBUG
if [ "${ZTS_TEST_INFERRED_SPANS:-}" = "true" ]; then
    # every thread that runs a request with inferred spans enabled gets its own sampling thread
    export OTEL_PHP_INFERRED_SPANS_ENABLED=true
    export OTEL_PHP_INFERRED_SPANS_SAMPLING_INTERVAL=5ms
fi
export OTEL_EXPORTER_OTLP_ENDPOINT=http://127.0.0.1:8082

mkdir -p /collector && cp /test/collector.php /collector/index.php
rm -f /tmp/collector.log
php -n -S 127.0.0.1:8082 -t /collector /collector/index.php > /tmp/collector.out 2>&1 &
COLLECTOR_PID=$!
sleep 1

if [ "${ZTS_TEST_TSAN:-}" = "true" ]; then
    # libtsan has to be loaded before everything else. die_after_fork=0: the extension forks the coordinator process.
    mkdir -p /tmp/tsan
    export TSAN_OPTIONS="log_path=/tmp/tsan/report die_after_fork=0 report_signal_unsafe=0 exitcode=0 history_size=4"
    LD_PRELOAD=/otel/libtsan.so.2 php -d extension=/otel/opentelemetry_php_distro_loader.so /test/threads.php > "${LOG}" 2>&1
else
    php -d extension=/otel/opentelemetry_php_distro_loader.so /test/threads.php > "${LOG}" 2>&1
fi
EXIT_CODE=$?
# everything is several times slower under TSan, including the coordinator process exporting the data
if [ "${ZTS_TEST_TSAN:-}" = "true" ]; then sleep 20; else sleep 3; fi
kill "${COLLECTOR_PID}" 2>/dev/null

count() { grep -a -c -E "$1" "${LOG}"; }
check() { # $1 - description, $2 - condition result (0 = ok)
    if [ "$2" -eq 0 ]; then echo "PASS: $1"; else echo "FAIL: $1"; FAILED=1; fi
}

THREAD_STARTUPS=$(count 'threadStartup entered')
GSHUTDOWNS=$(count 'GSHUTDOWN called')
GLOBALS_SHUTDOWNS=$(count 'AgentGlobals shutdown')
COLLECTOR_REQUESTS=$(wc -l < /tmp/collector.log 2>/dev/null || echo 0)
# The native and PHP parts of local builds can come from different commits, so the version mismatch warning is ignored
PROBLEMS=$(grep -a -E '\[WARNING \]|\[ERROR   \]|\[CRITICAL\]' "${LOG}" | grep -a -v -c -E 'Native part and PHP part versions do NOT match')
CRASHES=$(grep -a -c -i -E 'segmentation|fatal error|assertion|terminate called' "${LOG}")
PIDS_WITH_COORDINATOR_LOGS=$(grep -a '\[COORDINATOR\]' "${LOG}" | sed -E 's/.*\] \[([0-9]+)\/[0-9]+\].*/\1/' | sort -u | wc -l)

echo "threads started: ${THREAD_STARTUPS}, GSHUTDOWN: ${GSHUTDOWNS}, AgentGlobals shutdown: ${GLOBALS_SHUTDOWNS}, collector requests: ${COLLECTOR_REQUESTS}, warnings/errors: ${PROBLEMS}, crash markers: ${CRASHES}, processes logging as coordinator: ${PIDS_WITH_COORDINATOR_LOGS}"

check "script finished with exit code 0 (was ${EXIT_CODE})" "${EXIT_CODE}"
check "both phases finished" "$([ "$(count '^phase[12] ok')" -eq 2 ]; echo $?)"
check "more than one thread went through the extension lifecycle" "$([ "${THREAD_STARTUPS}" -gt 1 ]; echo $?)"
check "every started thread was shut down (GSHUTDOWN == threadStartup)" "$([ "${GSHUTDOWNS}" -eq "${THREAD_STARTUPS}" ]; echo $?)"
check "every thread released its globals (AgentGlobals shutdown == threadStartup)" "$([ "${GLOBALS_SHUTDOWNS}" -eq "${THREAD_STARTUPS}" ]; echo $?)"
if [ "${ZTS_TEST_TSAN:-}" != "true" ]; then
    # Under TSan the forked coordinator process does not consume the queue, so nothing reaches the collector and the senders log drops.
    # The TSan run is only about data races, crashes and the thread lifecycle.
    check "telemetry from every thread reached the collector (requests >= threads)" "$([ "${COLLECTOR_REQUESTS}" -ge "${THREAD_STARTUPS}" ]; echo $?)"
    check "no warnings, errors or critical messages in the distro log" "$([ "${PROBLEMS}" -eq 0 ]; echo $?)"
fi
if [ "${ZTS_TEST_INFERRED_SPANS:-}" = "true" ]; then
    check "inferred spans hooks were installed once per process" "$([ "$(count 'Hooked into zend_execute_internal')" -eq 1 ]; echo $?)"
    check "sampling threads were resumed for requests (resuming inferred spans thread)" "$([ "$(count 'resuming inferred spans thread')" -gt 0 ]; echo $?)"
fi
if [ "${ZTS_TEST_TSAN:-}" = "true" ]; then
    TSAN_REPORTS=$(cat /tmp/tsan/report* 2>/dev/null | grep -a -c 'WARNING: ThreadSanitizer')
    echo "ThreadSanitizer reports: ${TSAN_REPORTS}"
    cat /tmp/tsan/report* 2>/dev/null | grep -a 'SUMMARY: ThreadSanitizer' | sed -E 's/ \(\/[^)]*\)//' | sort | uniq -c | sort -rn | head -n 30
    check "no ThreadSanitizer reports" "$([ "${TSAN_REPORTS}" -eq 0 ]; echo $?)"
fi
check "no crash markers in the output" "$([ "${CRASHES}" -eq 0 ]; echo $?)"
check "one coordinator process (at most the main and the coordinator process log as coordinator)" "$([ "${PIDS_WITH_COORDINATOR_LOGS}" -le 2 ]; echo $?)"

if [ "${FAILED}" -ne 0 ] || [ "${ZTS_TEST_DUMP:-}" = "true" ]; then
    echo "--- distinct warnings/errors (count, message):"
    grep -a -E '\[WARNING \]|\[ERROR   \]|\[CRITICAL\]' "${LOG}" | sed -E 's/^\[OTEL\] \[[^]]*\] \[[^]]*\] //; s/[0-9]+/N/g' | cut -c1-200 | sort | uniq -c | sort -rn | head -n 10
    echo "--- all messages (without polling), distinct:"
    grep -a -E '^\[OTEL\]' "${LOG}" | grep -a -v -E 'parent process has exited|message_queue is full|\[INSTRUMENTATION\]' | sed -E 's/^\[OTEL\] \[[^]]*\] \[[^]]*\] //; s/[0-9]+/N/g' | cut -c1-220 | sort | uniq -c | sort -rn | head -n 60
    echo "--- collector stderr/stdout (tail):"
    tail -n 5 /tmp/collector.out 2>/dev/null | cut -c1-200
    echo "--- last 40 lines of the output:"
    tail -n 40 "${LOG}" | cut -c1-240
fi
exit "${FAILED}"

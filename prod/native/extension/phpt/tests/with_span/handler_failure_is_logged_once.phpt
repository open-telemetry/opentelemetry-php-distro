--TEST--
An exception of the WithSpan handlers is logged once for a function, not on every call
--DESCRIPTION--
Here the handler class does not exist (unscoped mode, no open-telemetry/api): calling it fails on every call. The first failure of pre() and the first of post() of a function are logged, so two lines for each of the two functions.
--SKIPIF--
<?php if (PHP_VERSION_ID < 80100) die('skip requires PHP >= 8.1'); ?>
--ENV--
OTEL_PHP_SCOPED_DEPS_ENABLED=false
--INI--
extension=/otel/opentelemetry_php_distro.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/../includes/bootstrap_mock_unscoped.inc
opentelemetry_distro.attr_hooks_enabled = On
opentelemetry_distro.log_level_file = ERROR
opentelemetry_distro.log_file = {PWD}/handler_failure_is_logged_once.log
--FILE--
<?php
namespace OpenTelemetry\API\Instrumentation;

include dirname(__DIR__) . '/mocks/WithSpan.php';

// the log file is opened by the extension before the script starts, it must not be deleted here
$logFile = __DIR__ . '/handler_failure_is_logged_once.log';

#[WithSpan]
function foo(): void
{
    echo "body\n";
}

#[WithSpan]
function bar(): void
{
    echo "body\n";
}

for ($i = 0; $i < 3; $i++) {
    foo();
}
bar();

$log = file_exists($logFile) ? file_get_contents($logFile) : '';
echo "lines logged: ", substr_count($log, 'Instrumentation hook error'), "\n";
@unlink($logFile);
?>
--EXPECT--
body
body
body
body
lines logged: 4

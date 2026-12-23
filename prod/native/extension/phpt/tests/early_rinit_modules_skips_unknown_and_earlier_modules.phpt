--TEST--
early_rinit_modules: modules that are not loaded or are registered before the distro are skipped, the request works
--DESCRIPTION--
Names are comma separated, surrounded spaces are ignored and the match is case-insensitive. 'standard' is always registered before the distro, so its RINIT already runs earlier, 'not_loaded_module' does not exist.
--ENV--
OTEL_PHP_LOG_LEVEL_STDERR=CRITICAL
--INI--
extension=/otel/opentelemetry_php_distro.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/includes/bootstrap_mock.inc
opentelemetry_distro.early_rinit_modules = not_loaded_module , STANDARD
opentelemetry_distro.log_level_file = DEBUG
opentelemetry_distro.log_file = {PWD}/early_rinit_modules_skips_unknown_and_earlier_modules.log
--FILE--
<?php
declare(strict_types=1);
require __DIR__ . '/includes/tests_util.inc';

// the log file is opened by the extension before the script starts, it must not be deleted here
$logFile = __DIR__ . '/early_rinit_modules_skips_unknown_and_earlier_modules.log';
$log = file_exists($logFile) ? file_get_contents($logFile) : '';
@unlink($logFile);

phptAssertSame('\OpenTelemetry\Distro\is_enabled()', \OpenTelemetry\Distro\is_enabled(), true);

echo "registered before us logged: ", substr_count($log, "Module 'standard' is registered before us"), "\n";
echo "not loaded logged: ", substr_count($log, "Module 'not_loaded_module' from the list"), "\n";
echo "called before our RINIT logged: ", substr_count($log, 'Calling RINIT of module'), "\n";
echo 'Test completed';
?>
--EXPECT--
registered before us logged: 1
not loaded logged: 1
called before our RINIT logged: 0
Test completed

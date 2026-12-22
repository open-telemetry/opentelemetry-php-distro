--TEST--
early_rinit_modules: RINIT of a module registered after the distro is called before the distro's RINIT, once per request
--DESCRIPTION--
pcntl is loaded after the distro here (PHP_INI_SCAN_DIR points to a non-existent directory, so conf.d is not scanned and the extension order is the one below) and has a RINIT. The distro replaces its request_startup_func with a no-op and calls the original one at the beginning of its own RINIT, on every request. The bootstrap sets a signal handler after that, a second RINIT of pcntl would reset it.
--SKIPIF--
<?php if (!is_file(ini_get('extension_dir') . '/pcntl.so')) die('skip pcntl.so is not available as a shared extension'); ?>
--ENV--
PHP_INI_SCAN_DIR=/nonexistent
OTEL_PHP_LOG_LEVEL_STDERR=CRITICAL
--INI--
extension=/otel/opentelemetry_php_distro.so
extension=pcntl.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/includes/bootstrap_mock_pcntl_signal.inc
opentelemetry_distro.early_rinit_modules = pcntl
opentelemetry_distro.log_level_file = DEBUG
opentelemetry_distro.log_file = {PWD}/early_rinit_modules_runs_rinit_of_later_module_first.log
--FILE--
<?php
declare(strict_types=1);
require __DIR__ . '/includes/tests_util.inc';

// the log file is opened by the extension before the script starts, it must not be deleted here
$logFile = __DIR__ . '/early_rinit_modules_runs_rinit_of_later_module_first.log';
$log = file_exists($logFile) ? file_get_contents($logFile) : '';
@unlink($logFile);

$extensions = get_loaded_extensions();
phptAssertSame('pcntl is registered after the distro', array_search('pcntl', $extensions) > array_search('opentelemetry_distro', $extensions), true);

phptAssertSame('\OpenTelemetry\Distro\is_enabled()', \OpenTelemetry\Distro\is_enabled(), true);

// the handler set by the bootstrap (after the early RINIT of pcntl) survived, so RINIT of pcntl was not called again by PHP
phptAssertSame('pcntl_signal_get_handler()', pcntl_signal_get_handler(SIGUSR1), 'phptEarlyRinitSignalHandler');

echo "will be called logged: ", substr_count($log, "Module 'pcntl' RINIT will be called before our RINIT"), "\n";
echo "called logged: ", substr_count($log, "Calling RINIT of module 'pcntl' before our RINIT"), "\n";
echo 'Test completed';
?>
--EXPECT--
will be called logged: 1
called logged: 1
Test completed

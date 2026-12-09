--TEST--
A fatal error in the post hook of an internal function: a hooked call made by a shutdown function afterwards runs its post hook
--SKIPIF--
<?php
if (PHP_VERSION_ID < 80200) {
    die("skip Internal function observers require PHP 8.2 or newer");
}
?>
--INI--
extension=/otel/opentelemetry_php_distro.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/../includes/bootstrap_mock.inc
--FILE--
<?php

use function OpenTelemetry\Distro\hook;

hook(null, 'array_sum', post: static function () {
    static $calls = 0;
    echo "post ", ++$calls, "\n";
    if ($calls === 1) {
        // a compile error, E_USER_ERROR is deprecated since PHP 8.4
        eval('function stop_fn() {} function stop_fn() {}');
    }
});

register_shutdown_function(static function () {
    $sum = array_sum([1]);
    echo "shutdown $sum\n";
});

array_sum([1]);
echo "not reached\n";
?>
--EXPECTF--
post 1

Fatal error: Cannot redeclare %r(function )?%rstop_fn() %s on line %d
post 2
shutdown 1

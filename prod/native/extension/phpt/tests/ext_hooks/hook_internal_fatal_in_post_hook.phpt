--TEST--
A fatal error in the post hook of an internal function: the post hook is not run again at shutdown and the shutdown functions run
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

register_shutdown_function(static function () {
    echo "shutdown\n";
});

hook(null, 'array_sum', post: static function () {
    echo "post\n";
    // a compile error, E_USER_ERROR is deprecated since PHP 8.4
    eval('function stop_fn() {} function stop_fn() {}');
});

array_sum([1]);
echo "not reached\n";
?>
--EXPECTF--
post

Fatal error: Cannot redeclare %r(function )?%rstop_fn() %s on line %d
shutdown

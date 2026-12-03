--TEST--
A fatal error inside the callback of a hooked internal function: the post hook still runs at shutdown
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

hook(null, 'array_map', pre: static fn () => print("pre\n"), post: static fn () => print("post\n"));

array_map(static function ($value) {
    // a compile error, E_USER_ERROR is deprecated since PHP 8.4
    eval('function stop_fn() {} function stop_fn() {}');
}, [1]);
echo "not reached\n";
?>
--EXPECTF--
pre

Fatal error: Cannot redeclare %r(function )?%rstop_fn() %s on line %d
post

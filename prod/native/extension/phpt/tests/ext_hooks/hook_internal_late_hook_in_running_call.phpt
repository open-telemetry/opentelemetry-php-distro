--TEST--
A hook added from inside a running internal call, which another extension observes, does not run its post hook for that call
--EXTENSIONS--
zend_test
--SKIPIF--
<?php
if (PHP_VERSION_ID < 80200) {
    die("skip Internal function observers require PHP 8.2 or newer");
}
?>
--INI--
extension=/otel/opentelemetry_php_distro.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/../includes/bootstrap_mock.inc
zend_test.observer.enabled=1
zend_test.observer.show_output=0
zend_test.observer.observe_function_names=array_map
--FILE--
<?php

use function OpenTelemetry\Distro\hook;

array_map(function ($x) {
    hook(null, 'array_map', pre: static fn () => print("pre array_map\n"), post: static fn () => print("post array_map\n"));
    return $x;
}, [1]);

echo "-- second call\n";
array_map(static fn ($x) => $x, [1]);
?>
--EXPECT--
-- second call
pre array_map
post array_map

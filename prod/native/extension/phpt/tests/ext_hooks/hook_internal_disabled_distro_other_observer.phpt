--TEST--
A hook added to an internal function that was called before, does not touch the observer handlers of another extension when the distro is disabled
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
opentelemetry_distro.enabled=0
opentelemetry_distro.bootstrap_php_part_file={PWD}/../includes/bootstrap_mock.inc
zend_test.observer.enabled=1
zend_test.observer.show_output=1
zend_test.observer.observe_function_names=array_sum
--FILE--
<?php

use function OpenTelemetry\Distro\hook;

echo array_sum([1, 2]), "\n";

hook(null, 'array_sum', pre: static fn () => print("pre array_sum\n"), post: static fn () => print("post array_sum\n"));

echo array_sum([3, 4]), "\n";
?>
--EXPECTF--
%A<array_sum>
</array_sum>
3
%A
<array_sum>
</array_sum>
7

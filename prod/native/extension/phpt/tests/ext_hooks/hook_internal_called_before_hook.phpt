--TEST--
Hook added to an internal function that has already been called in this request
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

$collection = new ArrayObject([1, 2]);

// the observer decides about a function on its first call, these two are decided as not instrumented
echo $collection->count(), "\n";
echo array_sum([1, 2, 3]), "\n";

hook(ArrayObject::class, 'count', pre: static fn () => print("pre count\n"), post: static fn () => print("post count\n"));
hook(null, 'array_sum', pre: static fn () => print("pre array_sum\n"));

echo $collection->count(), "\n";
echo array_sum([1, 2, 3]), "\n";

// a hook added later to a function that is already instrumented
hook(null, 'array_sum', post: static fn () => print("post array_sum\n"));
echo array_sum([4]), "\n";
?>
--EXPECT--
2
6
pre count
post count
2
pre array_sum
6
pre array_sum
post array_sum
4

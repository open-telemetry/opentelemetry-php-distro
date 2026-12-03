--TEST--
A function and its copy in a subclass share the observer slot, a hook added later works through both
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

hook(DateTimeImmutable::class, 'createFromFormat', pre: static fn () => print("pre 1\n"));

// declared with eval() so that it is not bound at compile time: the subclass gets a copy of the internal method
eval('class HookDate extends DateTimeImmutable {}');

// the observer decides about the method on the first call, here through the copy
echo "-- call through the subclass\n";
HookDate::createFromFormat('Y', '2020');

hook(DateTimeImmutable::class, 'createFromFormat', pre: static fn () => print("pre 2\n"), post: static fn () => print("post 2\n"));

echo "-- call through the subclass\n";
HookDate::createFromFormat('Y', '2020');
echo "-- call through the class\n";
DateTimeImmutable::createFromFormat('Y', '2020');
?>
--EXPECT--
-- call through the subclass
pre 1
-- call through the subclass
pre 1
pre 2
post 2
-- call through the class
pre 1
pre 2
post 2
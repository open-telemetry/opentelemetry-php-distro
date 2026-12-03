--TEST--
Hook added after the first call, for the name of a subclass that only inherits an internal method, behaves as when added before it
--SKIPIF--
<?php
if (PHP_VERSION_ID < 80200) {
    die("skip Internal function observers require PHP 8.2 or newer");
}
?>
--ENV--
OTEL_PHP_LOG_LEVEL_STDERR=error
--INI--
extension=/otel/opentelemetry_php_distro.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/../includes/bootstrap_mock.inc
--FILE--
<?php

use function OpenTelemetry\Distro\hook;

// declared with eval() so that it is not bound at compile time
eval('class HookDate extends DateTimeImmutable {} class HookArrayObject extends ArrayObject {}');

DateTimeImmutable::createFromFormat('Y', '2020');
HookDate::createFromFormat('Y', '2020');
(new ArrayObject([1]))->count();
(new HookArrayObject([1]))->count();

// A hook belongs to the class that declares the method, so these two are not called for DateTimeImmutable and ArrayObject.
// Nothing runs and nothing is logged as an error, the calls below go on as before.
hook(HookDate::class, 'createFromFormat', pre: static fn () => print("pre HookDate\n"));
hook(HookArrayObject::class, 'count', pre: static fn () => print("pre HookArrayObject\n"));

DateTimeImmutable::createFromFormat('Y', '2020');
HookDate::createFromFormat('Y', '2020');
(new ArrayObject([1]))->count();
(new HookArrayObject([1]))->count();
echo "done\n";
?>
--EXPECT--
done

--TEST--
A hooked internal function that was entered while the request was not functional gets neither hook, also when it ends later
--SKIPIF--
<?php
if (PHP_VERSION_ID < 80200) {
    die("skip Internal function observers require PHP 8.2 or newer");
}
?>
--INI--
extension=/otel/opentelemetry_php_distro.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/../includes/bootstrap_mock_fiber_in_hooked_function.inc
--FILE--
<?php

// the Fiber, suspended inside array_map() in the bootstrap, ends the call
$GLOBALS['bootstrapFiber']->resume();
echo "-- resumed\n";
array_map(static fn (int $value): int => $value, [1]);
echo "done\n";
?>
--EXPECT--
-- resumed
pre
post
done

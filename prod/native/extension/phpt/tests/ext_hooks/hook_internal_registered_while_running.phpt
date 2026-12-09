--TEST--
Hook added to an internal function while it is being executed is applied to the next calls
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

array_map(static function (int $value): int {
    // array_map() is being executed: it is not hooked for this call, there is no begin handler to pair a post hook with
    hook(null, 'array_map', pre: static fn () => print("pre\n"), post: static fn () => print("post\n"));
    return $value;
}, [1]);

echo "-- next calls\n";
array_map(static fn (int $value): int => $value, [2]);
array_map(static function (int $value): int {
    // a nested call that starts after the hook was added is hooked
    array_map(static fn (int $inner): int => $inner, [3]);
    return $value;
}, [4]);
echo "done\n";
?>
--EXPECT--
-- next calls
pre
post
pre
pre
post
post
done

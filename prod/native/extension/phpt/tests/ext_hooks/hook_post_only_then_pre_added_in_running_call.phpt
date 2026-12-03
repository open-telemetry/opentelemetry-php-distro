--TEST--
A post-only hook keeps running for a call in progress when a pre hook is added to the function during that call
--SKIPIF--
<?php
if (PHP_VERSION_ID < 80200) {
    die("skip Observer API requires PHP 8.2 or newer");
}
?>
--INI--
extension=/otel/opentelemetry_php_distro.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/../includes/bootstrap_mock.inc
--FILE--
<?php

use function OpenTelemetry\Distro\hook;

function f(): void {
    static $added = false;
    if (!$added) {
        $added = true;
        hook(null, 'f', pre: static fn () => print("pre\n"));
    }
    echo "in f\n";
}

hook(null, 'f', post: static fn () => print("post\n"));

f();
echo "-- second call\n";
f();
?>
--EXPECT--
in f
post
-- second call
pre
in f
post

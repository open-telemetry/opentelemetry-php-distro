--TEST--
Hooks of internal functions called by call_user_func() and array_map()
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

hook(
    null,
    'strtoupper',
    pre: static function ($receiver, array $args): void {
        echo "pre strtoupper(", $args[0], ")\n";
    },
    post: static function ($receiver, array $args, $result): void {
        echo "post $result\n";
    },
);

echo call_user_func('strtoupper', 'a'), "\n";
echo implode(',', array_map('strtoupper', ['b', 'c'])), "\n";
?>
--EXPECT--
pre strtoupper(a)
post A
A
pre strtoupper(b)
post B
pre strtoupper(c)
post C
B,C

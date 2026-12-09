--TEST--
Hooks of internal functions that PHP 8.4 calls without a frame (frameless calls)
--SKIPIF--
<?php
if (PHP_VERSION_ID < 80400) {
    die("skip Frameless internal function calls require PHP 8.4 or newer");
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
    'str_contains',
    pre: static function ($receiver, array $args, ?string $class, string $function): void {
        echo "pre $function(", implode(',', $args), ")\n";
    },
    post: static function ($receiver, array $args, $result): void {
        echo 'post ', var_export($result, true), "\n";
    },
);
hook(
    null,
    'in_array',
    post: static function ($receiver, array $args, $result): bool {
        return !$result;
    },
);

var_dump(str_contains('haystack', 'st'));
var_dump(in_array(2, [1, 2, 3]));
?>
--EXPECT--
pre str_contains(haystack,st)
post true
bool(true)
bool(false)

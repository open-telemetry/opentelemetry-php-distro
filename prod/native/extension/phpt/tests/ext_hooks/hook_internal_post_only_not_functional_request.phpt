--TEST--
A post-only hook of an internal function does not run during the bootstrap, it does afterwards
--SKIPIF--
<?php
if (PHP_VERSION_ID < 80200) {
    die("skip Internal function observers require PHP 8.2 or newer");
}
?>
--INI--
extension=/otel/opentelemetry_php_distro.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/../includes/bootstrap_mock_hooks_internal_function_post_only.inc
--FILE--
<?php

echo strtoupper('script'), "\n";
?>
--EXPECT--
BOOTSTRAP
post in bootstrap
SCRIPT

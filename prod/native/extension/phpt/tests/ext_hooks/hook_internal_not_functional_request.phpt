--TEST--
Hooks of internal functions do not run while the request is not functional (during the bootstrap)
--SKIPIF--
<?php
if (PHP_VERSION_ID < 80200) {
    die("skip Internal function observers require PHP 8.2 or newer");
}
?>
--INI--
extension=/otel/opentelemetry_php_distro.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/../includes/bootstrap_mock_hooks_internal_function.inc
--FILE--
<?php

echo strtoupper('script'), "\n";
?>
--EXPECT--
BOOTSTRAP
pre in bootstrap
SCRIPT

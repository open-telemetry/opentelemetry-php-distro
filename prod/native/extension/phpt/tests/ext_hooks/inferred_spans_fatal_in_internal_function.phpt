--TEST--
A fatal error in the callback of an internal function is not swallowed when inferred spans are enabled
--SKIPIF--
<?php
if (PHP_VERSION_ID < 80200) {
    die("skip Internal function observers require PHP 8.2 or newer");
}
?>
--ENV--
OTEL_PHP_INFERRED_SPANS_ENABLED=true
--INI--
extension=/otel/opentelemetry_php_distro.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/../includes/bootstrap_mock.inc
--FILE--
<?php

register_shutdown_function(static function () {
    echo "shutdown\n";
});

$values = [2, 1];
usort($values, static function () {
    // a compile error, E_USER_ERROR is deprecated since PHP 8.4
    eval('function stop_fn() {} function stop_fn() {}');
    return 0;
});
echo "not reached\n";
?>
--EXPECTF--
Fatal error: Cannot redeclare %r(function )?%rstop_fn() %s on line %d
shutdown

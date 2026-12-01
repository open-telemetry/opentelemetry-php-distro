--TEST--
Pre hook skips a typed parameter with a literal default in a function that has no caller frame (a shutdown function)
--DESCRIPTION--
Without a caller the defaults cannot be evaluated by the engine, but a literal default needs no evaluation: it has to be applied, null would fail the type check of the parameter.
--INI--
extension=/otel/opentelemetry_php_distro.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/../includes/bootstrap_mock.inc
--FILE--
<?php
function f($a, int $b = 5, $c = null) {
    var_dump($a, $b, $c);
}

\OpenTelemetry\Distro\hook(null, 'f', pre: fn() => [0 => 1, 2 => 3], post: fn() => null);

register_shutdown_function('f', 1);
echo "main done\n";
?>
--EXPECT--
main done
int(1)
int(5)
int(3)

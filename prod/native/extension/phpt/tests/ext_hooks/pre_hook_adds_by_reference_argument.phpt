--TEST--
Pre hook adds an argument for a parameter that is taken by reference
--DESCRIPTION--
The caller did not pass it, the function still has to find a reference in the slot. The parameter is reached by its index and by its name.
--INI--
extension=/otel/opentelemetry_php_distro.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/../includes/bootstrap_mock.inc
--FILE--
<?php
function g($a, &$b = null) {
    $b = 'set by g';
    echo "g($a) ok\n";
}

\OpenTelemetry\Distro\hook(null, 'g', pre: fn() => [1 => 'by index'], post: fn() => null);
g(1);

function h($a, &$b = null) {
    $b = 'set by h';
    echo "h($a) ok\n";
}

\OpenTelemetry\Distro\hook(null, 'h', pre: fn() => ['b' => 'by name'], post: fn() => null);
h(2);

// an internal function with a by-reference parameter that the caller did not pass
\OpenTelemetry\Distro\hook(null, 'preg_match', pre: fn() => [2 => []], post: fn() => null);
var_dump(preg_match('/a/', 'cat'));

// the case of the review: an internal function whose by-reference count the caller did not pass, reached by its name
\OpenTelemetry\Distro\hook(null, 'str_ireplace', pre: fn() => ['count' => 1], post: fn() => null);
var_dump(str_ireplace('x', 'y', 'axb'));
echo "done\n";
?>
--EXPECT--
g(1) ok
h(2) ok
int(1)
string(3) "ayb"
done

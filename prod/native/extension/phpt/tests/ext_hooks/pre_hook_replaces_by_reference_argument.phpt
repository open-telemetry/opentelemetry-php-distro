--TEST--
Pre hook replaces the value of an argument that is passed by reference, the reference is kept
--DESCRIPTION--
The slot of a by-reference argument holds a reference. Replacing it with the plain value breaks the link with the variable of the caller, and an internal function that takes the argument by reference then fails on it.
--INI--
extension=/otel/opentelemetry_php_distro.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/../includes/bootstrap_mock.inc
--FILE--
<?php
// internal function, by reference
\OpenTelemetry\Distro\hook(null, 'sort', pre: fn() => [0 => [3, 1, 2]], post: fn() => null);
$x = [9, 8];
sort($x);
echo json_encode($x), "\n";

// user function, by reference: the value of the first argument is replaced, the function writes to it
function byref(&$out, $in) { $out = $in * 2; }
\OpenTelemetry\Distro\hook(null, 'byref', pre: function ($o, array $params) { $params[1] = 21; return $params; }, post: fn() => null);
$r = null;
byref($r, 1);
var_dump($r);

// the hook returns the parameters it was given: an argument it did not change keeps its reference
function untouched(&$out, $in) { $out = "set by the function, in=$in"; }
\OpenTelemetry\Distro\hook(null, 'untouched', pre: function ($o, array $params) { $params[1] = 7; return $params; }, post: fn() => null);
$u = null;
untouched($u, 1);
var_dump($u);

// internal function with a by-reference count (it crashed): the hook returns the parameters it was given, changed
\OpenTelemetry\Distro\hook(null, 'str_ireplace', pre: function ($o, array $params) { $params[2] = 'a-x-b'; return $params; }, post: fn() => null);
$count = 0;
var_dump(str_ireplace('x', 'y', 'axb', $count));
var_dump($count);
?>
--EXPECT--
[1,2,3]
int(42)
string(25) "set by the function, in=7"
string(5) "a-y-b"
int(1)

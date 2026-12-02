--TEST--
Pre hook returns an array that still holds references (foreach by reference), the arguments stay valid
--DESCRIPTION--
A reference left in the returned array must not end up inside the reference of a by-reference argument.
--INI--
extension=/otel/opentelemetry_php_distro.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/../includes/bootstrap_mock.inc
--FILE--
<?php
function byref(&$out, $in) { $out = "in=$in"; }
\OpenTelemetry\Distro\hook(null, 'byref', pre: function ($o, array $params) {
    foreach ($params as &$p) {
        if (is_int($p)) {
            $p = $p + 1;
        }
    }
    return $params;
}, post: fn() => null);
$r = null;
byref($r, 1);
var_dump($r);

\OpenTelemetry\Distro\hook(null, 'str_ireplace', pre: function ($o, array $params) {
    foreach ($params as &$p) {
    }
    return $params;
}, post: fn() => null);
$count = 0;
var_dump(str_ireplace('x', 'y', 'axb', $count));
var_dump($count);
?>
--EXPECT--
string(4) "in=2"
string(3) "ayb"
int(1)

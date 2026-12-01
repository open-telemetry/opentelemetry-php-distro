--TEST--
Check that a numeric name of SpanAttribute stays a string key
--DESCRIPTION--
As in opentelemetry-php-instrumentation the key is the string that the attribute gave, not an integer: a handler that passes the key to a function with a string parameter works under strict_types.
--SKIPIF--
<?php if (PHP_VERSION_ID < 80100) die('skip requires PHP >= 8.1'); ?>
--ENV--
OTEL_PHP_SCOPED_DEPS_ENABLED=false
--INI--
extension=/otel/opentelemetry_php_distro.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/../includes/bootstrap_mock_unscoped.inc
opentelemetry_distro.attr_hooks_enabled = On
--FILE--
<?php
declare(strict_types=1);

namespace OpenTelemetry\API\Instrumentation;

include dirname(__DIR__) . '/mocks/WithSpan.php';
include dirname(__DIR__) . '/mocks/SpanAttribute.php';

class WithSpanHandler
{
    public static function pre($object, array $params, ?string $class, string $function, ?string $filename, ?int $lineno, array $spanArgs, array $attributes): void
    {
        foreach ($attributes as $key => $value) {
            echo get_debug_type($key), ' ', var_export($key, true), ' => ', var_export($value, true), "\n";
        }
    }

    public static function post(): void
    {
    }
}

class Subject
{
    #[SpanAttribute('42')]
    public string $number = 'on a property';

    #[WithSpan]
    public function run(#[SpanAttribute('123')] string $x, #[SpanAttribute('name')] string $y): void
    {
    }
}

(new Subject())->run('X', 'Y');
?>
--EXPECT--
string '123' => 'X'
string 'name' => 'Y'
string '42' => 'on a property'

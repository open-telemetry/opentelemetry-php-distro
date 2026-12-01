--TEST--
WithSpan declared on an interface applies to a method that a subclass inherits from a parent and implements the interface with
--XFAIL--
interface attributes are looked up through the interfaces of the class that declares the method (func->common.scope), here that is the parent; the same limitation exists in opentelemetry-php-instrumentation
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
namespace OpenTelemetry\API\Instrumentation;

include dirname(__DIR__) . '/mocks/WithSpan.php';

class WithSpanHandler
{
    public static function pre($object, array $params, ?string $class, string $function, ?string $filename, ?int $lineno, array $spanArgs, array $attributes): void
    {
        echo get_class($object), ' ', json_encode($spanArgs), "\n";
    }

    public static function post(): void
    {
    }
}

interface I
{
    #[WithSpan('from.interface')]
    public function run(): void;
}

class Base
{
    public function run(): void
    {
    }
}

class Child extends Base implements I
{
}

(new Child())->run();
?>
--EXPECT--
OpenTelemetry\API\Instrumentation\Child {"name":"from.interface"}

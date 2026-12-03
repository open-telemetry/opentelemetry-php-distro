--TEST--
A hook added by an autoloader while the arguments of #[WithSpan] are evaluated does not disturb the observer of another extension
--EXTENSIONS--
zend_test
--SKIPIF--
<?php if (PHP_VERSION_ID < 80200) die('skip requires PHP >= 8.2'); ?>
--ENV--
OTEL_PHP_SCOPED_DEPS_ENABLED=false
--INI--
extension=/otel/opentelemetry_php_distro.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/../includes/bootstrap_mock_unscoped.inc
opentelemetry_distro.attr_hooks_enabled = On
zend_test.observer.enabled=1
zend_test.observer.show_output=1
zend_test.observer.observe_function_names=f
--FILE--
<?php
include dirname(__DIR__) . '/mocks/WithSpan.php';
include dirname(__DIR__) . '/mocks/SpanAttribute.php';
include dirname(__DIR__) . '/mocks/WithSpanHandler.php';

use OpenTelemetry\API\Instrumentation\WithSpan;
use OpenTelemetry\API\Trace\SpanKind;

// SpanKind is not loaded when f() is called for the first time. Zend initializes the observer slot of f(), which evaluates the
// arguments of the attribute, which autoloads SpanKind, and the autoloader adds a hook to f() in the middle of that.
spl_autoload_register(function (string $class): void {
    if ($class === SpanKind::class) {
        \OpenTelemetry\Distro\hook(null, 'f', pre: static fn () => print("pre hook\n"));
        include dirname(__DIR__) . '/mocks/SpanKind.php';
    }
});

#[WithSpan('f', SpanKind::KIND_PRODUCER)]
function f(): void
{
    echo "in f\n";
}

f();
?>
--EXPECTF--
%A<f>
%Apre hook
%Astring(3) "pre"
in f
%Astring(4) "post"
</f>
%A
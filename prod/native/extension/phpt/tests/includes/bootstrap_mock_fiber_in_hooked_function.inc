<?php
declare(strict_types=1);

// Same as bootstrap_mock.inc, but the bootstrap suspends a Fiber inside a hooked internal function (array_map() calling back
// the userland). The request is not functional then, the Fiber is resumed by the script, when it already is.
$prefix = getenv('OTEL_PHP_SCOPER_PREFIX') ?: 'OTelDistroScoped';
$scopedClass = $prefix . '\\OpenTelemetry\\Distro\\PhpPartFacade';

if (!class_exists($scopedClass, false)) {
    eval("namespace {$prefix}\\OpenTelemetry\\Distro; " . <<<'PHP'
    final class PhpPartFacade {
        public static function bootstrap(string $nativePartVersion, int $maxEnabledLogLevel, float $requestInitStartTime): bool {
            \OpenTelemetry\Distro\hook(
                null,
                'array_map',
                pre: static function (): void { echo "pre\n"; },
                post: static function (): void { echo "post\n"; },
            );
            $GLOBALS['bootstrapFiber'] = new \Fiber(static function (): void {
                \array_map(static function (int $value): int { \Fiber::suspend(); return $value; }, [1]);
            });
            $GLOBALS['bootstrapFiber']->start();
            return true;
        }
        public static function shutdown(): void {}
        public static function handleError(): void {}
        public static function inferredSpans(int $durationMs, bool $internalFunction): bool { return true; }
        public static function inferredSpansHookedFunction(bool $exiting): bool { return true; }
        public static function debugPreHook(mixed $object, array $params, ?string $class, string $function, ?string $filename, ?int $lineno): void {}
        public static function debugPostHook(mixed $object, array $params, mixed $retval, ?\Throwable $exception): void {}
    }
    PHP);
}

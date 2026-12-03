<?php
declare(strict_types=1);

// Same as bootstrap_mock.inc, but the bootstrap itself registers a post-only hook on strtoupper() and calls it. The request is not
// functional until bootstrap() has returned, so the hook must not run in there.
$prefix = getenv('OTEL_PHP_SCOPER_PREFIX') ?: 'OTelDistroScoped';
$scopedClass = $prefix . '\\OpenTelemetry\\Distro\\PhpPartFacade';

if (!class_exists($scopedClass, false)) {
    eval("namespace {$prefix}\\OpenTelemetry\\Distro; " . <<<'PHP'
    final class PhpPartFacade {
        public static function bootstrap(string $nativePartVersion, int $maxEnabledLogLevel, float $requestInitStartTime): bool {
            \OpenTelemetry\Distro\hook(null, 'strtoupper', post: static function (): void { echo "post in bootstrap\n"; });
            echo \strtoupper('bootstrap'), "\n";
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

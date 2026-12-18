--TEST--
Native metrics exporter accepts reference-backed histogram boundaries
--ENV--
OTEL_PHP_SCOPED_DEPS_ENABLED=false
--INI--
extension=/otel/opentelemetry_php_distro.so
opentelemetry_distro.bootstrap_php_part_file={PWD}/includes/bootstrap_mock_unscoped.inc
--FILE--
<?php
declare(strict_types=1);

namespace OpenTelemetry\SDK\Metrics\Data {
    // The native converter dispatches on the SDK histogram class name.
    final class Histogram
    {
        public function __construct(public array $dataPoints, public int $temporality)
        {
        }
    }
}

namespace {
    use OpenTelemetry\SDK\Metrics\Data\Histogram;

    use function OpenTelemetry\Distro\OtlpExporters\convert_metrics;

    $attributes = new class {
        public function toArray(): array { return []; }
        public function getDroppedAttributesCount(): int { return 0; }
    };
    $metadata = new class ($attributes) {
        public function __construct(private object $attributes) {}
        public function getAttributes(): object { return $this->attributes; }
        public function getSchemaUrl(): ?string { return null; }
        public function getName(): string { return 'test'; }
        public function getVersion(): ?string { return null; }
    };
    $point = (object) [
        'attributes' => $attributes,
        'startTimestamp' => 1,
        'timestamp' => 2,
        'count' => 1,
        'sum' => 0.12,
        'min' => 0.12,
        'max' => 0.12,
        'bucketCounts' => [0, 1],
        'explicitBounds' => [0.1],
        'exemplars' => [],
    ];
    $batch = [(object) [
        'resource' => $metadata,
        'instrumentationScope' => $metadata,
        'name' => 'test.histogram',
        'description' => null,
        'unit' => null,
        'data' => new Histogram([$point], 2),
    ]];

    $literalPayload = convert_metrics($batch);
    $boundary = 0.1;
    $point->explicitBounds = [&$boundary];
    $referencePayload = convert_metrics($batch);

    // OTLP explicit bounds are encoded as little-endian doubles.
    var_dump(str_contains($referencePayload, pack('e', $boundary)));
    var_dump($referencePayload === $literalPayload);
}
?>
--EXPECT--
bool(true)
bool(true)

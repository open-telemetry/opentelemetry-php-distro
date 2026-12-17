<?php

declare(strict_types=1);

// Minimal OTLP/HTTP endpoint: logs every request, answers 200

$requestUri = is_string($_SERVER['REQUEST_URI'] ?? null) ? $_SERVER['REQUEST_URI'] : '';
$bodySize = strlen((string)file_get_contents('php://input'));
file_put_contents('/tmp/collector.log', date('H:i:s') . ' ' . $requestUri . ' ' . $bodySize . "\n", FILE_APPEND | LOCK_EX);
header('Content-Type: application/x-protobuf');
http_response_code(200);

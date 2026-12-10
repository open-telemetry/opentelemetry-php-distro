<?php
// Minimal OTLP/HTTP endpoint: logs every request, answers 200
file_put_contents('/tmp/collector.log', date('H:i:s') . ' ' . $_SERVER['REQUEST_URI'] . ' ' . strlen(file_get_contents('php://input')) . "\n", FILE_APPEND | LOCK_EX);
header('Content-Type: application/x-protobuf');
http_response_code(200);

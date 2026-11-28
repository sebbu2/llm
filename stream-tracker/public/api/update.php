<?php
declare(strict_types=1);
require dirname(__DIR__, 2) . '/lib.php';

if ($_SERVER['REQUEST_METHOD'] !== 'POST') json_response(['ok' => false, 'error' => 'POST required'], 405);
require_auth();

$input = json_decode(file_get_contents('php://input'), true);
if (!is_array($input)) json_response(['ok' => false, 'error' => 'Expected JSON body'], 400);
try {
    $parsed = parse_stream_url((string)($input['url'] ?? $input['text'] ?? ''));
    $record = enrich_stream($parsed);
    $record['shared_at'] = date(DATE_ATOM);
    $record['status'] = 'watching';
    write_current($record);
    append_history($record);
    json_response(['ok' => true, 'stream' => $record]);
} catch (InvalidArgumentException $e) {
    json_response(['ok' => false, 'error' => $e->getMessage()], 400);
} catch (Throwable $e) {
    error_log((string)$e);
    json_response(['ok' => false, 'error' => 'Server error'], 500);
}

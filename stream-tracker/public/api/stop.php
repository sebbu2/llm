<?php
declare(strict_types=1);
require dirname(__DIR__, 2) . '/lib.php';
if ($_SERVER['REQUEST_METHOD'] !== 'POST') json_response(['ok' => false, 'error' => 'POST required'], 405);
require_auth();
$old = read_current();
if ($old) {
    $old['status'] = 'stopped';
    $old['stopped_at'] = date(DATE_ATOM);
    append_history($old);
}
write_current(['status' => 'stopped', 'stopped_at' => date(DATE_ATOM)]);
json_response(['ok' => true]);

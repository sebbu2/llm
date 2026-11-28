<?php
declare(strict_types=1);
require dirname(__DIR__, 2) . '/lib.php';
if ($_SERVER['REQUEST_METHOD'] !== 'POST') json_response(['ok' => false, 'error' => 'POST required'], 405);
$installation = require_auth();
$uid = (string)$installation['user_id'];
$old = read_user_current($uid);
if ($old) {
    $old['status'] = 'stopped';
    $old['stopped_at'] = date(DATE_ATOM);
    append_user_history($uid, $old);
}
write_user_current($uid, ['status' => 'stopped', 'stopped_at' => date(DATE_ATOM), 'user_id' => $uid]);
json_response(['ok' => true]);

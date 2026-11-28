<?php
declare(strict_types=1);
require dirname(__DIR__, 2) . '/lib.php';
$userId = require_session_user();
$path = history_path_for_user($userId);
$items = [];
if (is_file($path)) {
    foreach (array_reverse(file($path, FILE_IGNORE_NEW_LINES | FILE_SKIP_EMPTY_LINES) ?: []) as $line) {
        $v = json_decode($line, true);
        if (is_array($v)) $items[] = $v;
    }
}
json_response(['ok' => true, 'history' => $items]);

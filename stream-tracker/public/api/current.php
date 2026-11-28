<?php
declare(strict_types=1);
require dirname(__DIR__, 2) . '/lib.php';
$userId = require_session_user();
$record = read_user_current($userId);
if (!$record) json_response(['ok' => true, 'stream' => null]);
json_response(['ok' => true, 'stream' => $record]);

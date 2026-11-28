<?php
declare(strict_types=1);
require dirname(__DIR__, 3) . '/lib.php';
$userId = require_session_user();
$items = array_values(array_map(function($x) {
    unset($x['token_hash']);
    return $x;
}, array_filter(load_installations(), fn($x) => (string)($x['user_id'] ?? '') === $userId)));
json_response(['ok'=>true,'installations'=>$items]);

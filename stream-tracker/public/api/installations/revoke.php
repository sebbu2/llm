<?php
declare(strict_types=1);
require dirname(__DIR__, 3) . '/lib.php';
if ($_SERVER['REQUEST_METHOD'] !== 'POST') json_response(['ok'=>false,'error'=>'POST required'],405);
$userId = require_session_user();
$input = json_decode(file_get_contents('php://input'), true) ?: [];
$id = (string)($input['installation_id'] ?? '');
$items = load_installations(); $found = false;
foreach ($items as &$item) {
    if (($item['installation_id'] ?? '') === $id && (string)($item['user_id'] ?? '') === $userId) {
        $item['revoked_at'] = date(DATE_ATOM); $found = true; break;
    }
}
unset($item);
if (!$found) json_response(['ok'=>false,'error'=>'Installation not found'],404);
save_installations($items);
json_response(['ok'=>true]);

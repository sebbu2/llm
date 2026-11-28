<?php
declare(strict_types=1);
require dirname(__DIR__, 3) . '/lib.php';
if ($_SERVER['REQUEST_METHOD'] !== 'POST') json_response(['ok'=>false,'error'=>'POST required'],405);
$userId = require_session_user();
$input = json_decode(file_get_contents('php://input'), true) ?: [];
$app = strtolower((string)($input['app'] ?? ''));
$allowed = ['macrodroid','automate','tasker','http-shortcuts'];
if (!in_array($app, $allowed, true)) json_response(['ok'=>false,'error'=>'Unsupported automation app'],400);
$token = rtrim(strtr(base64_encode(random_bytes(32)), '+/', '-_'), '=');
$id = bin2hex(random_bytes(12));
$items = load_installations();
$items[] = [
  'installation_id'=>$id, 'user_id'=>$userId, 'automation_app'=>$app,
  'token_hash'=>hash('sha256',$token), 'created_at'=>date(DATE_ATOM),
  'last_used_at'=>null, 'revoked_at'=>null
];
save_installations($items);
json_response([
  'ok'=>true, 'installation_id'=>$id, 'token'=>$token,
  'endpoint'=>rtrim((string)(cfg()['base_url'] ?? ''),'/').'/api/update.php',
  'message'=>'Token created. It is shown only once; include it in the imported automation.'
],201);

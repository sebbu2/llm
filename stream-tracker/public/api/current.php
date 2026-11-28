<?php
declare(strict_types=1);
require dirname(__DIR__, 2) . '/lib.php';
$record = read_current();
if (!$record) json_response(['ok' => true, 'stream' => null]);
json_response(['ok' => true, 'stream' => $record]);

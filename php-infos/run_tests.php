<?php
error_reporting(-1);
ini_set('display_errors', '1');

set_error_handler(function ($severity, $message, $file, $line) {
    throw new ErrorException($message, 0, $severity, $file, $line);
});

require_once('ReflectionHelper.php');

// Inspect a class with typed/untyped/array/object parameters and deprecated/note/see tags
$_GET = array('action' => 'desc_class', 'class' => 'ReflectionParameter');
ob_start();
include('infos.php');
$output = ob_get_clean();

echo "Rendered " . strlen($output) . " bytes with zero errors/warnings/deprecations.\n";
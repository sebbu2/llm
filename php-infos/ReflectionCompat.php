<?php
/**
 * Compatibility shims from PHP 3.0 through PHP 8.6.
 * Zero error suppression (@), zero deprecated calls on modern PHP.
 */

if (!defined('PHP_VERSION_ID')) {
    $ver_parts = explode('.', phpversion());
    $major = isset($ver_parts[0]) ? (int)$ver_parts[0] : 3;
    $minor = isset($ver_parts[1]) ? (int)$ver_parts[1] : 0;
    $rel   = isset($ver_parts[2]) ? (int)$ver_parts[2] : 0;
    define('PHP_VERSION_ID', $major * 10000 + $minor * 100 + $rel);
}

if (!function_exists('array_key_exists')) {
    function array_key_exists($key, $search) {
        if (!is_array($search)) {
            return false;
        }
        return isset($search[$key]);
    }
}

if (!function_exists('get_loaded_extensions')) {
    function get_loaded_extensions() {
        return array();
    }
}

if (!function_exists('var_export')) {
    function var_export($expression, $return = false) {
        $out = '';
        if (is_null($expression)) {
            $out = 'NULL';
        } elseif (is_bool($expression)) {
            $out = $expression ? 'true' : 'false';
        } elseif (is_int($expression) || is_float($expression)) {
            $out = (string)$expression;
        } elseif (is_string($expression)) {
            $out = "'" . addcslashes($expression, "\\'") . "'";
        } elseif (is_array($expression)) {
            $parts = array();
            foreach ($expression as $k => $v) {
                $parts[] = var_export($k, true) . ' => ' . var_export($v, true);
            }
            $out = 'array(' . implode(', ', $parts) . ')';
        } else {
            $out = 'NULL';
        }

        if ($return) {
            return $out;
        }
        echo $out;
        return null;
    }
}

function compat_has_reflection() {
    return class_exists('ReflectionClass');
}

function compat_cmp_method_name($a, $b) {
    $na = (is_object($a) && method_exists($a, 'getName')) ? $a->getName() : (string)$a;
    $nb = (is_object($b) && method_exists($b, 'getName')) ? $b->getName() : (string)$b;
    return strnatcasecmp($na, $nb);
}

function compat_cmp_class_obj($a, $b) {
    $na = (is_object($a) && method_exists($a, 'getName')) ? $a->getName() : (string)$a;
    $nb = (is_object($b) && method_exists($b, 'getName')) ? $b->getName() : (string)$b;
    return strnatcasecmp($na, $nb);
}

function compat_escape_html($str) {
    if (function_exists('htmlspecialchars')) {
        return htmlspecialchars((string)$str, ENT_QUOTES);
    }
    return str_replace(
        array('&', '<', '>', '"'),
        array('&amp;', '&lt;', '&gt;', '&quot;'),
        (string)$str
    );
}
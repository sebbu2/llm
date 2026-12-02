<?php
require_once(__DIR__ . '/../ReflectionCompat.php');
require_once(__DIR__ . '/../ReflectionHelper.php');
require_once(__DIR__ . '/../DocComparator.php');

class TestRunner
{
    private $passed = 0;
    private $failed = 0;

    public function assertTrue($condition, $message)
    {
        if ($condition) {
            $this->passed++;
        } else {
            $this->failed++;
            echo "[FAIL] " . $message . "\n";
        }
    }

    public function assertEquals($expected, $actual, $message)
    {
        if ($expected === $actual) {
            $this->passed++;
        } else {
            $this->failed++;
            echo "[FAIL] " . $message . "\n  Expected: " . var_export($expected, true)
               . "\n  Actual:   " . var_export($actual, true) . "\n";
        }
    }

    public function assertContains($needle, $haystack, $message)
    {
        if (strpos((string)$haystack, (string)$needle) !== false) {
            $this->passed++;
        } else {
            $this->failed++;
            echo "[FAIL] " . $message . "\n  Missing substring: " . $needle
               . "\n  In output: " . $haystack . "\n";
        }
    }

    public function summary()
    {
        echo "\nTests passed: {$this->passed}, failed: {$this->failed}\n";
        return $this->failed === 0 ? 0 : 1;
    }
}

$t = new TestRunner();

// 1. Compatibility tests
$t->assertTrue(defined('PHP_VERSION_ID'), 'PHP_VERSION_ID should be defined');
$t->assertTrue(array_key_exists('a', array('a' => 1)), 'array_key_exists finds existing key');
$t->assertTrue(!array_key_exists('b', array('a' => 1)), 'array_key_exists returns false for missing key');
$t->assertEquals('array(0 => \'x\', 1 => \'y\')', var_export(array('x', 'y'), true), 'var_export formats arrays');
$t->assertEquals('&lt;script&gt;', compat_escape_html('<script>'), 'compat_escape_html escapes angle brackets');

// 2. ReflectionHelper formatting tests
$t->assertEquals('null', print_value(null), 'print_value formats null');
$t->assertEquals('array(0 => 1, 1 => 2)', print_value(array(1, 2), true), 'print_value formats compact array');

$rf = new ReflectionFunction('strlen');
ob_start();
print_function($rf);
$fnOut = ob_get_clean();
$t->assertContains('strlen(', $fnOut, 'print_function renders function name');

// 3. Index action routing tests (list_ext & desc_ext)
$_GET = array('action' => 'list_ext');
ob_start();
include(__DIR__ . '/../index.php');
$listExtOut = ob_get_clean();
$t->assertContains('<h1>Extensions</h1>', $listExtOut, 'list_ext renders Extensions heading');

$_GET = array('action' => 'desc_ext', 'ext' => 'Reflection');
ob_start();
include(__DIR__ . '/../index.php');
$descExtOut = ob_get_clean();
$t->assertContains('<h1>Reflection</h1>', $descExtOut, 'desc_ext renders Reflection extension');
$t->assertContains('ReflectionClass', $descExtOut, 'desc_ext lists ReflectionClass');

// 4. DocComparator tests against synthetic manual HTML
$tmpDir = sys_get_temp_dir() . '/php_doc_test_' . uniqid();
mkdir($tmpDir, 0777, true);

file_put_contents($tmpDir . '/book.reflection.html', '<html><body>Extension</body></html>');
file_put_contents(
    $tmpDir . '/class.sampletarget.html',
    '<html><body>'
    . '<div class="classsynopsis">class SampleTarget extends SampleBase implements SampleInterface {}</div>'
    . '<div class="methodsynopsis"><span class="type">string</span> <span class="methodname">SampleTarget::greet</span>'
    . '(<span class="methodparam"><span class="type">string</span> <span class="parameter">name</span></span>)</div>'
    . '</body></html>'
);

if (!class_exists('SampleBase', false)) {
    eval('
        class SampleBase {}
        interface SampleInterface {}
        class SampleTarget extends SampleBase implements SampleInterface {
            public function greet(string $name): int { return 1; }
        }
    ');
}

$cmp = new DocComparator();
$cmp->loadHtmlDirectory($tmpDir);
$report = $cmp->compare(array('SampleTarget'), array());

$t->assertTrue(
    isset($report['return_type_mismatches']['SampleTarget::greet']),
    'DocComparator detects return type mismatch between Reflection (int) and docs (string)'
);

// Cleanup temp directory
array_map('unlink', glob($tmpDir . '/*'));
rmdir($tmpDir);

exit($t->summary());
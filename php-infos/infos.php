<?php
require_once('ReflectionHelper.php');

$action = isset($_GET['action']) ? $_GET['action'] : (isset($action) ? $action : 'list_ext');
$class  = isset($_GET['class'])  ? $_GET['class']  : '';
$ext    = isset($_GET['ext'])    ? $_GET['ext']    : '';

if (!compat_has_reflection()) {
    echo '<p>Reflection extension is not available on PHP ' . compat_escape_html(phpversion()) . '.</p>';
    if (function_exists('get_declared_classes')) {
        $dc = get_declared_classes();
        natcasesort($dc);
        echo '<h2>Declared Classes</h2>';
        foreach ($dc as $cn) {
            echo compat_escape_html($cn) . '<br/>' . "\r\n";
        }
    }
    exit;
}

$exts = get_loaded_extensions();

if ($action == '') {
    echo 'action must be defined : list_proj or list_ext by default.';
} elseif ($action == 'list_proj') {
    if (!isset($classes) || !is_array($classes) || !isset($functions) || !is_array($functions)) {
        echo 'you must list the $classes and the $functions.<br/>' . "\r\n";
        die();
    }
    echo '<h1>Classes</h1>' . "\r\n";
    natcasesort($classes);
    foreach ($classes as $clName) {
        $enc = urlencode($clName);
        echo '<a href="?action=desc_class&amp;class=' . $enc . '">' . compat_escape_html($clName) . '</a><br/>' . "\r\n";
    }

    echo '<h1>Functions</h1>' . "\r\n";
    foreach ($functions as $function) {
        $fct = new ReflectionFunction($function);
        print_function($fct);
    }
} elseif ($action == 'list_ext') {
    echo '<h1>Extensions</h1>' . "\r\n";
    natcasesort($exts);
    foreach ($exts as $extName) {
        $enc = urlencode($extName);
        echo '<a href="?action=desc_ext&amp;ext=' . $enc . '">' . compat_escape_html($extName) . '</a><br/>' . "\r\n";
    }
} elseif ($action == 'desc_ext' && $ext != '') {
    $e = new ReflectionExtension($ext);
    echo '<h1>' . compat_escape_html($e->getName()) . '</h1>';
    if ($e->getVersion() !== null && $e->getVersion() !== false) {
        echo 'Version = ' . compat_escape_html(print_value($e->getVersion()));
    }
    echo "\r\n\r\n";
    compat_print_attributes($e);

    $cls = $e->getClasses();
    usort($cls, 'compat_cmp_class_obj');
    echo '<h2>Classes</h2>' . "\r\n";
    foreach ($cls as $cl) {
        $cln = $cl->getName();
        if (method_exists($cl, 'isEnum') && $cl->isEnum()) echo 'enum ';
        if (method_exists($cl, 'isInterface') && $cl->isInterface()) echo 'interface ';
        if (method_exists($cl, 'isTrait') && $cl->isTrait()) echo 'trait ';
        if (method_exists($cl, 'isReadOnly') && $cl->isReadOnly()) echo 'readonly ';
        if (method_exists($cl, 'isAbstract') && $cl->isAbstract()) echo 'abstract ';
        if (method_exists($cl, 'isInstantiable') && !$cl->isInstantiable()) echo 'non-instantiable ';
        echo '<a href="?action=desc_class&amp;class=' . urlencode($cln) . '">' . compat_escape_html($cln) . '</a><br/>' . "\r\n";
    }
    echo "\r\n";

    $dps = $e->getDependencies();
    echo '<h2>Dependencies</h2>' . "\r\n";
    echo '<pre>' . compat_escape_html(var_export($dps, true)) . '</pre>' . "\r\n";

    $fcts = $e->getFunctions();
    usort($fcts, 'compat_cmp_method_name');
    echo '<h2>Functions</h2>' . "\r\n";
    foreach ($fcts as $fct) {
        print_function($fct);
    }
    echo "\r\n";

    $cts = $e->getConstants();
    echo '<h2>Constants</h2>' . "\r\n";
    foreach ($cts as $ct => $vl) {
        echo compat_escape_html($ct) . ' = ' . compat_escape_html(print_value($vl)) . '<br/>' . "\r\n";
    }
    echo "\r\n";

    $inis = $e->getINIEntries();
    echo '<h2>INI entries</h2>' . "\r\n";
    foreach ($inis as $ini => $vl) {
        echo compat_escape_html($ini) . ' = ' . compat_escape_html(print_value($vl)) . '<br/>' . "\r\n";
    }
    echo "\r\n";
} elseif ($action == 'desc_class' && $class != '') {
    $cl = new ReflectionClass($class);
    echo '<h2>' . compat_escape_html($cl->getName()) . '</h2>' . "\r\n";
    compat_print_attributes($cl);

    $extObj = $cl->getExtension();
    if ($extObj !== null) {
        echo 'Defined in extension <a href="?action=desc_ext&amp;ext=' . urlencode($extObj->getName()) . '">'
           . compat_escape_html($extObj->getName()) . '</a><br/>' . "\r\n";
    }

    $doc = $cl->getDocComment();
    if ($doc !== false) {
        echo nl2br(compat_escape_html($doc)) . '<br/>' . "\r\n";
    }

    if (method_exists($cl, 'isEnum') && $cl->isEnum() && class_exists('ReflectionEnum')) {
        $refEnum = new ReflectionEnum($cl->getName());
        echo '<h3>Enum Cases</h3>' . "\r\n";
        foreach ($refEnum->getCases() as $case) {
            echo compat_escape_html($case->getName());
            if (method_exists($case, 'getBackingValue')) {
                echo ' = ' . compat_escape_html(print_value($case->getBackingValue()));
            }
            echo '<br/>' . "\r\n";
        }
    }

    echo '<h2>Traits</h2>' . "\r\n";
    if (method_exists($cl, 'getTraits')) {
        foreach ($cl->getTraits() as $t) {
            echo '<a href="?action=desc_class&amp;class=' . urlencode($t->getName()) . '">'
               . compat_escape_html($t->getName()) . '</a><br/>' . "\r\n";
        }
    }

    echo '<h2>Trait Aliases</h2>' . "\r\n";
    if (method_exists($cl, 'getTraitAliases')) {
        foreach ($cl->getTraitAliases() as $alias => $target) {
            echo compat_escape_html($alias) . ' =&gt; ' . compat_escape_html($target) . '<br/>' . "\r\n";
        }
    }

    echo '<h2>Interfaces</h2>' . "\r\n";
    foreach ($cl->getInterfaces() as $iface) {
        echo '<a href="?action=desc_class&amp;class=' . urlencode($iface->getName()) . '">'
           . compat_escape_html($iface->getName()) . '</a><br/>' . "\r\n";
    }

    echo '<h2>Parent classes</h2>' . "\r\n";
    $pc = $cl->getParentClass();
    $parents = array();
    while ($pc !== false && $pc !== null) {
        $parents[] = '<a href="?action=desc_class&amp;class=' . urlencode($pc->getName()) . '">'
                   . compat_escape_html($pc->getName()) . '</a>';
        $pc = $pc->getParentClass();
    }
    echo implode(', ', $parents) . "<br/>\r\n";

    echo '<h2>Constants</h2>' . "\r\n";
    if (method_exists($cl, 'getReflectionConstants')) {
        foreach ($cl->getReflectionConstants() as $rc) {
            compat_print_attributes($rc);
            $prefix = '';
            if (method_exists($rc, 'isFinal') && $rc->isFinal()) $prefix .= 'final ';
            if (method_exists($rc, 'isPrivate') && $rc->isPrivate()) $prefix .= 'private ';
            elseif (method_exists($rc, 'isProtected') && $rc->isProtected()) $prefix .= 'protected ';
            elseif (method_exists($rc, 'isPublic') && $rc->isPublic()) $prefix .= 'public ';
            if (method_exists($rc, 'hasType') && $rc->hasType()) {
                $prefix .= compat_format_type($rc->getType()) . ' ';
            }
            if (method_exists($rc, 'inNamespace')) {
                $prefix .= '[inNs=' . ($rc->inNamespace() ? 'true' : 'false') . '] ';
            }
            echo $prefix . compat_escape_html($rc->getName()) . ' = '
               . compat_escape_html(print_value($rc->getValue())) . '<br/>' . "\r\n";
        }
    } else {
        foreach ($cl->getConstants() as $ct => $vl) {
            echo compat_escape_html($ct) . ' = ' . compat_escape_html(print_value($vl)) . '<br/>' . "\r\n";
        }
    }

    echo '<h3>Methods</h3>' . "\r\n";
    $mths = $cl->getMethods();
    usort($mths, 'compat_cmp_method_name');
    $inherit = false;
    foreach ($mths as $mth) {
        $decl = $mth->getDeclaringClass();
        if (!$inherit && $decl->getName() !== $cl->getName()) {
            echo '<h3>Inherited Methods</h3>' . "\r\n";
            $inherit = true;
        }
        print_class_method($mth);
    }

    echo '<h3>Properties</h3>' . "\r\n";
    foreach ($cl->getProperties() as $prop) {
        print_class_properties($prop);
    }

    echo '<h3>Static Properties</h3>' . "\r\n";
    $sprops = $cl->getStaticProperties();
    foreach ($sprops as $sprop => $sprop_v) {
        $sprop_i = new ReflectionProperty($cl->getName(), $sprop);
        print_class_properties($sprop_i);
        echo '<pre>' . compat_escape_html(var_export($sprop_v, true)) . '</pre>' . "\r\n";
    }

    echo '<h3>Default Properties</h3>' . "\r\n";
    echo '<pre>' . compat_escape_html(var_export($cl->getDefaultProperties(), true)) . '</pre>' . "\r\n";
} else {
    echo '[ERROR]';
}
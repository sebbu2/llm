<?php
require_once('ReflectionHelper.php');

$action = isset($_GET['action']) ? $_GET['action'] : (isset($action) ? $action : 'list_ext');
$class  = isset($_GET['class'])  ? $_GET['class']  : '';
$ext    = isset($_GET['ext'])    ? $_GET['ext']    : '';

// Server-side initial states (also synced client-side via localStorage)
$showAttrs        = isset($_GET['show_attrs']) ? ($_GET['show_attrs'] !== '0') : true;
$showNotes        = isset($_GET['show_notes']) ? ($_GET['show_notes'] !== '0') : true;
$showSeeAlso      = isset($_GET['show_seealso']) ? ($_GET['show_seealso'] !== '0') : true;
$seeAlsoOnlyDepr  = isset($_GET['seealso_only_depr']) ? ($_GET['seealso_only_depr'] === '1') : false;

$bodyClasses = array();
if (!$showAttrs)       $bodyClasses[] = 'hide-attributes';
if (!$showNotes)       $bodyClasses[] = 'hide-notes';
if (!$showSeeAlso)     $bodyClasses[] = 'hide-seealso';
if ($seeAlsoOnlyDepr)  $bodyClasses[] = 'seealso-only-deprecated';
$bodyClassAttr = count($bodyClasses) > 0 ? ' class="' . implode(' ', $bodyClasses) . '"' : '';
?>
<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8" />
<title>PHP Reflection Inspector</title>
<style type="text/css">
body {
    font-family: Consolas, "Courier New", monospace;
    font-size: 13px;
    line-height: 1.45;
    margin: 16px;
    padding-right: 270px;
}
#floating-controls {
    position: fixed;
    top: 12px;
    right: 12px;
    z-index: 9999;
    width: 240px;
    background: #f8f9fa;
    border: 1px solid #adb5bd;
    border-radius: 6px;
    padding: 10px 12px;
    box-shadow: 0 3px 10px rgba(0, 0, 0, 0.15);
    font-family: sans-serif;
    font-size: 12px;
}
#floating-controls h4 {
    margin: 0 0 8px 0;
    font-size: 13px;
    border-bottom: 1px solid #dee2e6;
    padding-bottom: 4px;
}
#floating-controls label {
    display: block;
    margin: 5px 0;
    cursor: pointer;
    user-select: none;
}
#floating-controls label.sub-option {
    margin-left: 16px;
    color: #495057;
}
.symbol-item {
    margin-bottom: 4px;
}
.meta-line {
    font-size: 12px;
    line-height: 1.35;
}
.meta-label {
    font-weight: bold;
}
.meta-deprecated {
    color: #b02a37;
}
.meta-attribute {
    color: #0d6efd;
}
.meta-note {
    color: #6f42c1;
}
.meta-seealso {
    color: #198754;
}

/* Visibility toggles controlled by the fixed top-right box */
body.hide-attributes .meta-attribute,
body.hide-attributes .meta-deprecated {
    display: none;
}
body.hide-notes .meta-note {
    display: none;
}
body.hide-seealso .meta-seealso {
    display: none;
}
body.seealso-only-deprecated .meta-seealso.is-nondeprecated-item {
    display: none;
}
</style>
</head>
<body<?php echo $bodyClassAttr; ?>>

<div id="floating-controls">
    <h4>Display Filters</h4>
    <label>
        <input type="checkbox" id="opt-show-attrs" <?php echo $showAttrs ? 'checked="checked"' : ''; ?> />
        Show attributes
    </label>
    <label>
        <input type="checkbox" id="opt-show-notes" <?php echo $showNotes ? 'checked="checked"' : ''; ?> />
        Show note
    </label>
    <label>
        <input type="checkbox" id="opt-show-seealso" <?php echo $showSeeAlso ? 'checked="checked"' : ''; ?> />
        Show see-also
    </label>
    <label class="sub-option">
        <input type="checkbox" id="opt-seealso-only-depr" <?php echo $seeAlsoOnlyDepr ? 'checked="checked"' : ''; ?> />
        See-also only for deprecated
    </label>
</div>

<script type="text/javascript">
(function() {
    var cbAttrs = document.getElementById('opt-show-attrs');
    var cbNotes = document.getElementById('opt-show-notes');
    var cbSeeAlso = document.getElementById('opt-show-seealso');
    var cbSeeAlsoDepr = document.getElementById('opt-seealso-only-depr');

    function loadPref(key, fallback) {
        try {
            var v = window.localStorage.getItem(key);
            if (v === '1') return true;
            if (v === '0') return false;
        } catch (e) {}
        return fallback;
    }

    function savePref(key, val) {
        try {
            window.localStorage.setItem(key, val ? '1' : '0');
        } catch (e) {}
    }

    cbAttrs.checked = loadPref('phpinfos_show_attrs', cbAttrs.checked);
    cbNotes.checked = loadPref('phpinfos_show_notes', cbNotes.checked);
    cbSeeAlso.checked = loadPref('phpinfos_show_seealso', cbSeeAlso.checked);
    cbSeeAlsoDepr.checked = loadPref('phpinfos_seealso_only_depr', cbSeeAlsoDepr.checked);

    function applyClasses() {
        document.body.classList.toggle('hide-attributes', !cbAttrs.checked);
        document.body.classList.toggle('hide-notes', !cbNotes.checked);
        document.body.classList.toggle('hide-seealso', !cbSeeAlso.checked);
        document.body.classList.toggle('seealso-only-deprecated', cbSeeAlsoDepr.checked);
        cbSeeAlsoDepr.disabled = !cbSeeAlso.checked;

        savePref('phpinfos_show_attrs', cbAttrs.checked);
        savePref('phpinfos_show_notes', cbNotes.checked);
        savePref('phpinfos_show_seealso', cbSeeAlso.checked);
        savePref('phpinfos_seealso_only_depr', cbSeeAlsoDepr.checked);
    }

    cbAttrs.addEventListener('change', applyClasses);
    cbNotes.addEventListener('change', applyClasses);
    cbSeeAlso.addEventListener('change', applyClasses);
    cbSeeAlsoDepr.addEventListener('change', applyClasses);
    applyClasses();
})();
</script>

<?php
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
    echo '</body></html>';
    exit;
}

$exts = get_loaded_extensions();

if ($action == '') {
    echo 'action must be defined : list_proj or list_ext by default.';
} elseif ($action == 'list_proj') {
    if (!isset($classes) || !is_array($classes) || !isset($functions) || !is_array($functions)) {
        echo 'you must list the $classes and the $functions.<br/>' . "\r\n";
        echo '</body></html>';
        exit;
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
    echo "\r\n";
    compat_print_metadata($e, 1);

    $cls = $e->getClasses();
    usort($cls, 'compat_cmp_class_obj');
    echo '<h2>Classes</h2>' . "\r\n";
    foreach ($cls as $cl) {
        $cln = $cl->getName();
        echo '<div class="symbol-item">';
        if (method_exists($cl, 'isEnum') && $cl->isEnum()) echo 'enum ';
        if (method_exists($cl, 'isInterface') && $cl->isInterface()) echo 'interface ';
        if (method_exists($cl, 'isTrait') && $cl->isTrait()) echo 'trait ';
        if (method_exists($cl, 'isReadOnly') && $cl->isReadOnly()) echo 'readonly ';
        if (method_exists($cl, 'isAbstract') && $cl->isAbstract()) echo 'abstract ';
        if (method_exists($cl, 'isInstantiable') && !$cl->isInstantiable()) echo 'non-instantiable ';
        echo '<a href="?action=desc_class&amp;class=' . urlencode($cln) . '">' . compat_escape_html($cln) . '</a>';
        compat_print_metadata($cl, 1);
        echo '</div>' . "\r\n";
    }

    $dps = $e->getDependencies();
    echo '<h2>Dependencies</h2>' . "\r\n";
    echo '<pre>' . compat_escape_html(var_export($dps, true)) . '</pre>' . "\r\n";

    $fcts = $e->getFunctions();
    usort($fcts, 'compat_cmp_method_name');
    echo '<h2>Functions</h2>' . "\r\n";
    foreach ($fcts as $fct) {
        print_function($fct);
    }

    $cts = $e->getConstants();
    echo '<h2>Constants</h2>' . "\r\n";
    foreach ($cts as $ct => $vl) {
        echo compat_escape_html($ct) . ' = ' . compat_escape_html(print_value($vl)) . '<br/>' . "\r\n";
    }

    $inis = $e->getINIEntries();
    echo '<h2>INI entries</h2>' . "\r\n";
    foreach ($inis as $ini => $vl) {
        echo compat_escape_html($ini) . ' = ' . compat_escape_html(print_value($vl)) . '<br/>' . "\r\n";
    }
} elseif ($action == 'desc_class' && $class != '') {
    $cl = new ReflectionClass($class);
    echo '<h2>' . compat_escape_html($cl->getName()) . '</h2>' . "\r\n";
    compat_print_metadata($cl, 1);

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
            echo '<div class="symbol-item">';
            echo compat_escape_html($case->getName());
            if (method_exists($case, 'getBackingValue')) {
                echo ' = ' . compat_escape_html(print_value($case->getBackingValue()));
            }
            compat_print_metadata($case, 1);
            echo '</div>' . "\r\n";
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
            echo '<div class="symbol-item">';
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
               . compat_escape_html(print_value($rc->getValue()));
            compat_print_metadata($rc, 1);
            echo '</div>' . "\r\n";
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
?>
</body>
</html>
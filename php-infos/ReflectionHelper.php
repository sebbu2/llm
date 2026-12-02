<?php
require_once('ReflectionCompat.php');

function compat_format_type($type, $separator = '|') {
    if ($type === null || $type === false) {
        return '';
    }

    if (is_string($type)) {
        return compat_escape_html($type);
    }

    if (class_exists('ReflectionUnionType') && ($type instanceof ReflectionUnionType)) {
        $items = array();
        foreach ($type->getTypes() as $subType) {
            $formatted = compat_format_type($subType, '&');
            if ($formatted !== '') {
                $items[] = $formatted;
            }
        }
        return implode(' | ', $items);
    }

    if (class_exists('ReflectionIntersectionType') && ($type instanceof ReflectionIntersectionType)) {
        $items = array();
        foreach ($type->getTypes() as $subType) {
            $formatted = compat_format_type($subType, '|');
            if ($formatted !== '') {
                $items[] = $formatted;
            }
        }
        return implode(' & ', $items);
    }

    if (class_exists('ReflectionNamedType') && ($type instanceof ReflectionNamedType)) {
        $name = compat_escape_html($type->getName());
        if ($type->allowsNull() && $name !== 'mixed' && $name !== 'null') {
            return '?' . $name;
        }
        return $name;
    }

    if (method_exists($type, 'getName')) {
        $name = compat_escape_html($type->getName());
        if (method_exists($type, 'allowsNull') && $type->allowsNull() && $name !== 'mixed') {
            return '?' . $name;
        }
        return $name;
    }

    return compat_escape_html((string)$type);
}

function print_type($type) {
    $formatted = compat_format_type($type, '|');
    if ($formatted !== '') {
        echo $formatted . ' ';
    }
}

function print_value($val, $compact = false) {
    if ($val === null) {
        return 'null';
    }
    if ($compact && is_array($val)) {
        $parts = array();
        foreach ($val as $k => $v) {
            $parts[] = print_value($k, true) . ' => ' . print_value($v, true);
        }
        return 'array(' . implode(', ', $parts) . ')';
    }
    return var_export($val, true);
}

function compat_print_attributes($reflector) {
    if (!is_object($reflector) || !method_exists($reflector, 'getAttributes')) {
        return;
    }
    $attrs = $reflector->getAttributes();
    if (count($attrs) === 0) {
        return;
    }
    echo '<div class="attributes">Attributes: ';
    $rendered = array();
    foreach ($attrs as $attr) {
        $line = compat_escape_html($attr->getName());
        if (method_exists($attr, 'getNamespaceName') && $attr->getNamespaceName() !== '') {
            $line .= ' [ns=' . compat_escape_html($attr->getNamespaceName())
                   . ', short=' . compat_escape_html($attr->getShortName())
                   . ', inNs=' . (method_exists($attr, 'inNamespace') && $attr->inNamespace() ? 'yes' : 'no') . ']';
        }
        $args = $attr->getArguments();
        if (count($args) > 0) {
            $line .= '(' . compat_escape_html(print_value($args, true)) . ')';
        }
        $rendered[] = $line;
    }
    echo implode(', ', $rendered) . "</div>\r\n";
}

function print_argument($prm) {
    $isOptional = method_exists($prm, 'isOptional') ? $prm->isOptional() : false;
    if ($isOptional) {
        echo '[';
    }

    if (method_exists($prm, 'getDocComment')) {
        $pdoc = $prm->getDocComment();
        if ($pdoc !== false && $pdoc !== null) {
            echo '/* ' . compat_escape_html($pdoc) . ' */ ';
        }
    }

    if (method_exists($prm, 'hasType') && $prm->hasType()) {
        print_type($prm->getType());
    } elseif (method_exists($prm, 'getClass')) {
        $cls = $prm->getClass();
        if ($cls !== null) {
            echo compat_escape_html($cls->getName()) . ' ';
        } elseif (method_exists($prm, 'isArray') && $prm->isArray()) {
            echo 'array ';
        }
    }

    if (method_exists($prm, 'isPromoted') && $prm->isPromoted()) {
        echo 'promoted ';
    }

    if (method_exists($prm, 'isPassedByReference') && $prm->isPassedByReference()) {
        echo '&amp;';
    }

    if (method_exists($prm, 'isVariadic') && $prm->isVariadic()) {
        echo '...';
    }

    $name = method_exists($prm, 'getName') ? $prm->getName() : (string)$prm->name;
    echo '$' . compat_escape_html($name);

    if ($isOptional && method_exists($prm, 'isDefaultValueAvailable') && $prm->isDefaultValueAvailable()) {
        $val = $prm->getDefaultValue();
        echo '=' . compat_escape_html(print_value($val, true));
    }

    if ($isOptional) {
        echo ']';
    }
}

function print_function($fct) {
    if (!is_object($fct)) {
        echo compat_escape_html((string)$fct) . "()<br/>\r\n";
        return;
    }

    compat_print_attributes($fct);

    if (method_exists($fct, 'hasReturnType') && $fct->hasReturnType()) {
        print_type($fct->getReturnType());
    }

    $fname = method_exists($fct, 'getName') ? $fct->getName() : $fct->name;
    echo compat_escape_html($fname) . '(';

    if (method_exists($fct, 'getParameters')) {
        $prms = $fct->getParameters();
        $prms_c = count($prms);
        for ($i = 0; $i < $prms_c; ++$i) {
            print_argument($prms[$i]);
            if ($i + 1 < $prms_c) {
                echo ', ';
            }
        }
    }

    echo ')<br/>' . "\r\n";
}

function print_class_method($mth) {
    compat_print_attributes($mth);

    if (method_exists($mth, 'isAbstract') && $mth->isAbstract()) {
        echo 'abstract ';
    }
    if (method_exists($mth, 'isFinal') && $mth->isFinal()) {
        echo 'final ';
    }
    if (method_exists($mth, 'isPrivate') && $mth->isPrivate()) {
        echo 'private ';
    } elseif (method_exists($mth, 'isProtected') && $mth->isProtected()) {
        echo 'protected ';
    } elseif (method_exists($mth, 'isPublic') && $mth->isPublic()) {
        echo 'public ';
    }
    if (method_exists($mth, 'isStatic') && $mth->isStatic()) {
        echo 'static ';
    }

    if (method_exists($mth, 'hasReturnType') && $mth->hasReturnType()) {
        print_type($mth->getReturnType());
    }

    $mname = method_exists($mth, 'getName') ? $mth->getName() : $mth->name;
    echo compat_escape_html($mname) . '(';

    if (method_exists($mth, 'getParameters')) {
        $prms = $mth->getParameters();
        $prms_c = count($prms);
        for ($j = 0; $j < $prms_c; ++$j) {
            print_argument($prms[$j]);
            if ($j + 1 < $prms_c) {
                echo ', ';
            }
        }
    }

    echo ')<br/>' . "\r\n";
}

function print_class_properties($prop, $instance = null) {
    compat_print_attributes($prop);

    if (method_exists($prop, 'setAccessible')) {
        $prop->setAccessible(true);
    }

    if (method_exists($prop, 'isReadOnly') && $prop->isReadOnly()) {
        echo 'readonly ';
    }
    if (method_exists($prop, 'isPrivate') && $prop->isPrivate()) {
        echo 'private ';
    } elseif (method_exists($prop, 'isProtected') && $prop->isProtected()) {
        echo 'protected ';
    } elseif (method_exists($prop, 'isPublic') && $prop->isPublic()) {
        echo 'public ';
    }
    if (method_exists($prop, 'isStatic') && $prop->isStatic()) {
        echo 'static ';
    }

    if (method_exists($prop, 'hasType') && $prop->hasType()) {
        print_type($prop->getType());
    }

    $pname = method_exists($prop, 'getName') ? $prop->getName() : $prop->name;
    echo compat_escape_html($pname);

    if (method_exists($prop, 'isReadable')) {
        echo ' [readable=' . ($prop->isReadable() ? 'true' : 'false') . ']';
    }
    if (method_exists($prop, 'isWriteable')) {
        echo ' [writable=' . ($prop->isWriteable() ? 'true' : 'false') . ']';
    }

    if (method_exists($prop, 'isStatic') && $prop->isStatic()) {
        $isDef = method_exists($prop, 'isDefault') ? $prop->isDefault() : true;
        $color = $isDef ? 'green' : 'red';
        echo ' = <span style="color: ' . $color . '">'
           . compat_escape_html(print_value($prop->getValue())) . '</span>';
    } elseif (method_exists($prop, 'hasDefaultValue') && $prop->hasDefaultValue()) {
        echo ' = ' . compat_escape_html(print_value($prop->getDefaultValue(), true));
    } elseif ($instance !== null && method_exists($prop, 'isInitialized') && $prop->isInitialized($instance)) {
        echo ' = ' . compat_escape_html(print_value($prop->getValue($instance), true));
    }

    echo '<br/>' . "\r\n";
}
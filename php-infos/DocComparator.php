<?php
require_once('ReflectionHelper.php');

class DocComparator
{
    private $docIndex;

    public function __construct()
    {
        $this->docIndex = array(
            'extensions' => array(),
            'classes'    => array(),
            'functions'  => array(),
        );
    }

    public function getIndex()
    {
        return $this->docIndex;
    }

    /**
     * Parses extracted HTML files from php.net "Many HTML files" documentation archive.
     */
    public function loadHtmlDirectory($dir)
    {
        if (!is_dir($dir)) {
            throw new RuntimeException('Documentation directory does not exist: ' . $dir);
        }

        $iterator = new RecursiveIteratorIterator(
            new RecursiveDirectoryIterator($dir, RecursiveDirectoryIterator::SKIP_DOTS)
        );

        foreach ($iterator as $file) {
            if (!$file->isFile() || strtolower($file->getExtension()) !== 'html') {
                continue;
            }
            $this->parseHtmlFile($file->getPathname());
        }
    }

    public function parseHtmlFile($path)
    {
        $html = file_get_contents($path);
        if ($html === false || $html === '') {
            return;
        }

        $dom = new DOMDocument();
        $prev = libxml_use_internal_errors(true);
        $loaded = $dom->loadHTML($html);
        libxml_clear_errors();
        libxml_use_internal_errors($prev);

        if (!$loaded) {
            return;
        }

        $xpath = new DOMXPath($dom);
        $baseName = basename($path, '.html');

        // Detect extension overview pages: book.<ext>.html
        if (preg_match('/^book\.([a-z0-9_-]+)$/i', $baseName, $m)) {
            $extName = strtolower($m[1]);
            if (!isset($this->docIndex['extensions'][$extName])) {
                $this->docIndex['extensions'][$extName] = array(
                    'name'      => $extName,
                    'classes'   => array(),
                    'functions' => array(),
                    'constants' => array(),
                );
            }
        }

        // Extract class synopsis blocks: <div class="classsynopsis">
        foreach ($xpath->query("//*[contains(concat(' ', normalize-space(@class), ' '), ' classsynopsis ')]") as $synNode) {
            $text = preg_replace('/\s+/', ' ', trim($synNode->textContent));
            if (preg_match('/\bclass\s+([A-Za-z0-9_\\\\]+)/', $text, $cm)) {
                $className = ltrim($cm[1], '\\');
                if (!isset($this->docIndex['classes'][$className])) {
                    $this->docIndex['classes'][$className] = array(
                        'name'       => $className,
                        'parent'     => null,
                        'interfaces' => array(),
                        'traits'     => array(),
                        'constants'  => array(),
                        'properties' => array(),
                        'methods'    => array(),
                    );
                }
                if (preg_match('/\bextends\s+([A-Za-z0-9_\\\\]+)/', $text, $pm)) {
                    $this->docIndex['classes'][$className]['parent'] = ltrim($pm[1], '\\');
                }
                if (preg_match('/\bimplements\s+([A-Za-z0-9_\\\\,\s]+)/', $text, $im)) {
                    foreach (explode(',', $im[1]) as $iface) {
                        $iface = trim(ltrim($iface, '\\'));
                        if ($iface !== '') {
                            $this->docIndex['classes'][$className]['interfaces'][] = $iface;
                        }
                    }
                }
            }
        }

        // Extract method / function synopsis blocks
        foreach ($xpath->query("//*[contains(concat(' ', normalize-space(@class), ' '), ' methodsynopsis ') or contains(concat(' ', normalize-space(@class), ' '), ' constructorsynopsis ')]") as $msNode) {
            $parsed = $this->parseSynopsisNode($msNode, $xpath);
            if ($parsed === null) {
                continue;
            }
            if ($parsed['class'] !== null) {
                $cName = $parsed['class'];
                if (!isset($this->docIndex['classes'][$cName])) {
                    $this->docIndex['classes'][$cName] = array(
                        'name'       => $cName,
                        'parent'     => null,
                        'interfaces' => array(),
                        'traits'     => array(),
                        'constants'  => array(),
                        'properties' => array(),
                        'methods'    => array(),
                    );
                }
                $this->docIndex['classes'][$cName]['methods'][$parsed['name']] = $parsed;
            } else {
                $this->docIndex['functions'][$parsed['name']] = $parsed;
            }
        }
    }

    private function parseSynopsisNode(DOMNode $node, DOMXPath $xpath)
    {
        $retType = '';
        $typeNodes = $xpath->query(".//*[contains(concat(' ', normalize-space(@class), ' '), ' type ') or contains(concat(' ', normalize-space(@class), ' '), ' return-type ')]", $node);
        if ($typeNodes->length > 0) {
            $retType = $this->normalizeType(trim($typeNodes->item(0)->textContent));
        }

        $nameNode = $xpath->query(".//*[contains(concat(' ', normalize-space(@class), ' '), ' methodname ')]", $node);
        if ($nameNode->length === 0) {
            return null;
        }
        $rawName = trim($nameNode->item(0)->textContent);
        $className = null;
        $methodName = $rawName;

        if (strpos($rawName, '::') !== false) {
            list($cPart, $mPart) = explode('::', $rawName, 2);
            $className = ltrim(trim($cPart), '\\');
            $methodName = trim($mPart);
        } elseif (strpos($rawName, '->') !== false) {
            list($cPart, $mPart) = explode('->', $rawName, 2);
            $className = ltrim(trim($cPart), '\\');
            $methodName = trim($mPart);
        }

        $params = array();
        foreach ($xpath->query(".//*[contains(concat(' ', normalize-space(@class), ' '), ' methodparam ')]", $node) as $paramNode) {
            $pTypeNodes = $xpath->query(".//*[contains(concat(' ', normalize-space(@class), ' '), ' type ')]", $paramNode);
            $pVarNodes  = $xpath->query(".//*[contains(concat(' ', normalize-space(@class), ' '), ' parameter ')]", $paramNode);

            $pType = $pTypeNodes->length > 0 ? $this->normalizeType(trim($pTypeNodes->item(0)->textContent)) : '';
            $pName = $pVarNodes->length > 0 ? ltrim(trim($pVarNodes->item(0)->textContent), '$&.') : '';
            if ($pName !== '') {
                $params[$pName] = $pType;
            }
        }

        return array(
            'class'       => $className,
            'name'        => $methodName,
            'return_type' => $retType,
            'params'      => $params,
        );
    }

    public function normalizeType($typeStr)
    {
        $t = trim((string)$typeStr);
        $aliases = array(
            'int'     => 'int',
            'integer' => 'int',
            'bool'    => 'bool',
            'boolean' => 'bool',
            'float'   => 'float',
            'double'  => 'float',
            'string'  => 'string',
            'array'   => 'array',
            'object'  => 'object',
            'callable'=> 'callable',
            'iterable'=> 'iterable',
            'mixed'   => 'mixed',
            'void'    => 'void',
            'never'   => 'never',
            'null'    => 'null',
            'false'   => 'false',
            'true'    => 'true',
        );
        $lower = strtolower($t);
        if (isset($aliases[$lower])) {
            return $aliases[$lower];
        }
        return ltrim($t, '\\');
    }

    /**
     * Compares live Reflection data for given classes/functions/extensions against parsed docs.
     */
    public function compare(array $classNames = array(), array $functionNames = array())
    {
        $report = array(
            'extensions_not_in_docs' => array(),
            'classes_not_in_docs'    => array(),
            'inheritance_mismatches' => array(),
            'constants_only_in_refl' => array(),
            'constants_only_in_docs' => array(),
            'properties_only_in_refl'=> array(),
            'methods_only_in_refl'   => array(),
            'methods_only_in_docs'   => array(),
            'return_type_mismatches' => array(),
            'param_type_mismatches'  => array(),
        );

        foreach (get_loaded_extensions() as $ext) {
            if (!isset($this->docIndex['extensions'][strtolower($ext)])) {
                $report['extensions_not_in_docs'][] = $ext;
            }
        }

        foreach ($classNames as $className) {
            if (!class_exists($className) && !interface_exists($className)) {
                continue;
            }
            $rc = new ReflectionClass($className);
            $docClass = isset($this->docIndex['classes'][$className]) ? $this->docIndex['classes'][$className] : null;

            if ($docClass === null) {
                $report['classes_not_in_docs'][] = $className;
                continue;
            }

            $reflParent = $rc->getParentClass() ? $rc->getParentClass()->getName() : null;
            if ($reflParent !== $docClass['parent']) {
                $report['inheritance_mismatches'][$className] = array(
                    'reflection_parent' => $reflParent,
                    'doc_parent'        => $docClass['parent'],
                );
            }

            $reflConsts = array_keys($rc->getConstants());
            $docConsts = $docClass['constants'];
            foreach (array_diff($reflConsts, $docConsts) as $c) {
                $report['constants_only_in_refl'][] = $className . '::' . $c;
            }
            foreach (array_diff($docConsts, $reflConsts) as $c) {
                $report['constants_only_in_docs'][] = $className . '::' . $c;
            }

            $reflProps = array();
            foreach ($rc->getProperties() as $prop) {
                if ($prop->getDeclaringClass()->getName() === $className) {
                    $reflProps[] = $prop->getName();
                }
            }
            foreach (array_diff($reflProps, $docClass['properties']) as $p) {
                $report['properties_only_in_refl'][] = $className . '::$' . $p;
            }

            $reflMethods = array();
            foreach ($rc->getMethods() as $mth) {
                if ($mth->getDeclaringClass()->getName() === $className) {
                    $mName = $mth->getName();
                    $reflMethods[$mName] = $mth;
                }
            }

            $docMethods = $docClass['methods'];
            foreach (array_diff(array_keys($reflMethods), array_keys($docMethods)) as $mName) {
                $report['methods_only_in_refl'][] = $className . '::' . $mName;
            }
            foreach (array_diff(array_keys($docMethods), array_keys($reflMethods)) as $mName) {
                $report['methods_only_in_docs'][] = $className . '::' . $mName;
            }

            foreach ($reflMethods as $mName => $mth) {
                if (!isset($docMethods[$mName])) {
                    continue;
                }
                $this->compareCallableSignature($className . '::' . $mName, $mth, $docMethods[$mName], $report);
            }
        }

        foreach ($functionNames as $fnName) {
            if (!function_exists($fnName) || !isset($this->docIndex['functions'][$fnName])) {
                continue;
            }
            $rf = new ReflectionFunction($fnName);
            $this->compareCallableSignature($fnName, $rf, $this->docIndex['functions'][$fnName], $report);
        }

        return $report;
    }

    private function compareCallableSignature($label, $reflector, array $docSig, array &$report)
    {
        $reflRet = '';
        if (method_exists($reflector, 'hasReturnType') && $reflector->hasReturnType()) {
            $reflRet = $this->normalizeType(compat_format_type($reflector->getReturnType()));
        }
        $docRet = isset($docSig['return_type']) ? $this->normalizeType($docSig['return_type']) : '';
        if ($reflRet !== '' && $docRet !== '' && $reflRet !== $docRet) {
            $report['return_type_mismatches'][$label] = array(
                'reflection' => $reflRet,
                'docs'       => $docRet,
            );
        }

        if (!method_exists($reflector, 'getParameters') || !isset($docSig['params'])) {
            return;
        }

        foreach ($reflector->getParameters() as $prm) {
            $pName = $prm->getName();
            if (!isset($docSig['params'][$pName]) || $docSig['params'][$pName] === '') {
                continue;
            }
            if (method_exists($prm, 'hasType') && $prm->hasType()) {
                $reflParamType = $this->normalizeType(compat_format_type($prm->getType()));
                $docParamType = $this->normalizeType($docSig['params'][$pName]);
                if ($reflParamType !== $docParamType) {
                    $report['param_type_mismatches'][$label . '($' . $pName . ')'] = array(
                        'reflection' => $reflParamType,
                        'docs'       => $docParamType,
                    );
                }
            }
        }
    }
}
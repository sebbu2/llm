<?php
require('ReflectionHelper.php');
if(!isset($action)) $action='list_ext';
if(array_key_exists('action',$_GET)) $action=$_GET['action'];
$class='';
if(array_key_exists('class',$_GET)) $class=$_GET['class'];
$ext='';
if(array_key_exists('ext',$_GET)) $ext=$_GET['ext'];

function cmp_name($ar1, $ar2) {
	return strnatcasecmp($ar1->name, $ar2->name);
}

function cmp_getname($ar1, $ar2) {
	return strnatcasecmp($ar1->getName(), $ar2->getName());
}

$exts=get_loaded_extensions();

if($action=='')
{
	echo 'action must be defined : list_proj or list_ext by default.';
}
else if($action=='list_proj')
{
	if(!isset($classes) || !is_array($classes) || !isset($functions) || !is_array($functions))
	{
		echo 'you must list the $classes and the $functions.<br/>'."\r\n";
		die();
	}
	echo '<h1>Classes</h1>'."\r\n";
	echo "\r\n";
	
	natcasesort($classes);
	foreach($classes as $class) {
		echo '<a href="?action=desc_class&class='.$class.'">'.$class.'</a><br/>'."\r\n";
	}

	echo '<h1>Functions</h1>'."\r\n";
	foreach($functions as $function) {
		$fct=new ReflectionFunction($function);
		print_function($fct);
	}
}
else if($action=='list_ext') {
	echo '<h1>Extensions</h1>'."\r\n";
	echo "\r\n";

	natcasesort($exts);
	foreach($exts as $ext) {
		echo '<a href="?action=desc_ext&ext='.$ext.'">'.$ext.'</a><br/>'."\r\n";
	}
}
elseif($action=='desc_ext'&&$ext!='') {
	$e=new ReflectionExtension($ext);
	echo '<h1>'.$e->getName().'</h1>';
	if($e->getVersion()!=NULL) echo 'Version = '.@print_value($e->getVersion());
	echo "\r\n";
	echo "\r\n";

	//$cls=$e->getClassNames();
	$cls=$e->getClasses();
	natcasesort($cls);
	//usort($cls, 'cmp_getname');
	//uasort($cls, 'cmp_getname');
	echo '<h2>Classes</h2>'."\r\n";
	foreach($cls as $cl) {
		$cln=$cl->getName();
		if($cl->isInterface()) echo 'interface ';
		if($cl->isTrait()) echo 'trait ';
		if($cl->isAbstract()) echo 'abstract ';
		if(!$cl->isInstantiable()) echo 'non-instantiable ';
		echo '<a href="?action=desc_class&class='.$cln.'">'.$cln.'</a><br/>'."\r\n";
	}
	echo "\r\n";
	
	$dps=$e->getDependencies();
	echo '<h2>Dependancies</h2>'."\r\n";
	echo '<pre>'.var_export($dps,true).'</pre>'."\r\n";
	
	$fcts=$e->getFunctions();
	natcasesort($fcts);
	//usort($fcts, 'cmp_name');
	//uasort($fcts, 'cmp_name');
	echo '<h2>Functions</h2>'."\r\n";
	foreach($fcts as $fct) {
		print_function($fct);
	}
	echo "\r\n";
	
	$cts=$e->getConstants();//NOTE : Don't sort (constants are grouped)
	echo '<h2>Constants</h2>'."\r\n";
	foreach($cts as $ct=>$vl) {
		echo $ct.' = '.print_value($vl).'<br/>'."\r\n";
	}
	echo "\r\n";
	
	$inis=$e->getINIEntries();
	echo '<h2>INI entries</h2>'."\r\n";
	foreach($inis as $ini=>$vl) {
		echo $ini.' = '.print_value($vl).'<br/>'."\r\n";
	}
	echo "\r\n";
}
elseif($action=='desc_class'&&$class!='') {
	$cl=new ReflectionClass($class);
	echo '<h2>'.$cl->getName().'</h2>'."\r\n";
	
	$ext=$cl->getExtension();
	if($ext!==NULL) {
		echo 'Defined in extension <a href="?action=desc_ext&ext='.$ext->getName().'">'.$ext->getName().'</a><br/>'."\r\n";
	}
	
	$doc=$cl->getDocComment();
	if($doc!==FALSE) echo substr_replace(array("\r\n"),array('<br/>'."\r\n"),$doc).'<br/>'."\r\n";
	
	echo '<h2>Traits</h2>'."\r\n";
	$ts=$cl->getTraits();
	foreach($ts as $t) {
		//echo $t->getName().'<br/>'."\r\n";
		echo '<a href="?action=desc_class&class='.$t->getName().'">'.$t->getName().'</a><br/>'."\r\n";
	}
	
	echo '<h2>Trait Aliases</h2>'."\r\n";
	$tas=$cl->getTraitAliases();
	foreach($tas as $ta_new => $ta_old) {
		//echo $ta_new->getName().' from '.$ta_old->getName().'<br/>'."\r\n";
		echo $ta_new->getName().' from '.'<a href="?action=desc_class&class='.$ta_old->getName().'">'.$ta_old->getName().'</a><br/>'."\r\n";
	}
	
	echo '<h2>Interfaces</h2>'."\r\n";
	$is=$cl->getInterfaces();
	foreach($is as $i) {
		//echo $i->getName().'<br/>'."\r\n";
		echo '<a href="?action=desc_class&class='.$i->getName().'">'.$i->getName().'</a><br/>'."\r\n";
	}
	
	echo '<h2>Parent classes</h2>'."\r\n";
	//$pc=$cl->getParentClass();
	$pc=$cl;
	while(($pc=$pc->getParentClass())!=NULL) {
	//do {
		echo '<a href="?action=desc_class&class='.$pc->getName().'">'.$pc->getName().'</a>, '."\r\n";
	}
	//while(($pc=$pc->getParentClass())!=NULL);
	
	$cts=$cl->getConstants();//NOTE : Don't sort (constants are grouped)
	echo '<h2>Constants</h2>'."\r\n";
	foreach($cts as $ct=>$vl) {
		echo $ct.' = '.print_value($vl).'<br/>'."\r\n";
	}
	echo "\r\n";
	
	echo '<h3>Methods</h3>'."\r\n";
	//$ct=$cl->getConstructor();//NOTE : useless
	$mths=$cl->getMethods();
	natcasesort($mths);
	//usort($mths, 'cmp_name');
	//uasort($mths, 'cmp_name');
	$mths_c=count($mths);
	$inherit=false;
	for($i=0;$i<$mths_c;++$i) {
		$mth=&$mths[$i];
		if(!$inherit && $mth->getDeclaringClass()->getName()!=$cl->getName()) {
			echo '<h3>Inherited Methods</h3>'."\r\n";
			$inherit=true;
		}
		print_class_method($mth);
	}
	
	echo '<h3>Properties</h3>'."\r\n";
	$props=$cl->getProperties();
	$props_c=count($props);
	for($i=0;$i<$props_c;++$i) {
		$prop=&$props[$i];
		print_class_properties($prop);
	}
	
	echo '<h3>Static Properties</h3>'."\r\n";
	$sprops=$cl->getStaticProperties();
	foreach($sprops as $sprop=>$sprop_v) {
		$sprop_i=new ReflectionProperty($cl->getName(), $sprop);
		print_class_properties($sprop_i);
		var_dump($sprop);
		echo '<pre>'.var_export($sprop_v,true).'</pre>'."\r\n";
	}
	
	echo '<h3>Default Properties</h3>'."\r\n";
	$dps=$cl->getDefaultProperties();
	echo '<pre>'.var_export($dps,true).'</pre>'."\r\n";
}
else {
	echo '[ERROR]';
}
?>
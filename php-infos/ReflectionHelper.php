<?php
function print_type(&$type) {
	//var_dump($type, $type->getName());
	if (!is_null($type)) {
		if ($type instanceof ReflectionNamedType) {
			echo ($type->allowsNull()?'?':'').$type->getName().' ';
		}
		else if ($type instanceof ReflectionUnionType) {
			$str='';
			foreach($type as $t) {
				$str.=($type->allowsNull()?'?':'').$type->getName().' | ';
			}
			$str=substr($str,0, -3);
			echo $str;
		}
		else if ($type instanceof ReflectionIntersectionType) {
			$str='';
			foreach($type as $t) {
				$str.=($type->allowsNull()?'?':'').$type->getName().' | ';
			}
			$str=substr($str,0, -3);
			echo $str;
		}
	}
}
function print_argument(&$prm)
{
	if($prm->isOptional()) echo '[';
	//if($prm->allowsNull()) echo 'NULL '; // NOTE : it is now handled by print_type
	//if($prm->canBePassedByValue()) echo 'BYVALUE '; // NOTE : it is the default, opposite is isPassedByReference
	//$type = $prm->getClass(); // NOTE : it has now merged into getType
	/*if(!is_null($type)) echo $c->name.' ';
	else if(method_exists($prm, 'hasType') && $prm->hasType()) echo $prm->getType().' ';
	else if($prm->isArray()) echo 'array ';// else echo 'string '; //*/ // NOTE : it is now merged into getType
	$type=$prm->getType();
	print_type($type);
	if($prm->isPassedByReference()) echo '&';
	echo '$'.$prm->name;//.' ';
	if($prm->isOptional()) {
		if($prm->isDefaultValueAvailable()) {
			$value=$prm->getDefaultValue();
			if(is_array($value)) {
				echo '=array(';
				foreach($value as $key2=>$value2) {
					echo $key2.' => '.print_value($value2).', ';
				}
				echo ')';
			}
			else {
				echo '='.print_value($value, true);
			}
		}
		echo ']';
	}
}

function print_value(&$val) {
		if(!is_null($val)) return var_export($val, true);
		else return 'null';
}

function print_function(&$fct)
{
	if(method_exists($fct, 'hasReturnType') && $fct->hasReturnType()) echo $fct->getReturnType().' ';
	echo $fct->name.'(';
	//var_dump($fct->getNumberOfRequiredParameters(),$fct->getNumberOfParameters());
	$prms=$fct->getParameters();
	$prms_c=count($prms);
	for($i=0;$i<$prms_c;++$i) {
		$prm=&$prms[$i];

		print_argument($prm);

		if($i+1<$prms_c) echo ', ';
	}
	echo ')<br/>'."\r\n";
}

function print_class_method(&$mth)
{
	if($mth->isAbstract()) echo 'abstract ';
	//if($mth->isConstructor()) echo 'constr ';
	//if($mth->isDestructor()) echo 'destr ';
	if($mth->isFinal()) echo 'final ';
	if($mth->isPrivate()) echo 'private ';
	if($mth->isProtected()) echo 'protected ';
	if($mth->isPublic()) echo 'public ';
	if($mth->isStatic()) echo 'static ';
	//var_dump($mth, $mth->getReturnType());
	if(method_exists($mth, 'hasReturnType') && $mth->hasReturnType()) {
		$type=$mth->getReturnType();
		print_type($type);
	}
	echo $mth->name.'(';
	$prms=$mth->getParameters();
	$prms_c=count($prms);
	for($j=0;$j<$prms_c;++$j) {
		$prm=&$prms[$j];

		print_argument($prm);

		if($j+1<$prms_c) echo ', ';
	}
	echo ')<br/>'."\r\n";
}

function print_class_properties(&$prop)
{
	$prop->setAccessible(true);
	if($prop->isPrivate()) echo 'private ';
	if($prop->isProtected()) echo 'protected ';
	if($prop->isPublic()) echo 'public ';
	if($prop->isStatic()) echo 'static ';
	echo $prop->name;
	if($prop->isStatic()) echo ' = '.($prop->isDefault()?'<span style="text-color: green">':'<span style="text-color: red">').var_export($prop->getValue(), true).'</span>';
	echo '<br/>'."\r\n";
}

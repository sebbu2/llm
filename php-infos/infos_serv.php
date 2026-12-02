<!DOCTYPE html5>
<html lang="fr">
<head>
<meta http-equiv="Content-Type" content="text/html; charset=UTF-8" />
<title>INFOS</title>
<link rel="stylesheet" type="text/css" href="/error.css" />
</head>
<body>

<table>
	<tr>
		<td>Apache version</td>
		<td><?php if(function_exists('apache_get_version')) echo apache_get_version(); else echo $_SERVER['SERVER_SOFTWARE']; ?></td>
	</tr>
	<tr>
		<td>Apache modules</td>
		<td><?php echo implode(', ',apache_get_modules()); ?></td>
	</tr>
	<tr>
		<td>Headers</td>
		<td><?php echo urldecode(http_build_query(apache_request_headers(), NULL, '<br/>')); ?></td>
	</tr>
	<tr>
		<td>Response</td>
		<td><?php
echo implode('<br/>',headers_list());
//echo urldecode(http_build_query(apache_response_headers(), NULL, '<br/>'));
?></td>
	</tr>
</table>

</body>
</html>
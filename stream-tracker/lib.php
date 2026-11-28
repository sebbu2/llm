<?php
declare(strict_types=1);

function cfg(): array {
    static $c;
    if ($c === null) {
        $path = __DIR__ . '/config.php';
        if (!is_file($path)) throw new RuntimeException('Missing config.php');
        $c = require $path;
        if (!empty($c['auth_bootstrap']) && is_file($c['auth_bootstrap'])) require_once $c['auth_bootstrap'];
    }
    return $c;
}

function storage_path(string $name): string {
    $dir = cfg()['storage_dir'];
    if (!is_dir($dir) && !mkdir($dir, 0700, true) && !is_dir($dir)) {
        throw new RuntimeException('Cannot create storage directory');
    }
    return rtrim($dir, DIRECTORY_SEPARATOR) . DIRECTORY_SEPARATOR . $name;
}

function json_response(array $data, int $status = 200): never {
    http_response_code($status);
    header('Content-Type: application/json; charset=utf-8');
    header('Cache-Control: no-store');
    echo json_encode($data, JSON_UNESCAPED_SLASHES | JSON_UNESCAPED_UNICODE);
    exit;
}

function require_auth(): array { return authenticated_installation(); }

function extract_url(string $input): string {
    $input = trim($input);
    if (preg_match('~https?://[^\s<>"\']+~i', $input, $m)) {
        return rtrim($m[0], ".,);]}>");
    }
    return $input;
}

function parse_stream_url(string $raw): array {
    $url = extract_url($raw);
    if (!filter_var($url, FILTER_VALIDATE_URL)) throw new InvalidArgumentException('A valid stream URL is required');
    $p = parse_url($url);
    $host = strtolower($p['host'] ?? '');
    $path = trim($p['path'] ?? '', '/');
    $parts = $path === '' ? [] : explode('/', $path);
    $query = [];
    parse_str($p['query'] ?? '', $query);

    $aliases = [
        'twitch.tv' => 'twitch', 'www.twitch.tv' => 'twitch', 'm.twitch.tv' => 'twitch',
        'kick.com' => 'kick', 'www.kick.com' => 'kick',
        'goodgame.ru' => 'goodgame', 'www.goodgame.ru' => 'goodgame',
        'youtube.com' => 'youtube', 'www.youtube.com' => 'youtube', 'm.youtube.com' => 'youtube',
        'youtu.be' => 'youtube'
    ];
    if (!isset($aliases[$host])) throw new InvalidArgumentException('Unsupported platform host: ' . $host);
    $platform = $aliases[$host];
    $channel = null; $video = null; $kind = 'unknown';

    if ($platform === 'twitch' || $platform === 'kick') {
        $channel = $parts[0] ?? null;
        $kind = 'channel';
    } elseif ($platform === 'goodgame') {
        if (($parts[0] ?? '') === 'channel') $channel = $parts[1] ?? null;
        else $channel = $parts[0] ?? null;
        $kind = 'channel';
    } elseif ($platform === 'youtube') {
        if ($host === 'youtu.be') $video = $parts[0] ?? null;
        elseif (isset($query['v'])) $video = (string)$query['v'];
        elseif (in_array($parts[0] ?? '', ['live', 'shorts', 'embed'], true)) $video = $parts[1] ?? null;
        if ($video) $kind = 'video';
        elseif (isset($parts[0]) && str_starts_with($parts[0], '@')) {
            $channel = $parts[0]; $kind = 'channel';
        } elseif (($parts[0] ?? '') === 'channel') {
            $channel = $parts[1] ?? null; $kind = 'channel';
        } else {
            $channel = $parts[0] ?? null; $kind = 'channel';
        }
    }

    if ($channel === '' || $video === '') throw new InvalidArgumentException('Could not identify channel/video in URL');
    return [
        'url' => $url, 'platform' => $platform, 'kind' => $kind,
        'channel' => $channel, 'video_id' => $video
    ];
}

function http_get(string $url, array $headers = []): ?array {
    $ch = curl_init($url);
    curl_setopt_array($ch, [
        CURLOPT_RETURNTRANSFER => true,
        CURLOPT_FOLLOWLOCATION => false, // avoid redirect-based SSRF
        CURLOPT_CONNECTTIMEOUT => 4,
        CURLOPT_TIMEOUT => (int)(cfg()['http_timeout'] ?? 8),
        CURLOPT_HTTPHEADER => $headers,
        CURLOPT_USERAGENT => 'PersonalStreamTracker/1.0 (+your-site)',
        CURLOPT_SSL_VERIFYPEER => true,
        CURLOPT_SSL_VERIFYHOST => 2,
    ]);
    $body = curl_exec($ch);
    $status = (int)curl_getinfo($ch, CURLINFO_HTTP_CODE);
    curl_close($ch);
    if (!is_string($body) || $status < 200 || $status >= 300) return null;
    return ['body' => $body, 'status' => $status];
}

function http_post_form(string $url, array $fields): ?array {
    $ch = curl_init($url);
    curl_setopt_array($ch, [
        CURLOPT_RETURNTRANSFER => true, CURLOPT_POST => true,
        CURLOPT_POSTFIELDS => http_build_query($fields),
        CURLOPT_CONNECTTIMEOUT => 4, CURLOPT_TIMEOUT => (int)(cfg()['http_timeout'] ?? 8),
        CURLOPT_HTTPHEADER => ['Content-Type: application/x-www-form-urlencoded'],
    ]);
    $body = curl_exec($ch); $status = (int)curl_getinfo($ch, CURLINFO_HTTP_CODE); curl_close($ch);
    if (!is_string($body) || $status < 200 || $status >= 300) return null;
    return json_decode($body, true);
}

function twitch_token(): ?string {
    $c = cfg();
    if (empty($c['twitch_client_id']) || empty($c['twitch_client_secret'])) return null;
    $cacheFile = storage_path('twitch-token.json');
    if (is_file($cacheFile)) {
        $cache = json_decode((string)file_get_contents($cacheFile), true);
        if (!empty($cache['access_token']) && ($cache['expires_at'] ?? 0) > time() + 60) return $cache['access_token'];
    }
    $token = http_post_form('https://id.twitch.tv/oauth2/token', [
        'client_id' => $c['twitch_client_id'],
        'client_secret' => $c['twitch_client_secret'],
        'grant_type' => 'client_credentials'
    ]);
    if (empty($token['access_token'])) return null;
    file_put_contents($cacheFile, json_encode([
        'access_token' => $token['access_token'],
        'expires_at' => time() + (int)($token['expires_in'] ?? 3600)
    ]), LOCK_EX);
    return $token['access_token'];
}

function twitch_metadata(array $s): ?array {
    if ($s['platform'] !== 'twitch' || empty($s['channel'])) return null;
    $token = twitch_token(); if (!$token) return null;
    $c = cfg();
    $url = 'https://api.twitch.tv/helix/streams?user_login=' . rawurlencode($s['channel']);
    $r = http_get($url, [
        'Client-Id: ' . $c['twitch_client_id'],
        'Authorization: Bearer ' . $token
    ]);
    $j = $r ? json_decode($r['body'], true) : null;
    $stream = $j['data'][0] ?? null;
    if (!$stream) return ['is_live' => false, 'channel' => $s['channel'], 'source' => 'twitch_helix'];
    $thumb = str_replace(['{width}', '{height}'], ['640', '360'], $stream['thumbnail_url'] ?? '');
    return [
        'is_live' => true, 'channel' => $stream['user_name'] ?? $s['channel'],
        'title' => $stream['title'] ?? null, 'category' => $stream['game_name'] ?? null,
        'viewer_count' => $stream['viewer_count'] ?? null, 'thumbnail' => $thumb ?: null,
        'started_at' => $stream['started_at'] ?? null, 'source' => 'twitch_helix'
    ];
}

function youtube_metadata(array $s): ?array {
    if ($s['platform'] !== 'youtube' || empty($s['video_id']) || empty(cfg()['youtube_api_key'])) return null;
    $url = 'https://www.googleapis.com/youtube/v3/videos?part=snippet%2CliveStreamingDetails&id=' .
        rawurlencode($s['video_id']) . '&key=' . rawurlencode(cfg()['youtube_api_key']);
    $r = http_get($url); $j = $r ? json_decode($r['body'], true) : null;
    $v = $j['items'][0] ?? null;
    if (!$v) return null;
    $sn = $v['snippet'] ?? [];
    $thumbs = $sn['thumbnails'] ?? [];
    $thumb = $thumbs['maxres']['url'] ?? $thumbs['high']['url'] ?? $thumbs['medium']['url'] ?? null;
    $live = ($sn['liveBroadcastContent'] ?? 'none') === 'live';
    return [
        'is_live' => $live, 'channel' => $sn['channelTitle'] ?? null,
        'channel_id' => $sn['channelId'] ?? null, 'title' => $sn['title'] ?? null,
        'thumbnail' => $thumb, 'published_at' => $sn['publishedAt'] ?? null,
        'source' => 'youtube_data_api'
    ];
}

function kick_metadata(array $s): ?array {
    if ($s['platform'] !== 'kick' || empty($s['channel']) || empty(cfg()['kick_access_token'])) return null;
    // Kick's official public API. API availability and required scopes can evolve.
    $url = 'https://api.kick.com/public/v1/channels?slug=' . rawurlencode($s['channel']);
    $r = http_get($url, ['Authorization: Bearer ' . cfg()['kick_access_token']]);
    $j = $r ? json_decode($r['body'], true) : null;
    $ch = $j['data'][0] ?? null;
    if (!$ch) return null;
    return [
        'channel' => $ch['slug'] ?? $s['channel'],
        'title' => $ch['stream_title'] ?? $ch['title'] ?? null,
        'category' => $ch['category']['name'] ?? null,
        'thumbnail' => $ch['stream']['thumbnail'] ?? $ch['banner_picture'] ?? null,
        'is_live' => $ch['stream']['is_live'] ?? null,
        'source' => 'kick_public_api'
    ];
}

function page_metadata(string $url): array {
    $r = http_get($url);
    if (!$r) return [];
    $html = $r['body'];
    $out = [];
    if (preg_match_all('~<meta\s+(?:property|name)=["\'](og:title|og:description|og:image|twitter:title|twitter:description|twitter:image)["\']\s+content=["\']([^"\']*)["\']~i', $html, $m, PREG_SET_ORDER)) {
        foreach ($m as $tag) $out[$tag[1]] = html_entity_decode($tag[2], ENT_QUOTES | ENT_HTML5, 'UTF-8');
    }
    // Also handle content-before-property ordering.
    if (preg_match_all('~<meta\s+[^>]*content=["\']([^"\']*)["\'][^>]*(?:property|name)=["\'](og:title|og:description|og:image|twitter:title|twitter:description|twitter:image)["\'][^>]*>~i', $html, $m, PREG_SET_ORDER)) {
        foreach ($m as $tag) $out[$tag[2]] = html_entity_decode($tag[1], ENT_QUOTES | ENT_HTML5, 'UTF-8');
    }
    $title = $out['og:title'] ?? $out['twitter:title'] ?? null;
    $description = $out['og:description'] ?? $out['twitter:description'] ?? null;
    $image = $out['og:image'] ?? $out['twitter:image'] ?? null;
    return array_filter([
        'title' => $title, 'description' => $description,
        'thumbnail' => $image, 'source' => 'page_metadata'
    ], fn($v) => $v !== null && $v !== '');
}

function enrich_stream(array $s): array {
    $meta = null;
    if ($s['platform'] === 'twitch') $meta = twitch_metadata($s);
    if ($s['platform'] === 'youtube') $meta = youtube_metadata($s);
    if ($s['platform'] === 'kick') $meta = kick_metadata($s);

    // Page Open Graph/Twitter metadata fills gaps and is the primary fallback for GoodGame.
    $fallback = page_metadata($s['url']);
    $meta = array_merge($fallback, $meta ?? []);
    $meta['metadata_sources'] = array_values(array_unique(array_filter([
        $meta['source'] ?? null, $fallback ? 'page_metadata' : null
    ])));
    return array_merge($s, $meta);
}

function read_current(): ?array {
    $p = storage_path('current.json');
    if (!is_file($p)) return null;
    $v = json_decode((string)file_get_contents($p), true);
    return is_array($v) ? $v : null;
}

function write_current(array $record): void {
    $path = storage_path('current.json');
    $tmp = $path . '.tmp';
    file_put_contents($tmp, json_encode($record, JSON_PRETTY_PRINT | JSON_UNESCAPED_SLASHES | JSON_UNESCAPED_UNICODE), LOCK_EX);
    rename($tmp, $path);
}

function append_history(array $record): void {
    $path = storage_path('history.jsonl');
    $fp = fopen($path, 'ab');
    if (!$fp) throw new RuntimeException('Cannot open history file');
    flock($fp, LOCK_EX);
    fwrite($fp, json_encode($record, JSON_UNESCAPED_SLASHES | JSON_UNESCAPED_UNICODE) . "\n");
    fflush($fp); flock($fp, LOCK_UN); fclose($fp);
    $limit = max(1, (int)(cfg()['history_limit'] ?? 500));
    $lines = file($path, FILE_IGNORE_NEW_LINES | FILE_SKIP_EMPTY_LINES) ?: [];
    if (count($lines) > $limit) {
        file_put_contents($path, implode("\n", array_slice($lines, -$limit)) . "\n", LOCK_EX);
    }
}

function current_user_id(): ?string {
    $resolver = cfg()['user_id_resolver'] ?? null;
    if (is_callable($resolver)) $id = $resolver();
    elseif (function_exists('stream_tracker_current_user_id')) $id = stream_tracker_current_user_id();
    else $id = null;
    return ($id === null || $id === '') ? null : (string)$id;
}
function require_session_user(): string {
    $id = current_user_id();
    if ($id === null) json_response(['ok'=>false,'error'=>'Login required'],401);
    return $id;
}
function read_json_file(string $path, array $default = []): array {
    if (!is_file($path)) return $default;
    $v=json_decode((string)file_get_contents($path),true); return is_array($v)?$v:$default;
}
function write_json_file(string $path,array $data): void {
    $dir=dirname($path); if(!is_dir($dir)&&!mkdir($dir,0700,true)&&!is_dir($dir)) throw new RuntimeException('Cannot create storage directory');
    $tmp=$path.'.'.bin2hex(random_bytes(4)).'.tmp'; file_put_contents($tmp,json_encode($data,JSON_PRETTY_PRINT|JSON_UNESCAPED_SLASHES|JSON_UNESCAPED_UNICODE),LOCK_EX); @chmod($tmp,0600); rename($tmp,$path);
}
function user_storage_dir(string $userId): string {
    $dir=storage_path('users/'.hash('sha256',$userId)); if(!is_dir($dir)&&!mkdir($dir,0700,true)&&!is_dir($dir)) throw new RuntimeException('Cannot create user storage'); return $dir;
}
function installations_path(): string { return storage_path('installations.json'); }
function load_installations(): array { return read_json_file(installations_path(),[]); }
function save_installations(array $items): void { write_json_file(installations_path(),$items); }
function bearer_token(): string {
    $h=$_SERVER['HTTP_AUTHORIZATION']??''; if(!$h&&function_exists('getallheaders')){$headers=getallheaders();$h=$headers['Authorization']??$headers['authorization']??'';}
    return preg_match('/^Bearer\s+(.+)$/i',trim($h),$m)?trim($m[1]):'';
}
function authenticated_installation(): array {
    $token=bearer_token(); if($token==='') json_response(['ok'=>false,'error'=>'Unauthorized'],401);
    $hash=hash('sha256',$token); $items=load_installations(); $found=null;
    foreach($items as &$item){if(empty($item['revoked_at'])&&isset($item['token_hash'])&&hash_equals($item['token_hash'],$hash)){$item['last_used_at']=date(DATE_ATOM);$found=$item;break;}} unset($item);
    if($found){save_installations($items);return $found;}
    $legacy=(string)(cfg()['api_token']??''); if($legacy!==''&&hash_equals($legacy,$token)) return ['user_id'=>'legacy','installation_id'=>'legacy','automation_app'=>'legacy'];
    json_response(['ok'=>false,'error'=>'Invalid or revoked token'],401);
}
function current_path_for_user(string $uid): string { return user_storage_dir($uid).'/current.json'; }
function history_path_for_user(string $uid): string { return user_storage_dir($uid).'/history.jsonl'; }
function write_user_current(string $uid,array $record): void { write_json_file(current_path_for_user($uid),$record); }
function read_user_current(string $uid): ?array { $v=read_json_file(current_path_for_user($uid),[]);return $v?:null; }
function append_user_history(string $uid,array $record): void {
    $path=history_path_for_user($uid);$fp=fopen($path,'ab');if(!$fp)throw new RuntimeException('Cannot open user history');flock($fp,LOCK_EX);fwrite($fp,json_encode($record,JSON_UNESCAPED_SLASHES|JSON_UNESCAPED_UNICODE)."\n");fflush($fp);flock($fp,LOCK_UN);fclose($fp);
    $limit=max(1,(int)(cfg()['history_limit']??500));$lines=file($path,FILE_IGNORE_NEW_LINES|FILE_SKIP_EMPTY_LINES)?:[];if(count($lines)>$limit){$kept=array_slice($lines,-$limit);file_put_contents($path,implode("\n",$kept)."\n",LOCK_EX);}
}

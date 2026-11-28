<?php
// Copy to config.php and fill in secrets. Keep this file OUTSIDE the public web root.
return [
    'api_token' => 'REPLACE_WITH_A_LONG_RANDOM_SECRET',
    'storage_dir' => __DIR__ . '/storage',

    // Optional official API credentials:
    'twitch_client_id' => '',
    'twitch_client_secret' => '',
    'youtube_api_key' => '',

    // Optional Kick OAuth app access token. Leave empty to use page metadata fallback.
    'kick_access_token' => '',

    'http_timeout' => 8,
    'history_limit' => 500,
];

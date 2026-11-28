<?php
// Copy to config.php and fill in secrets. Keep this file OUTSIDE the public web root.
return [
    // Legacy shared token is retained only for migration. Prefer per-installation tokens.
    'api_token' => '',
    // Optional file that starts your existing application's session/auth bootstrap.
    // Example: __DIR__ . '/../your-app-auth-bootstrap.php'
    'auth_bootstrap' => '',
    // Must return the authenticated user's stable ID, or null if not logged in.
    // Define stream_tracker_current_user_id() in your auth bootstrap.
    'user_id_resolver' => null,
    // Public HTTPS base URL, e.g. https://tracker.example.com
    'base_url' => 'https://YOUR-DOMAIN',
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

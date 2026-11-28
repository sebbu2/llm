# Personal Stream Tracker (PHP + iOS Shortcuts)

Tracks streams shared from Twitch, Kick, GoodGame and YouTube. It does **not** silently detect playback; iOS Share Sheet is the user action that tells the server which URL you selected.

## Requirements
- PHP 8.1+
- PHP cURL extension enabled
- HTTPS hosting recommended
- Writable private storage directory

## Install
1. Upload this project.
2. Set your web server document root to `stream-tracker/public/`. Keep `config.php`, `lib.php` and `storage/` outside the public document root.
3. Copy `config.example.php` to `config.php`.
4. Set a long random `api_token` (for example, generate one with `php -r "echo bin2hex(random_bytes(32)), PHP_EOL;"`).
5. Make `storage/` writable by the PHP process, ideally mode 0700.
6. Optional APIs:
   - Twitch: register an app in the Twitch developer console and fill `twitch_client_id` and `twitch_client_secret`.
   - YouTube: create a YouTube Data API v3 key and fill `youtube_api_key`.
   - Kick: configure an OAuth app and provide a valid access token in `kick_access_token` if your app is authorized for the public channel endpoint.
   - GoodGame currently uses public page Open Graph/Twitter metadata fallback; there is no GoodGame API adapter enabled in this starter.
7. Visit `/` to see the dashboard.

## iOS Shortcut: "Send Current Stream"
Create a shortcut with these settings:
1. Shortcut details → enable **Show in Share Sheet**.
2. Accept **URLs** (optionally Text too).
3. Add **Get Contents of URL**:
   - URL: `https://YOUR-DOMAIN/api/update.php`
   - Method: `POST`
   - Headers: `Authorization` = `Bearer YOUR_API_TOKEN`
   - Request Body: `JSON`
   - Add field `url` (Text) and set its value to the **Shortcut Input** magic variable.
4. Optional: add **Show Notification** with text `Stream saved`.

If the app shares a rich text item rather than a URL, add **Get URLs from Input** before the network action and pass the first URL. The endpoint also attempts to extract the first URL from text.

## Optional "Stop Watching" Shortcut
Use **Get Contents of URL**:
- URL: `https://YOUR-DOMAIN/api/stop.php`
- Method: POST
- Header `Authorization`: `Bearer YOUR_API_TOKEN`
- Request Body: JSON (empty object `{}`)

## API
- `POST /api/update.php` — authenticated JSON `{ "url": "https://..." }`
- `GET /api/current.php` — current record
- `GET /api/history.php` — newest-first history
- `POST /api/stop.php` — authenticated stop marker

## Metadata behavior
- Twitch: official Helix API when credentials are configured; otherwise page metadata fallback.
- YouTube video URLs: official YouTube Data API when a key is configured; otherwise page metadata fallback.
- Kick: official public API adapter when an access token is configured; otherwise page metadata fallback.
- GoodGame: public page metadata fallback.
- Public-page metadata is best-effort. Platforms may block server requests, omit Open Graph tags, or change their markup. A URL is still recorded even when metadata cannot be fetched.

## Important security notes
- Keep `config.php` and `storage/` outside the public document root.
- Use HTTPS. Do not put platform client secrets in the Shortcut; only the endpoint token is sent.
- The endpoint accepts only the four supported platform hosts and does not follow HTTP redirects when fetching metadata.
- The API token is a shared secret. Rotate it if exposed. Consider adding rate limiting and IP restrictions if this is exposed publicly.
- The current record is the most recently shared URL, not proof that playback is active. Use the Stop shortcut when you finish watching.


## Per-user device tokens and Android installation groundwork

This update replaces the shared-token-only flow with per-installation bearer tokens. Each token is stored as a SHA-256 hash in `storage/installations.json`; the plaintext token is returned once by `POST /api/installations/create.php`. `update.php` and `stop.php` resolve the owner from the bearer token. Current/history endpoints are scoped to the authenticated browser session.

### Connect your existing login system

This starter does not know your account framework, so connect it explicitly in `config.php`:

```php
return [
    // ...the other settings...
    'auth_bootstrap' => __DIR__ . '/../your-existing-auth-bootstrap.php',
    'user_id_resolver' => function (): ?string {
        // Replace with your existing authenticated session's stable user ID.
        return isset($_SESSION['user_id']) ? (string) $_SESSION['user_id'] : null;
    },
];
```

Your bootstrap must start/resume the session and define `$_SESSION['user_id']` (or configure a resolver that returns your own user ID). Do not use an email address if you have a stable numeric/UUID account ID.

### Android automation formats

The installation-token lifecycle and account-scoped API are implemented. App-specific import packages are intentionally not represented as finished imports in this starter: each app has its own versioned schema and should be validated using an export from the target app before production rollout.

- HTTP Shortcuts supports importing shortcuts and variables from ZIP/JSON and supports receiving text through the Android share dialog. Create a sample shortcut in the installed app and export it to obtain a version-matched template; its global variable must have “Allow Receiving Value from Share Dialog” enabled and be set to receive text or both title and text.
- Automate supports the `Content shared` block and `HTTP request` block. Its `.flo` package should be exported from the app after building the flow once.
- Tasker supports `Received Share` events and `.prj.xml` project imports. Export a minimal project from the target Tasker version to use as the schema template.
- MacroDroid provides its Macro Builder service and generated share links. Its current schema must be obtained and validated against the installed MacroDroid version.

The generated request must be:

```http
POST /api/update.php
Authorization: Bearer DEVICE_TOKEN
Content-Type: application/json
```

```json
{"url":"<shared URL or text>","text":"<optional original shared text>"}
```

### Important
- Configure `base_url` in `config.php`.
- Put `config.php`, `lib.php` and `storage/` outside the public document root.
- The `install.php` page requires an authenticated session.
- Protect installation creation with CSRF protection if your application does not already enforce same-origin POST requests.
- Existing single global `current.json` and `history.jsonl` files are not migrated automatically. New records are stored per user under `storage/users/<sha256-user-id>/`.

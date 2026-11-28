<?php
declare(strict_types=1);
require dirname(__DIR__) . '/lib.php';
require_session_user();
?>
<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Currently watching</title>
<style>
body{font:16px system-ui,sans-serif;max-width:850px;margin:40px auto;padding:0 18px;background:#10131a;color:#eef2f7}
.card{background:#1b2230;border:1px solid #30394b;border-radius:16px;padding:22px;margin:16px 0}
img{max-width:100%;border-radius:10px}a{color:#8fc5ff}.muted{color:#aab5c5}.pill{display:inline-block;background:#2b3850;border-radius:20px;padding:4px 10px;font-size:13px}
</style>
</head>
<body>
<h1>Currently watching</h1>
<div id="current" class="card">Loading…</div>
<h2>Recently shared</h2><div id="history"></div>
<script>
const esc = s => String(s ?? '').replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
async function refresh(){
  const [a,b] = await Promise.all([
    fetch('api/current.php',{cache:'no-store'}).then(r=>r.json()),
    fetch('api/history.php',{cache:'no-store'}).then(r=>r.json())
  ]);
  const s=a.stream;
  document.querySelector('#current').innerHTML = !s || s.status==='stopped'
    ? '<p class="muted">Nothing currently marked as watching.</p>'
    : `<span class="pill">${esc(s.platform)}</span><h2>${esc(s.title || s.channel || s.video_id || 'Shared stream')}</h2>
       ${s.thumbnail ? `<p><img src="${esc(s.thumbnail)}" alt=""></p>`:''}
       <p>${esc(s.channel || '')} ${s.category ? '· '+esc(s.category):''}</p>
       <p><a href="${esc(s.url)}" target="_blank" rel="noopener">Open stream</a></p>
       <p class="muted">Shared ${esc(s.shared_at || '')}</p>`;
  document.querySelector('#history').innerHTML=(b.history||[]).slice(0,30).map(x=>
    `<div class="card"><span class="pill">${esc(x.platform || '')}</span> <a href="${esc(x.url || '#')}" target="_blank" rel="noopener">${esc(x.title || x.channel || x.url || 'Stream')}</a><div class="muted">${esc(x.shared_at || x.stopped_at || '')}</div></div>`
  ).join('') || '<p class="muted">No history yet.</p>';
}
refresh(); setInterval(refresh,10000);
</script>
</body></html>

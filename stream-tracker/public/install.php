<?php
declare(strict_types=1);
require dirname(__DIR__) . '/lib.php';
require_session_user();
?><!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Install stream sharing</title>
<style>
body{font:16px system-ui;max-width:760px;margin:36px auto;padding:0 18px;background:#10131a;color:#eef2f7}
.card{background:#1b2230;border:1px solid #30394b;border-radius:14px;padding:18px;margin:14px 0}
button{padding:10px 14px;border:0;border-radius:8px;background:#1677df;color:white;font-weight:600}
small,.muted{color:#aab5c5}pre{white-space:pre-wrap;overflow-wrap:anywhere;background:#0c1119;padding:12px;border-radius:8px}
</style><body><h1>Install stream-sharing automation</h1>
<p class="muted">Create a separate device token for each automation. Your login session associates it with your account.</p>
<div class="card"><h2>Choose an app</h2>
<select id="app"><option value="http-shortcuts">HTTP Shortcuts (recommended)</option><option value="macrodroid">MacroDroid</option><option value="automate">Automate</option><option value="tasker">Tasker</option></select>
<button id="create">Create device token</button><p id="status" role="status"></p><pre id="details" hidden></pre>
<h2>Your installations</h2><div id="installations" class="muted">Loading…</div><p class="muted">The token endpoint is implemented. The app-specific import package still needs validation against a real export from each target app; this page deliberately does not claim that a token alone installs an automation.</p></div>
<script>
document.querySelector('#create').addEventListener('click',async()=>{
 const status=document.querySelector('#status'), box=document.querySelector('#details');
 status.textContent='Creating...'; box.hidden=true;
 try{
  const r=await fetch('api/installations/create.php',{method:'POST',credentials:'same-origin',headers:{'Content-Type':'application/json'},body:JSON.stringify({app:document.querySelector('#app').value})});
  const j=await r.json(); if(!r.ok) throw new Error(j.error||'Request failed');
  box.textContent='Installation ID: '+j.installation_id+'\\nBearer token (copy it now): '+j.token+'\\nEndpoint: '+j.endpoint;
  box.hidden=false; status.textContent='Token created. Store it in the imported automation; it cannot be retrieved again.';
 }catch(e){status.textContent=e.message;}
});

async function loadInstallations(){
 const host=document.querySelector('#installations');
 try{
  const r=await fetch('api/installations/list.php',{credentials:'same-origin'}),j=await r.json();
  host.innerHTML=(j.installations||[]).map(x=>`<div class="card"><strong>${x.automation_app}</strong> · ${x.installation_id}<br><small>Created ${x.created_at} · Last used ${x.last_used_at||'Never'} · ${x.revoked_at?'Revoked':'Active'}</small>${x.revoked_at?'':`<p><button data-revoke="${x.installation_id}">Revoke</button></p>`}</div>`).join('')||'No installations yet.';
  host.querySelectorAll('[data-revoke]').forEach(b=>b.addEventListener('click',async()=>{
   if(!confirm('Revoke this installation token?')) return;
   const rr=await fetch('api/installations/revoke.php',{method:'POST',credentials:'same-origin',headers:{'Content-Type':'application/json'},body:JSON.stringify({installation_id:b.dataset.revoke})});
   const jj=await rr.json(); if(!rr.ok) alert(jj.error||'Could not revoke'); loadInstallations();
  }));
 }catch(e){host.textContent='Could not load installations.';}
}
loadInstallations();
</script></body></html>

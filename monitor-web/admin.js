'use strict';
const $=selector=>document.querySelector(selector);
let adminToken='', selectedId='', displayedId='', loadingId='', selectionGeneration=0;
let sessionsSignature='', refreshing=false,channelNames={};
function channelLabel(id){const code=id<24?`CH ${String(id+1).padStart(2,'0')}`:id===24?'DIGI L':'DIGI R';const name=(channelNames[id]||'').trim();return name&&name.replace(/\s/g,'').toLowerCase()!==code.replace(/\s/g,'').toLowerCase()?`${code} · ${name}`:code;}
try{selectedId=sessionStorage.getItem('axios-selected-access')||'';}catch{}
for(let id=0;id<26;id++){
 const option=document.createElement('option');option.value=id;
 option.textContent=id<24?`CH ${String(id+1).padStart(2,'0')}`:id===24?'DIGI L':'DIGI R';
 $('#own-channel').append(option);
}
function rememberSelection(){try{sessionStorage.setItem('axios-selected-access',selectedId);}catch{}}
function clearDetails(){
 selectionGeneration++;displayedId='';loadingId='';
 $('#invite-result').hidden=true;$('#invite-link').value='';
 $('#invite-qr').removeAttribute('src');$('#open-invite').removeAttribute('href');
}
function markSelected(){
 for(const row of document.querySelectorAll('.session-row')){
  const selected=row.dataset.id===selectedId;
  row.classList.toggle('selected',selected);
  row.querySelector('.session-select').setAttribute('aria-pressed',String(selected));
 }
}
function showInvite(invite){
 $('#invite-title').textContent=`${invite.name} · AUX ${invite.aux}`;
 $('#invite-link').value=invite.link;$('#open-invite').href=invite.link;
 const qr=qrcode(0,'M');qr.addData(invite.link);qr.make();
 const image=$('#invite-qr');image.src=qr.createDataURL(6,24);
 image.alt=`QR code do acesso de ${invite.name} ao AUX ${invite.aux}`;
 $('#invite-result').hidden=false;displayedId=invite.id;
}
async function request(path,body){
 const response=await fetch(path,{method:'POST',headers:{'Content-Type':'application/json','X-Axios-Token':adminToken},body:JSON.stringify(body),signal:AbortSignal.timeout(5000)});
 const result=await response.json();if(!response.ok)throw new Error(result.error||'Não foi possível concluir');return result;
}
async function selectAccess(id){
 selectedId=id;rememberSelection();clearDetails();markSelected();
 loadingId=id;const generation=selectionGeneration;
 $('#admin-status').textContent='Carregando link e QR code…';
 try{
  const response=await fetch('/api/admin/invite?id='+encodeURIComponent(id),{headers:{'X-Axios-Token':adminToken},cache:'no-store',signal:AbortSignal.timeout(4000)});
  const invite=await response.json();if(!response.ok)throw new Error(invite.error||'Acesso indisponível');
  if(selectedId!==id||generation!==selectionGeneration)return;
  showInvite(invite);$('#admin-status').textContent='Link e QR code prontos para compartilhar.';
 }catch(error){if(selectedId===id&&generation===selectionGeneration){clearDetails();$('#admin-status').textContent=error.message;}}
 finally{if(loadingId===id)loadingId='';}
}
function renderSessions(active){
 const signature=JSON.stringify([active,channelNames]);
 if(signature===sessionsSignature){markSelected();return;}
 sessionsSignature=signature;$('#sessions').replaceChildren();
 for(const session of active){
  const row=document.createElement('article');row.className='session-row';row.dataset.id=session.id;
  const select=document.createElement('button');select.type='button';select.className='session-select';
  select.setAttribute('aria-label',`Ver link e QR code de ${session.name}, AUX ${session.aux}`);
  select.setAttribute('aria-controls','invite-result');
  const text=document.createElement('span');text.className='session-info';
  const name=document.createElement('strong');name.textContent=session.name;
  const detail=document.createElement('span');detail.className='subtitle';
  detail.textContent=`AUX ${session.aux} · canal próprio ${channelLabel(session.ownChannel)}`;
  const arrow=document.createElement('span');arrow.className='session-arrow';arrow.textContent='›';arrow.setAttribute('aria-hidden','true');
  text.append(name,detail);select.append(text,arrow);select.addEventListener('click',()=>selectAccess(session.id));
  const revoke=document.createElement('button');revoke.type='button';revoke.className='revoke';revoke.textContent='Revogar';
  revoke.setAttribute('aria-label',`Revogar acesso de ${session.name}`);
  revoke.addEventListener('click',async()=>{
   revoke.disabled=true;
   try{
    await request('/api/admin/revoke',{id:session.id});
    if(selectedId===session.id){selectedId='';rememberSelection();clearDetails();}
    $('#admin-status').textContent='Acesso revogado.';await refresh();
   }catch(error){$('#admin-status').textContent=error.message;revoke.disabled=false;}
  });
  row.append(select,revoke);$('#sessions').append(row);
 }
 markSelected();
}
async function refresh(){
 if(refreshing)return;refreshing=true;
 try{
  const response=await fetch('/api/admin',{cache:'no-store',signal:AbortSignal.timeout(3000)});
  if(!response.ok)throw new Error('Administrador disponível apenas no computador principal');
  const state=await response.json();adminToken=state.token;
  $('#connection').textContent=state.simulation?'Simulação':state.connected?'Mesa conectada · AUX1 a AUX8':'Mesa sem resposta';
  $('#network').textContent=state.lanAddress?`Celulares: conecte ao mesmo Wi-Fi. Servidor em ${state.lanAddress}:8768.`:'Acesso de rede desativado. Os links funcionam somente neste computador.';
  channelNames=state.channelNames||{};for(const option of $('#own-channel').options)option.textContent=channelLabel(Number(option.value));
  const active=state.sessions.filter(session=>!session.revoked);
  $('#empty-sessions').hidden=active.length>0;
  if(selectedId&&!active.some(session=>session.id===selectedId)){selectedId='';rememberSelection();clearDetails();}
  renderSessions(active);
  if(selectedId&&displayedId!==selectedId&&loadingId!==selectedId)await selectAccess(selectedId);
 }catch(error){clearDetails();$('#admin-status').textContent=error.message;}
 finally{refreshing=false;}
}
$('#invite-form').addEventListener('submit',async event=>{
 event.preventDefault();const submit=event.target.querySelector('button[type=submit]');submit.disabled=true;
 const form=new FormData(event.target);
 try{
  const invite=await request('/api/admin/create',{name:form.get('name'),aux:Number(form.get('aux')),ownChannel:Number(form.get('ownChannel'))});
  selectedId=invite.id;rememberSelection();clearDetails();showInvite(invite);
  $('#admin-status').textContent='Acesso criado. Selecione qualquer músico para recuperar seu link e QR code.';
  await refresh();
 }catch(error){$('#admin-status').textContent=error.message;}
 finally{submit.disabled=false;}
});
$('#copy-link').addEventListener('click',async()=>{
 try{await navigator.clipboard.writeText($('#invite-link').value);$('#admin-status').textContent='Link copiado.';}
 catch{$('#invite-link').select();$('#admin-status').textContent='Selecione e copie o link com Ctrl+C.';}
});
refresh();setInterval(refresh,3000);

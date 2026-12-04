'use strict';
const $ = (id) => document.getElementById(id);
const store = { record: null, count: 0, shown: 0, timer: null, locale: 'en' };
const translations = {
 en: {control:'CONTROL DESK', intent:'OPERATOR COMMAND',presets:'MISSION PRESET',scenario:'EVIDENCE SCENARIO', execute:'RUN OFFLINE MISSION',history:'SESSION HISTORY',archive:'ARCHIVE ↗',title:'Mission Assurance <em>Studio.</em>', subtitle:'Explore how a natural-language mission becomes a checked trajectory, a mock execution, and an advisory assessment — with every layer\'s actual software output exposed.',flow:'Five-layer processing trace',route:'Generated flight path',evidence:'Evidence & advisories',inspector:'Inspect structured evidence'},
 kn: {control:'ನಿಯಂತ್ರಣ ಕೇಂದ್ರ',intent:'ಕಾರ್ಯಾಚರಣೆಯ ಆದೇಶ',presets:'ಮಿಷನ್ ಮಾದರಿ',scenario:'ಸಾಕ್ಷ್ಯ ಪರಿಸ್ಥಿತಿ',execute:'ಆಫ್‌ಲೈನ್ ಮಿಷನ್ ಚಲಾಯಿಸಿ',history:'ಹಿಂದಿನ ಪ್ರಯೋಗಗಳು',archive:'ದಾಖಲೆಗಳು ↗',title:'ಮಿಷನ್ ಭರವಸೆ <em>ಸ್ಟುಡಿಯೋ.</em>',subtitle:'ಸಹಜ ಭಾಷೆಯ ಆದೇಶದಿಂದ ಪರಿಶೀಲಿತ ಪಥ, ಅನುಕರಿತ ಕಾರ್ಯಾಚರಣೆ ಮತ್ತು ಸಲಹಾತ್ಮಕ ಆರೋಗ್ಯ ವರದಿಯವರೆಗೆ ಐದು ಹಂತಗಳ ನೈಜ ಸಾಫ್ಟ್‌ವೇರ್ ಫಲಿತಾಂಶಗಳನ್ನು ನೋಡಿ.',flow:'ಐದು ಹಂತಗಳ ಪ್ರಕ್ರಿಯಾ ವಿವರ',route:'ರಚಿಸಲಾದ ಹಾರಾಟದ ಪಥ',evidence:'ಸಾಕ್ಷ್ಯ ಮತ್ತು ಸಲಹೆಗಳು',inspector:'ರಚಿತ ಸಾಕ್ಷ್ಯವನ್ನು ಪರಿಶೀಲಿಸಿ'}
};
const bad = (s) => /REJECT|ERROR|FAIL|INVALID|CRITICAL/.test(String(s));
const good = (s) => /SUCCESS|ASSESSED|COMPLETE|VALIDATED|GENERATED|HEALTHY/.test(String(s));
const t = (s) => s === undefined || s === null ? '—' : String(s);
function statusKind(s) { return bad(s) ? 'failed' : good(s) ? 'success' : 'neutral'; }
function resetPlayback() { clearInterval(store.timer); store.timer=null; $('play-steps').textContent='▷ PLAY TRACE'; }
function buildTrack() {
 const root=$('layer-track');root.replaceChildren();
 if(!store.record){root.textContent='Run a mission to inspect the actual layer results.';return;}
 store.record.layers.forEach((s,index)=>{
  const a=document.createElement('article');a.className='layer'+(index<store.shown?' revealed':'')+(index===store.shown-1?' selected':'');a.dataset.index=index;
  const header=document.createElement('div');header.className='layer-index';const idx=document.createElement('span');idx.textContent=`LAYER 0${s.number}`;const mark=document.createElement('span');mark.textContent=index<store.shown?'●':'○';header.append(idx,mark);
  const status=document.createElement('span');status.className='layer-state';status.dataset.kind=index<store.shown?statusKind(s.status):'neutral';status.textContent=index<store.shown?t(s.status):'PENDING REPLAY';
  const name=document.createElement('h3');name.textContent=s.name;const desc=document.createElement('p');desc.textContent=index<store.shown?(s.detail||s.origin||'No extra diagnostic metadata'):'Recorded output hidden until replay';
  a.append(header,status,name,desc);a.addEventListener('click',()=>{resetPlayback();store.shown=index+1;draw();});root.appendChild(a);
 });
}
function drawInspector(){if(!store.record){$('inspector-code').textContent='// Run a mission to inspect the recorded output.';return;}
 const i=Math.max(0,Number($('inspect-select').value)-1);const s=store.record.layers[i];$('inspector-code').textContent=JSON.stringify({status:s?.status,source:s?.origin,detail:s?.detail,data:s?.data??null},null,2);}
function drawRoute() {
 const view=$('route-view');view.replaceChildren();const points=(store.record?.trajectory_points||[]).filter(p=>p && p.position && Number.isFinite(Number(p.position.latitude)) && Number.isFinite(Number(p.position.longitude)));
 $('route-status').textContent=points.length?`${points.length} TRAJECTORY RECORDS`:'NO TRAJECTORY';
 $('route-caption').textContent=points.length?'Generated waypoints only · not measured aircraft position':'No physical aircraft track is displayed.';
 if(!points.length){const empty=document.createElement('div');empty.className='map-empty';empty.textContent='No generated trajectory for this run';view.appendChild(empty);return;}
 const coords=points.map(p=>[Number(p.position.longitude),Number(p.position.latitude)]), xs=coords.map(x=>x[0]),ys=coords.map(x=>x[1]);let xmin=Math.min(...xs),xmax=Math.max(...xs),ymin=Math.min(...ys),ymax=Math.max(...ys);const dx=Math.max(xmax-xmin,0.00001),dy=Math.max(ymax-ymin,0.00001);
 const toXY=p=>[(65+390*(p[0]-xmin)/dx).toFixed(2),(215-156*(p[1]-ymin)/dy).toFixed(2)];
 const NS='http://www.w3.org/2000/svg';const svg=document.createElementNS(NS,'svg');svg.setAttribute('viewBox','0 0 520 270');svg.setAttribute('role','img');svg.setAttribute('aria-label','Generated waypoints and connecting segments (not actual flight)');const line=document.createElementNS(NS,'polyline');line.setAttribute('points',coords.map(toXY).map(x=>x.join(',')).join(' '));line.setAttribute('fill','none');line.setAttribute('stroke','#66d9d1');line.setAttribute('stroke-width','2.5');line.setAttribute('stroke-linejoin','round');line.setAttribute('stroke-dasharray',points.length===1?'3,3':'none');svg.appendChild(line);
 coords.forEach((p,i)=>{const [x,y]=toXY(p),circle=document.createElementNS(NS,'circle'),label=document.createElementNS(NS,'text');circle.setAttribute('cx',x);circle.setAttribute('cy',y);circle.setAttribute('r',i===0?'8':'6');circle.setAttribute('fill',i===0?'#c0e894':'#64d6d2');circle.setAttribute('stroke','#0d202a');circle.setAttribute('stroke-width','2');label.setAttribute('x',Number(x)+11);label.setAttribute('y',Number(y)-11);label.setAttribute('fill','#d8edeb');label.setAttribute('font-size','11');label.textContent=`P${i+1} · ${t(points[i].altitude)}m`;svg.append(circle,label);});view.appendChild(svg);
}
function drawSignals(){const root=$('signal-list');root.replaceChildren();const s=store.record?.layers?.[4]?.data;const assessment=s?.assessment;
 $('health-tag').textContent=s?.status||'NOT ASSESSED';$('health-caption').textContent=assessment?`Reported: ${t(assessment.state)} · ${assessment.recovery_established?'recovery established':'recovery not established'} · source: rebased canonical fixture`:'No valid Layer 5 assessment was produced.';
 if(!assessment?.signals){const p=document.createElement('div');p.className='map-empty';p.textContent='No classified signals for this run';root.appendChild(p);return;}
 for(const sig of assessment.signals){const row=document.createElement('div');row.className='signal';const l=document.createElement('div'),name=document.createElement('b'),hint=document.createElement('small'),stat=document.createElement('span');name.textContent=sig.signal_id;hint.textContent=`${t(sig.value)} ${t(sig.unit||'')} · ${t(sig.criticality)} · ${t(sig.reason||sig.availability)}`;stat.className='signal-state';stat.dataset.status=t(sig.status);stat.textContent=t(sig.status);l.append(name,hint);row.append(l,stat);root.appendChild(row);}
}
function draw(){buildTrack();const r=store.record;
 $('replay-badge').textContent=r?`${store.shown} / ${r.layers.length} REVEALED`:'AWAITING EXECUTION';$('prev-step').disabled=!r||store.shown<=1;$('next-step').disabled=!r||store.shown>=5;$('play-steps').disabled=!r||store.shown>=5;
 if(!r)return;
 $('metric-result').textContent=t(r.status);$('metric-result').dataset.kind=statusKind(r.status);$('metric-result-caption').textContent=`Runner: ${t(r.runner_status||'not executed')}`;
 $('metric-points').textContent=(r.trajectory_points||[]).length;$('metric-health').textContent=t(r.layer5_state||'NOT ASSESSED');$('metric-time').textContent=`${t(r.elapsed_ms)} ms`;
 $('research-output').textContent=r.research_annex?JSON.stringify(r.research_annex,null,2):'Optional research benchmarks not requested.';
 drawRoute();drawSignals();drawInspector();$('export-json').disabled=false;
}
function revealNext(){if(store.shown<5){store.shown++;draw();}else resetPlayback();}
function exportRecord(){if(!store.record)return;const blob=new Blob([JSON.stringify(store.record,null,2)],{type:'application/json'});const url=URL.createObjectURL(blob);const a=document.createElement('a');a.href=url;a.download=`fyp-demo-${store.record.id}.json`;document.body.appendChild(a);a.click();a.remove();URL.revokeObjectURL(url);}
function renderHistory(rs){const h=$('history');h.replaceChildren();$('history-count').textContent=rs.length;rs.forEach(r=>{const b=document.createElement('button');b.type='button';const label=document.createElement('span');label.textContent=r.command;const detail=document.createElement('small');detail.textContent=`${r.status} · ${r.scenario} · ${r.id}`;b.append(label,detail);b.addEventListener('click',async()=>{try{const response=await fetch(`/api/guide/runs/${encodeURIComponent(r.id)}`);if(!response.ok)throw new Error('Run unavailable');store.record=await response.json();resetPlayback();store.shown=5;draw();}catch(e){$('replay-note').textContent=e.message;}});h.appendChild(b);});}
async function refreshHistory(){const r=await fetch('/api/guide/runs');if(r.ok)renderHistory((await r.json()).runs||[]);}
async function run(event){event.preventDefault();resetPlayback();const btn=$('run-btn');btn.disabled=true;$('replay-note').textContent='Executing the offline software path. Layer outputs will be revealed after the archived runner returns.';try{
 const r=await fetch('/api/guide/run',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({command:$('command').value,scenario:$('scenario').value,research:$('research-opt').checked})});const body=await r.json();if(!r.ok)throw Error(body.error||`HTTP ${r.status}`);
 store.record=body;store.shown=1;draw();await refreshHistory();$('replay-note').textContent='Layer 1 displayed. Use NEXT or PLAY TRACE to reveal recorded layer outcomes. This is post-run playback, not live streaming.';
 }catch(e){$('replay-note').textContent=`Offline execution unavailable: ${e.message}`;store.record=null;$('metric-result').textContent='ERROR';$('metric-result').dataset.kind='failed';$('layer-track').textContent=e.message;}finally{btn.disabled=false;}}
async function init(){try{const res=await fetch('/api/guide/presets');if(!res.ok)throw Error('Presets unavailable');const d=await res.json();for(const item of d.presets){const o=document.createElement('option');o.value=item.command;o.textContent=item.label; $('presets').appendChild(o);}for(const [k,v] of Object.entries(d.scenarios)){const o=document.createElement('option');o.value=k;o.textContent=v;$('scenario').appendChild(o);}await refreshHistory();}catch(e){$('replay-note').textContent=`Demo API unavailable: ${e.message}`;}
 $('command-form').addEventListener('submit',run);$('presets').addEventListener('change',e=>{if(e.target.value)$('command').value=e.target.value;});$('prev-step').addEventListener('click',()=>{resetPlayback();store.shown=Math.max(1,store.shown-1);draw();});$('next-step').addEventListener('click',()=>{resetPlayback();revealNext();});$('play-steps').addEventListener('click',()=>{if(store.timer){resetPlayback();return;}store.timer=setInterval(()=>{if(store.shown>=5){resetPlayback();draw();}else revealNext();},850);$('play-steps').textContent='Ⅱ PAUSE';});$('inspect-select').addEventListener('change',drawInspector);$('export-json').addEventListener('click',exportRecord);$('lang').addEventListener('click',()=>{store.locale=store.locale==='en'?'kn':'en';document.documentElement.lang=store.locale;for(const element of document.querySelectorAll('[data-t]')){const value=translations[store.locale][element.dataset.t];if(value)element.innerHTML=value;}});
}
init();

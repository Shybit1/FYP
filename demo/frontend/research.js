'use strict';
const file=document.getElementById('file'), status=document.getElementById('status'), chart=document.getElementById('chart'), metrics=document.getElementById('metrics');
const ns='http://www.w3.org/2000/svg';
function element(tag,attrs,text){const n=document.createElementNS(ns,tag);for(const [k,v] of Object.entries(attrs))n.setAttribute(k,v);if(text!==undefined)n.textContent=text;chart.append(n);return n;}
file.addEventListener('change',async()=>{
 chart.replaceChildren();metrics.textContent='';
 try{
 const f=file.files[0];if(!f||f.size>5000000)throw Error('Select evidence under 5 MB');
 const d=JSON.parse(await f.text());const t=d.trace;
 if(d.schema!=='fyp.offline_research.v1'||d.authority!==false||!Array.isArray(t)||t.length<2||t.length>10000||!t.every(r=>Array.isArray(r)&&r.length===4&&r.every(Number.isFinite)))throw Error('Invalid research evidence');
 const deg=180/Math.PI, vals=t.flatMap(r=>[r[1]*deg,r[2]*deg]);const lo=Math.min(0,...vals),hi=Math.max(1,...vals),dur=t[t.length-1][0]-t[0][0];if(dur<=0)throw Error('Invalid trace duration');
 const x=r=>50+820*(r[0]-t[0][0])/dur,y=v=>260-220*(v-lo)/(hi-lo);
 for(let i=0;i<=5;i++){const v=lo+(hi-lo)*i/5;const yy=y(v);element('line',{x1:50,x2:870,y1:yy,y2:yy,stroke:'#ddd'});element('text',{x:5,y:yy+4,fill:'#334155','font-size':12},v.toFixed(1));const xx=50+820*i/5;element('text',{x:xx,y:280,fill:'#334155','font-size':12},(t[0][0]+dur*i/5).toFixed(1));}
 for(const [col,color] of [[1,'#2563eb'],[2,'#ea580c']])element('polyline',{points:t.map(r=>`${x(r)},${y(r[col]*deg)}`).join(' '),fill:'none',stroke:color,'stroke-width':2});
 status.textContent=`${d.round} / ${d.controller} / ${d.scenario} / seed ${d.seed}`;const {trace,...summary}=d;metrics.textContent=JSON.stringify(summary,null,2);
 }catch(e){chart.replaceChildren();status.textContent=e.message;}
});

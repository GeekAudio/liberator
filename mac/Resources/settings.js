const NMS={on(m){if(m.event==='load')render(m.data);if(m.event==='result')result(m.data)}};
const post=o=>webkit.messageHandlers.nmset.postMessage(o);
const $=(t,c,x)=>{const e=document.createElement(t);if(c)e.className=c;if(x!==undefined)e.textContent=x;return e};
let displays=[];
function render(d){
  displays=d.displays||[];window.NMS_GPUS=d.gpus.length;
  document.getElementById('warn').textContent=d.bootArgsSafe?'':t('The current boot arguments hold characters this panel will not rewrite, so display settings are read-only here.');
  const g=document.getElementById('gpus');g.textContent='';
  if(!d.gpus.length)g.append($('p','lead',t('No NVIDIA GPU is visible to the system.')));
  d.gpus.forEach(x=>{const c=$('div','card');c.append($('div','gpu',x.line));
    const f=Object.entries(x.facts).map(([k,v])=>k.replace('nvrm-','')+': '+v).join('   ');if(f)c.append($('div','gpu fact',f));g.append(c)});
  const groups={};d.settings.forEach(s=>(groups[s.group]=groups[s.group]||[]).push(s));
  const host=document.getElementById('groups');host.textContent='';
  for(const [name,list] of Object.entries(groups)){host.append($('h2',null,t(name)));list.forEach(s=>host.append(row(s,d.bootArgsSafe)))}
}
function row(s,safe){
  const c=$('div','card row');c.id='s-'+s.id;c.append($('div','t',t(s.title)));
  const ctl=$('div');let get;
  if(s.id==='surround'){
    const m=$('span','mask');const boxes=[];
    for(let i=0;i<8;i++){const l=$('label');const b=document.createElement('input');b.type='checkbox';boxes.push(b);l.append(b,' '+i);m.append(l)}
    const cur=/^\d+$/.test(s.current)?parseInt(s.current):0;boxes.forEach((b,i)=>b.checked=!!(cur&(1<<i)));
    ctl.append(m);get=()=>{const v=boxes.reduce((a,b,i)=>a|(b.checked?1<<i:0),0);return v?String(v):'default'};
  }else if(s.id==='card'){
    const box=$('div');const n=Math.max(1,Math.min(8,(window.NMS_GPUS||1)));
    const sel=(v)=>{const e=document.createElement('select');for(let i=0;i<8;i++){const o=document.createElement('option');o.value=String(i);o.textContent=i===0?t('0 (primary)'):String(i);e.append(o)}e.value=v;return e};
    const parsed={def:null,apps:[]};
    if(s.current!=='default'){if(/^[0-7]$/.test(s.current))parsed.def=s.current;else s.current.split(',').forEach(t=>{const [k,v]=t.split('=');if(k==='*')parsed.def=v;else if(k&&v)parsed.apps.push([k,v])})}
    const defRow=$('div');const defSel=sel(parsed.def===null?'0':parsed.def);const defOn=document.createElement('input');defOn.type='checkbox';defOn.checked=parsed.def!==null;
    defRow.append(defOn,t(' every other application on card '),defSel);box.append(defRow);
    const list=$('div');box.append(list);
    const addRow=(name,card)=>{const r=$('div');const input=document.createElement('input');input.type='text';input.placeholder=t('executable name');input.value=name;input.size=16;const c=sel(card);const x=$('button',null,t('Remove'));x.onclick=()=>r.remove();r.append(input,t(' on card '),c,' ',x);list.append(r)};
    parsed.apps.forEach(([k,v])=>addRow(k,v));
    const add=$('button',null,t('Add an application'));add.onclick=()=>addRow('','1');box.append(add);
    box.append($('div','h',t('NVIDIA cards detected: %@. To use cards beyond the first, enable "More than one NVIDIA card (experimental)" and restart.',n)));
    ctl.append(box);
    get=()=>{const parts=[];list.querySelectorAll('div').forEach(r=>{const name=r.querySelector('input').value.trim();if(name)parts.push(name+'='+r.querySelector('select').value)});
      if(defOn.checked)parts.push('*='+defSel.value);
      if(!parts.length)return 'default';
      if(parts.length===1&&defOn.checked)return defSel.value;
      return parts.join(',')};
  }else if(s.kind==='bool'||s.kind==='enum'){
    const sel=document.createElement('select');const names=s.kind==='enum'?Object.keys(s.valueMap):[];const opts=['default'].concat(s.kind==='bool'?['on','off']:names);
    opts.forEach(o=>{const e=document.createElement('option');e.value=o;e.textContent=t(o);sel.append(e)});
    const cv=s.current;sel.value=cv==='1'&&s.kind==='bool'?'on':cv==='0'&&s.kind==='bool'?'off':(s.kind==='enum'?(names.find(k=>s.valueMap[k]===cv)||'default'):'default');
    ctl.append(sel);get=()=>sel.value;
  }else{
    const inp=document.createElement('input');inp.type='text';inp.value=s.current==='default'?'':s.current;inp.placeholder=t('default');inp.size=18;
    ctl.append(inp);get=()=>inp.value.trim()||'default';
  }
  const btn=$('button',null,t('Apply'));btn.disabled=(s.where==='bootarg'&&!safe);
  btn.onclick=()=>{c.querySelector('.msg').className='msg';c.querySelector('.msg').textContent='';post({act:'apply',id:s.id,value:get()})};
  const right=$('div','controls');right.append(ctl,btn);c.append(right);
  c.append($('div','h',t(s.help)+(s.where==='bootarg'?t(' (restart needed)'):'')));
  if(s.id==='surround'&&displays.length)c.append($('div','h',t('Displays now connected: %@. Tick the framebuffer numbers that form one display.',displays.join(', '))));
  c.append($('div','msg'));return c}
function result(r){const c=document.getElementById('s-'+r.id);if(!c)return;const m=c.querySelector('.msg');m.className='msg '+(r.ok?'ok':'bad');m.textContent=operationText(r.message)}
if (localization?.language.startsWith('zh')) observeChineseProse(document.body);
post({act:'load'});

const $=(s,p=document)=>p.querySelector(s), $$=(s,p=document)=>[...p.querySelectorAll(s)];

// the header gets a background once the page moves
const top_=$('.top'), bar=()=>top_.classList.toggle('on',scrollY>40); addEventListener('scroll',bar,{passive:true}); bar();

// the visitor's own system comes first
const ua=navigator.userAgent, os=/Android/.test(ua)?'android':/Windows/.test(ua)?'windows':/Mac/.test(ua)&&!/iPhone|iPad/.test(ua)&&!(navigator.maxTouchPoints>1)?'mac':/Linux/.test(ua)?'linux':'';
const mine=os&&$(`.files [data-os=${os}]`);
if(mine){ mine.classList.add('mine'); mine.parentNode.prepend(mine); const g=$('#get'); g.href=$('a',mine).href; g.textContent='Download for '+{android:'Android',windows:'Windows',mac:'Mac',linux:'Linux'}[os]; }

// Classic / Enhanced
const hero=$('.hero'), modes=$$('.switch button'), SAYS={classic:'The original game, unchanged: a 4:3 picture, 320 by 224 pixels, 61 colors at once.',enhanced:'The whole view, wide and smooth. The port has this same switch.'};
function mode(b,focus){ hero.dataset.mode=b.dataset.mode; $('#says').textContent=SAYS[b.dataset.mode]; modes.forEach(m=>{const on=m===b; m.setAttribute('aria-checked',on); m.tabIndex=on?0:-1}); if(focus)b.focus(); }
modes.forEach((b,i)=>{ b.onclick=()=>mode(b); b.onkeydown=e=>{ if(/^Arrow/.test(e.key)){ e.preventDefault(); mode(modes[1-i],true); } }; });

// the settings: a press takes the next choice, as in the port
const SET=[
 ['shape','Wide shape',1,[['4:3','The shape the game was made for.'],['16:9','Fills a widescreen TV with more of the world on both sides.'],['21:9','For ultrawide monitors. Battles fill it too.']]],
 ['text','Text',1,[['Original','The game’s own letters.'],['Modern','A clear modern font, at the full sharpness of your screen.'],['Bold','The modern text in a bold face.']]],
 ['smooth','Smoothing',1,[['Off','Every pixel as it was drawn.'],['Soft','Softens the pixels’ edges.']]],
 ['weather','Battle weather',0,[['Off','Clear skies, as in the original.'],['Light','Rain on Motavia, snow on Dezolis and drifting mist elsewhere.'],['Heavy','The same weather, and a lot more of it.']]],
 ['map','World map',0,[['Off','Find your own way.'],['Explored','A small map in the corner that shows only where you’ve been.'],['All','The whole planet. Click a place to walk there.']]],
];
const rows=$('#rows'), screen_=$('#screen'), tell=$('#tell');
SET.forEach((s,i)=>{ const b=document.createElement('button'); b.type='button'; let at=s[2];
  const show=()=>{ b.innerHTML=`${s[1]} <span>${s[3][at][0]}</span>`; screen_.dataset[s[0]]=s[3][at][0]; };
  const pick=()=>{ $$('button',rows).forEach(o=>o.classList.toggle('on',o===b)); tell.textContent=s[3][at][1]; };
  b.onclick=()=>{ at=(at+1)%s[3].length; show(); pick(); }; b.onfocus=pick; rows.append(b); show(); if(!i)pick(); });

// rain on the little screen
const rc=$('#rain'), still=matchMedia('(prefers-reduced-motion:reduce)').matches; let drops=[], going=0;
function rain(){ const n={Off:0,Light:70,Heavy:230}[screen_.dataset.weather], w=rc.width=rc.clientWidth, h=rc.height=rc.clientHeight, x=rc.getContext('2d');
  while(drops.length<n) drops.push([Math.random(),Math.random(),.6+Math.random()*.8]); drops.length=n;
  x.lineWidth=1.3; for(const d of drops){ d[1]+=d[2]*.034; if(d[1]>1.05){ d[1]=-.05; d[0]=Math.random(); } const px=((d[0]-d[1]*.12+1)%1)*w, py=d[1]*h, l=h*.07*d[2]; x.strokeStyle=`rgba(222,228,255,${.22+.38*d[2]})`; x.beginPath(); x.moveTo(px,py); x.lineTo(px-l*.22,py+l); x.stroke(); }
  going=n&&!still?requestAnimationFrame(rain):0; }
new MutationObserver(()=>{ if(!going) rain(); }).observe(screen_,{attributeFilter:['data-weather']});

// stars over the last stretch
const c=$('#stars'); function stars(){ const r=c.getBoundingClientRect(), d=Math.min(2,devicePixelRatio), x=c.getContext('2d'); c.width=r.width*d; c.height=r.height*d; let s=7; const R=()=>(s=s*16807%2147483647)/2147483647; for(let i=0;i<r.width*r.height/5200;i++){ const z=(R()<.12?2:1)*d; x.fillStyle=`rgba(255,240,225,${.25+.65*R()})`; x.fillRect(R()*c.width|0,R()**1.4*c.height*.9|0,z,z); } }
stars(); addEventListener('resize',stars);

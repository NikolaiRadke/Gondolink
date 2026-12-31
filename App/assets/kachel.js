// Kachel „Handy-Ton“ auf der Startseite. Hält sich nur an den Aufbau der Seite, nicht an ihr Skript
(()=>{const q=document.getElementById('q');if(!q)return;
const a=document.createElement('a');a.className='kn';a.href='/handy-ton';
a.innerHTML='<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M8 2h8v20H8zM11 19h2M4 8a6 6 0 0 0 0 8M20 8a6 6 0 0 1 0 8"/></svg><span></span>';
a.lastChild.textContent={de:'Handy-Ton',es:'Audio del móvil',fr:'Son du téléphone',it:'Audio del telefono'}[document.documentElement.lang]||'Phone audio';
const malen=()=>{let s={};try{s=JSON.parse(Handy.stand())}catch(e){}
  if(!a.isConnected)q.append(a);
  const an=!!(s.an&&s.hoert);if(an!==a.hasAttribute('aria-current'))an?a.setAttribute('aria-current','true'):a.removeAttribute('aria-current');
  if(an)for(const b of q.children)if(b!==a&&b.hasAttribute('aria-current'))b.removeAttribute('aria-current')};
new MutationObserver(malen).observe(q,{childList:true,subtree:true,attributes:true,attributeFilter:['aria-current']});
setInterval(malen,1000);malen()})();

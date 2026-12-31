// „Dieses Gerät“: Die App bleibt wach, solange die Seite Musik schickt, und zeigt die Knöpfe auf dem Sperrbildschirm.
// Die Seite benutzt dafür die Schnittstellen eines Browsers, die es in Apps nicht gibt. Hier kommen sie an.
(()=>{const tasten={};let daten=null,zustand='none',laeuft=false;
const sagen=()=>Handy.wach(laeuft,zustand==='paused',daten&&daten.title||'Gondolink');
window.MediaMetadata=function(d){Object.assign(this,d)};
Object.defineProperty(navigator,'mediaSession',{configurable:true,value:{setActionHandler(a,f){tasten[a]=f},
  get metadata(){return daten},set metadata(d){daten=d;sagen()},get playbackState(){return zustand},set playbackState(z){if(z!==zustand){zustand=z;sagen()}}}});
window.gondolinkTaste=a=>{const f=tasten[a];if(f)f({action:a})};
const p=HTMLMediaElement.prototype,play=p.play,pause=p.pause;
p.play=function(){laeuft=true;sagen();return play.call(this)};
p.pause=function(){laeuft=false;sagen();return pause.call(this)};
addEventListener('pagehide',()=>{laeuft=false;sagen()})})();

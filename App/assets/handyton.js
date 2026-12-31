(()=>{const TEXTE={
de:{titel:'Handy-Ton',was:'Was du am Handy hörst, spielt am Radio, zum Beispiel aus einer Musik-App.',los:'▶ Ans Radio senden',ende:'⏹ Beenden',stumm:'Handy dabei stumm schalten',hoert:'Das Radio hört zu',wartet:'Das Radio verbindet sich …',ton:'Ton kommt an',still:'Noch kein Ton. Spiel jetzt am Handy etwas ab.',sperrt:'Manche Apps lassen ihren Ton nicht weitergeben.'},
en:{titel:'Phone audio',was:'What you hear on your phone plays on the radio, for example from a music app.',los:'▶ Send to radio',ende:'⏹ Stop',stumm:'Mute the phone meanwhile',hoert:'The radio is listening',wartet:'The radio is connecting …',ton:'Audio is coming in',still:'No audio yet. Play something on your phone now.',sperrt:'Some apps do not allow their audio to be passed on.'},
es:{titel:'Audio del móvil',was:'Lo que escuchas en el móvil suena en la radio, por ejemplo desde una app de música.',los:'▶ Enviar a la radio',ende:'⏹ Terminar',stumm:'Silenciar el móvil mientras tanto',hoert:'La radio está escuchando',wartet:'La radio se está conectando …',ton:'Llega el audio',still:'Aún no hay audio. Reproduce algo en el móvil.',sperrt:'Algunas aplicaciones no permiten transmitir su audio.'},
fr:{titel:'Son du téléphone',was:'Ce que tu écoutes sur ton téléphone passe à la radio, par exemple depuis une appli de musique.',los:'▶ Envoyer à la radio',ende:'⏹ Arrêter',stumm:'Couper le son du téléphone pendant ce temps',hoert:'La radio écoute',wartet:'La radio se connecte …',ton:'Le son arrive',still:'Pas encore de son. Lance quelque chose sur ton téléphone.',sperrt:'Certaines applications ne laissent pas transmettre leur son.'},
it:{titel:'Audio del telefono',was:'Quello che ascolti sul telefono suona alla radio, per esempio da un’app di musica.',los:'▶ Invia alla radio',ende:'⏹ Termina',stumm:'Silenzia intanto il telefono',hoert:'La radio è in ascolto',wartet:'La radio si sta collegando …',ton:'L’audio arriva',still:'Ancora nessun audio. Riproduci qualcosa sul telefono.',sperrt:'Alcune app non permettono di trasmettere il loro audio.'}};
const T=TEXTE[document.documentElement.lang]||TEXTE.en,e=i=>document.getElementById(i);
for(const x of document.querySelectorAll('[data-w]'))x.textContent=T[x.dataset.w];
let an=false,stillSeit=0;
const zeile=(b,ok,t,klein)=>{b.textContent=ok?'✓':'○';const n=b.nextElementSibling,k=t+'|'+(klein||'');if(n.dataset.k===k)return;n.dataset.k=k;n.textContent=t;
  if(klein){const s=document.createElement('small');s.textContent=klein;n.append(s)}};
function malen(){let s;try{s=JSON.parse(Handy.stand())}catch(x){return}
  an=s.an;const t=an?T.ende:T.los;if(e('hk').textContent!==t)e('hk').textContent=t;
  for(const z of document.querySelectorAll('.hz'))z.hidden=!an;
  if(!an||s.ton)stillSeit=0;else if(!stillSeit)stillSeit=Date.now();
  zeile(e('h1'),s.hoert,s.hoert?T.hoert:T.wartet);zeile(e('h2'),s.ton,s.ton?T.ton:T.still,stillSeit&&Date.now()-stillSeit>15000?T.sperrt:'');
  e('hs').checked=s.stumm;e('hf').hidden=!s.fehler;e('hf').textContent=s.fehler}
e('hk').onclick=()=>{an?Handy.beenden():Handy.starten();setTimeout(malen,100)};
e('hs').onchange=()=>Handy.stumm(e('hs').checked);
setInterval(malen,500);malen()})();

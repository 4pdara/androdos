// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// What a page sees when an ad server is refused: open, answer 204, answer 403, or
// a name that is not found (docs/BLOCKING-PLAN.md). Chromium under Playwright; no
// site is contacted. node webview-refusals.js [folder for screenshots]
const {chromium}=require('playwright');const http=require('http');
const page_html=`<!doctype html><title>t</title><script>window.log={};const L=(k,v)=>log[k]=v;</script>
<script src="http://ads.blocked.test:PORT/a.js" onload="L('script','load')" onerror="L('script','error')"></script>
<script async src="http://ads.blocked.test:PORT/b.js" onload="L('async','load')" onerror="L('async','error')"></script>
<img src="http://ads.blocked.test:PORT/a.png" onload="L('img','load')" onerror="L('img','error')">
<iframe id=f width=300 height=250 src="http://ads.blocked.test:PORT/frame.html" onload="L('iframe','load')"></iframe>
<iframe width=300 height=250 src="http://other.test:PORT/nested.html"></iframe>
<script>fetch('http://ads.blocked.test:PORT/x.json').then(r=>{L('fetch','resolved '+r.status);return r.text()}).then(t=>L('fetchlen',t.length)).catch(e=>L('fetch','rejected '+e.message));
const x=new XMLHttpRequest();x.open('GET','http://ads.blocked.test:PORT/y.json');x.onload=()=>L('xhr','load '+x.status);x.onerror=()=>L('xhr','error');x.send();
try{const w=new WebSocket('ws://ads.blocked.test:PORT/');w.onopen=()=>L('ws','open');w.onerror=()=>L('ws','error')}catch(e){}
const wk=new Worker(URL.createObjectURL(new Blob(["fetch('http://ads.blocked.test:PORT/w.json').then(r=>postMessage('resolved '+r.status)).catch(e=>postMessage('rejected'))"])));wk.onmessage=e=>L('worker',e.data);
addEventListener('message',e=>L('nested',e.data));</script>`;
(async()=>{let hits=[];const srv=http.createServer((q,r)=>{const h=q.headers.host||'';if(h.startsWith('ads.')){hits.push(q.url);r.setHeader('access-control-allow-origin','*');r.end('1');return}
 r.setHeader('content-type','text/html');if(q.url.startsWith('/nested'))r.end(`<script>fetch('http://ads.blocked.test:${port}/n.json').then(r=>parent.postMessage('resolved '+r.status,'*')).catch(e=>parent.postMessage('rejected','*'))</script>`);else r.end(page_html.replaceAll('PORT',port))});
srv.on('upgrade',(q,s)=>{hits.push('WS');s.destroy()});
await new Promise(r=>srv.listen(0,'127.0.0.1',r));const port=srv.address().port;
for(const mode of ['open','204','403','rules']){hits=[];
 const rules='MAP other.test 127.0.0.1,MAP main.test 127.0.0.1,'+(mode=='rules'?'MAP *.blocked.test ~NOTFOUND,MAP blocked.test ~NOTFOUND':'MAP *.blocked.test 127.0.0.1');
 const extra=mode=='rules'?Array.from({length:300},(_,i)=>`MAP *.adnet${i}example.com ~NOTFOUND`).join(','):'';
 const b=await chromium.launch({args:['--host-resolver-rules='+rules+(extra?','+extra:''),'--no-proxy-server']});
 const p=await b.newPage();if(mode=='204'||mode=='403')await p.route('http://ads.blocked.test:*/**',r=>r.fulfill({status:+mode,body:'',headers:{'access-control-allow-origin':'*'}}));
 const t=Date.now();await p.goto(`http://main.test:${port}/`);await p.waitForTimeout(1500);
 const log=await p.evaluate(()=>log);const fr=p.frames().map(f=>f.url());
 await p.screenshot({path:(process.argv[2]||'.')+`/refused-${mode}.png`});
 console.log(mode,JSON.stringify(log),'reached server:',hits.join(' '),'frames',fr.join(' '));await b.close();}
srv.close()})();

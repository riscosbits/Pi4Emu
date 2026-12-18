const fs=require('fs'), vm=require('vm'), assert=require('assert');
const text=fs.readFileSync('Pi4-Performance.html','utf8').split('<script>')[1].split('</script>')[0];
const nodes={};
class Element {
  constructor(){this.children=[];this.attrs={};this.value=''}
  append(...x){this.children.push(...x)}
  add(x){this.append(x)}
  insertRow(){let e=new Element();this.append(e);return e}
  insertCell(){return this.insertRow()}
  replaceChildren(){this.children=[];this.textContent=''}
  setAttribute(key,value){this.attrs[key]=String(value)}
}
const context={document:{getElementById(id){return nodes[id]??(nodes[id]=new Element())},createElement:()=>new Element(),createElementNS:()=>new Element()},Option:class{constructor(text,value){this.text=text;this.value=value}}};
vm.createContext(context);
vm.runInContext(text,context);
(async()=>{
 const open=text=>context.openLog({name:'dx11-debug.txt',text:async()=>text,size:text.length});
 const header='7 of 7 decoders compiled\n';
 const frame='frame 300: pipeline up, fb gen 22, 1920x1080 bpp 32, copied 10, skipped 281, dropped 8, copy 168 ms, blitter seen, mouse moves 214, buttons 25, tracked 200, clean 100\n';
 const view='guest 1920x1080, client 1280x800, display 1280x720 at 0,40 (scaled)\n';
 const a='motion 1920x1080 in 1000 ms: 40 presents, 30 screen updates, 1 retries, 12 moves\n';
 const b='motion 1920x1080 in 2000 ms: 20 presents, 15 screen updates, 3 retries, 2 moves\n';
 await open(header+view+frame+a+b);
 assert(!nodes.view.hidden && !nodes.motion.hidden);
 assert.strictEqual(nodes.stats.children[0].children[0].textContent,'20.0');
 assert.strictEqual(nodes.stats.children[1].children[0].textContent,'15.0');
 assert.strictEqual(nodes.samples.children.length,2);
 assert(nodes.mapping.textContent.includes('66.7%'));
 assert(nodes.counters.textContent.includes('100 of 200'));
 await open(header+view+frame+header+a.repeat(85));
 assert.strictEqual(nodes.session.children.length,2);
 assert.strictEqual(nodes.samples.children.length,60);
 assert(nodes.counters.hidden);
 console.log('Verified activity rates, last 60 chart samples, scaling, tracking, session selection.');
 await open('A file with no records');
 assert(nodes.view.hidden && nodes.error.textContent);
 if(process.argv[2]){
   await open(fs.readFileSync(process.argv[2],'utf8'));
   assert(!nodes.view.hidden && nodes.motion.hidden && nodes.stats.children.length===4);
   console.log('Loaded actual earlier display log without claiming a rate. Latest mode',nodes.mode.value);
 }
})().catch(e=>{console.error(e);process.exitCode=1});

const P = require('./logic.js'); const ok = (x) => x.merged && x.gatePass;
const G = P.psiDetermined(+process.argv[2] || 1000, 7).map(P.runAll);
console.log(`dep corpus ${G.length}: full R ${G.filter(r=>r.full.realizable).length}, exact ${G.filter(r=>r.exact.exact).length}`);
for (const k of ['firstRepA','firstRepB','unionExact','unionReach','noKnowledge']) {
  const xs = G.map(r=>[r,r.rules[k]]);
  console.log(k.padEnd(12), 'final R', xs.filter(([,x])=>ok(x)).length, ' lost', xs.filter(([r,x])=>r.full.realizable&&!ok(x)).length, ' gate✗', xs.filter(([,x])=>x.merged&&!x.gatePass).length, ' build', xs.reduce((a,[,x])=>a+x.build,0), ' gate', xs.reduce((a,[,x])=>a+x.gateStates,0));
}
console.log('full states', G.reduce((a,r)=>a+r.full.states,0));

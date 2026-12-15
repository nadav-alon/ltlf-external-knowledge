const P = require('./logic.js'); const ok = (x) => x.merged && x.gatePass;
for (const [name, G] of [['random', P.generated(2000, 496).map(P.runAll)], ['psi-determined', P.psiDetermined(1000, 7).map(P.runAll)],
                         ['counter+witness', [P.witness(false,true), P.witness(true,true), ...[1,2,3,4].flatMap(n=>[1,2,3,4].map(m=>P.hiddenCounter(n,m)))].map(P.runAll)]]) {
  const mism = G.filter(r => (r.rules.firstRepA.conflicts === 0) !== r.exact.exact).length;
  const certified = G.filter(r => r.rules.firstRepA.conflicts === 0);
  const fullR = G.filter(r=>r.full.realizable).length;
  const sum = (f) => G.reduce((a, r) => a + f(r), 0);
  const hyb = G.filter(r => ok(r.rules.firstRepA) || ok(r.rules.unionReach)).length;
  const lossyGateFail = G.filter(r => r.rules.firstRepA.conflicts > 0 && r.rules.firstRepA.merged && !r.rules.firstRepA.gatePass).length;
  console.log(`${name}: n=${G.length} fullR=${fullR} | cert-vs-exact mismatches=${mism} | certified ${certified.length}, of which first-rep verdict≠full: ${certified.filter(r=>r.rules.firstRepA.merged!==r.full.realizable).length}, gate✗: ${certified.filter(r=>r.rules.firstRepA.merged&&!r.rules.firstRepA.gatePass).length}`);
  console.log(`   states: full ${sum(r=>r.full.states)}, minimized-transducer product ${sum(r=>r.minStates)}, merged(first-rep) ${sum(r=>r.rules.firstRepA.build)}`);
  console.log(`   verified R: firstRepA ${G.filter(r=>ok(r.rules.firstRepA)).length}, unionReach ${G.filter(r=>ok(r.rules.unionReach)).length}, firstRepA-then-unionReach ${hyb}, unionExact ${G.filter(r=>ok(r.rules.unionExact)).length}; lossy with gate✗ ${lossyGateFail}`);
}

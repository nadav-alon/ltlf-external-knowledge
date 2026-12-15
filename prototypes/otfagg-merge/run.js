// PROTOTYPE (#496) runner: node run.js
const P = require('./logic.js');
const R = (x) => x ? 'R' : 'U';
function row(r) {
  const f = r.rules;
  const fr = (x) => `${R(x.merged)}${x.merged ? (x.gatePass ? '+gate✓' : '+gate✗') : ''}`;
  return `| ${r.name} | ${R(r.full.realizable)} ${r.full.states} | ${r.exact.exact ? 'exact' : 'lossy(' + r.exact.lossyPsi + ')'} | ` +
    `${fr(f.firstRepA)} b${f.firstRepA.build}/g${f.firstRepA.gateStates} | ${fr(f.firstRepB)} b${f.firstRepB.build}/g${f.firstRepB.gateStates} | ` +
    `${fr(f.unionExact)} b${f.unionExact.build} | ${fr(f.unionReach)} b${f.unionReach.build} |`;
}
const head = '| instance | full (states) | exactness | first-rep A | first-rep B | union exact | union reach |\n|---|---|---|---|---|---|---|';
const show = (list) => { console.log(head); for (const r of list) console.log(row(r)); };

const W = [P.witness(false,false), P.witness(true,false), P.witness(false,true), P.witness(true,true)].map(P.runAll);
console.log('## witness'); show(W);
for (const r of W) for (const k of ['firstRepA', 'firstRepB']) {
  const g = r.rules[k].g; if (!g.realizable) continue;
  const lines = [];
  for (const [p, ch] of g.sigma) for (const [I, o] of ch) lines.push(`[${r.E.show(p)}] ${r.E.letterStr(I)} -> ${o ? 'o' : '!o'}`);
  console.log(`\n${r.name} ${k} controller:\n  ` + lines.join('\n  '));
}
const HC = []; for (const n of [1, 2, 3, 4]) for (const m of [1, 2, 3, 4]) HC.push(P.runAll(P.hiddenCounter(n, m)));
console.log('\n## hidden-counter'); show(HC);

const GEN = P.generated(+process.argv[2] || 400, 496).map(P.runAll);
const s = { n: GEN.length, fullR: 0, exact: 0 };
const per = {};
for (const k of ['firstRepA', 'firstRepB', 'unionExact', 'unionReach', 'noKnowledge']) per[k] = { mergedR: 0, falseR: 0, lost: 0, gateFail: 0, outR: 0, build: 0, gate: 0, exactDisagree: 0 };
const odd = [];
for (const r of GEN) {
  if (r.full.realizable) s.fullR++; if (r.exact.exact) s.exact++;
  for (const k in per) {
    const x = r.rules[k], p = per[k];
    p.build += x.build; p.gate += x.gateStates;
    if (x.merged) p.mergedR++;
    if (x.merged && !r.full.realizable) p.falseR++;
    if (x.merged && !x.gatePass) p.gateFail++;
    const out = x.merged && x.gatePass; if (out) p.outR++;
    if (r.full.realizable && !out) p.lost++;
    if (r.exact.exact && x.merged !== r.full.realizable && k !== 'unionReach' && k !== 'noKnowledge') { p.exactDisagree++; odd.push(r.name + ' ' + k); }
    if (out && !r.full.realizable) odd.push('UNSOUND OUTPUT ' + r.name + ' ' + k);
    if (k.startsWith('union') && x.merged && !x.gatePass) odd.push('UNION GATE FAIL ' + r.name + ' ' + k);
  }
}
let fullStates = 0; for (const r of GEN) fullStates += r.full.states;
console.log(`\n## generated (${s.n})  full realizable ${s.fullR}, exact ${s.exact}, full states total ${fullStates}`);
console.log('| rule | merged R | false R (pre-gate) | gate ✗ | output R | lost R | build states | gate states | exact & disagree |\n|---|---|---|---|---|---|---|---|---|');
for (const k in per) { const p = per[k]; console.log(`| ${k} | ${p.mergedR} | ${p.falseR} | ${p.gateFail} | ${p.outR} | ${p.lost} | ${p.build} | ${p.gate} | ${p.exactDisagree} |`); }
const lossyGen = GEN.filter(r => !r.exact.exact);
console.log(`lossy instances: ${lossyGen.length}; of those full R: ${lossyGen.filter(r => r.full.realizable).length}`);
for (const k in per) console.log(`  ${k} lost on lossy: ${lossyGen.filter(r => r.full.realizable && !(r.rules[k].merged && r.rules[k].gatePass)).length}`);
const firstRepOrderDiff = GEN.filter(r => r.rules.firstRepA.merged !== r.rules.firstRepB.merged).length;
console.log(`first-rep A vs B merged verdicts differ: ${firstRepOrderDiff}`);
const ok=(x)=>x.merged&&x.gatePass;
for (const [a,b] of [['firstRepA','unionExact'],['unionExact','firstRepA'],['firstRepB','unionExact'],['unionExact','unionReach'],['unionReach','unionExact']]) console.log(`${a} R where ${b} not: ${GEN.filter(r=>ok(r.rules[a])&&!ok(r.rules[b])).length}`);
console.log('either first-rep order verified:', GEN.filter(r=>ok(r.rules.firstRepA)||ok(r.rules.firstRepB)).length, ' first-rep-or-union-exact:', GEN.filter(r=>ok(r.rules.firstRepA)||ok(r.rules.unionExact)).length);
console.log('knowledge matters (full R, noKnowledge U):', GEN.filter(r=>r.full.realizable&&!r.rules.noKnowledge.merged).length);
for (const k of ['firstRepA','firstRepB','unionExact','unionReach']) console.log(`  ${k} keeps R there: ${GEN.filter(r=>r.full.realizable&&!r.rules.noKnowledge.merged&&ok(r.rules[k])).length}`);
console.log('unionReach or firstRepA verified:', GEN.filter(r=>ok(r.rules.firstRepA)||ok(r.rules.unionReach)).length);
console.log('odd:', odd.slice(0, 20), odd.length);

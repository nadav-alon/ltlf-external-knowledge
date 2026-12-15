// PROTOTYPE (#496): otfagg merge rules. Throwaway. Pure module: no DOM.
// Own LTLf progression + explicit game solving, independent of src/.
const OtfaggProto = (() => {
  // ---------- formulas (interned) ----------
  const intern = new Map();
  let nextId = 0;
  function node(op, a, b, name) {
    let key;
    if (op === 'ap') key = 'ap:' + name;
    else if (op === 'tt' || op === 'ff') key = op;
    else key = op + ':' + (a ? a.id : '') + ':' + (b ? b.id : '');
    let n = intern.get(key);
    if (!n) { n = { op, a, b, name, id: nextId++ }; intern.set(key, n); }
    return n;
  }
  const TT = node('tt'), FF = node('ff');
  const ap = (name) => node('ap', null, null, name);
  function not(a) {
    if (a === TT) return FF; if (a === FF) return TT;
    if (a.op === 'not') return a.a;
    return node('not', a);
  }
  function and(a, b) {
    if (a === FF || b === FF) return FF; if (a === TT) return b; if (b === TT) return a;
    if (a === b) return a; if (a.id > b.id) [a, b] = [b, a];
    return node('and', a, b);
  }
  function or(a, b) {
    if (a === TT || b === TT) return TT; if (a === FF) return b; if (b === FF) return a;
    if (a === b) return a; if (a.id > b.id) [a, b] = [b, a];
    return node('or', a, b);
  }
  const X = (a) => node('X', a), XS = (a) => node('XS', a);
  const U = (a, b) => node('U', a, b), R = (a, b) => node('R', a, b);
  const F = (a) => U(TT, a), G = (a) => R(FF, a);
  const iff = (a, b) => or(and(a, b), and(not(a), not(b)));
  const imp = (a, b) => or(not(a), b);

  function show(f) {
    switch (f.op) {
      case 'tt': return 'tt'; case 'ff': return 'ff'; case 'ap': return f.name;
      case 'not': return '!' + show(f.a);
      case 'and': return '(' + show(f.a) + ' & ' + show(f.b) + ')';
      case 'or': return '(' + show(f.a) + ' | ' + show(f.b) + ')';
      case 'X': return 'X(' + show(f.a) + ')';
      case 'XS': return 'X[!](' + show(f.a) + ')';
      case 'U': return f.a === TT ? 'F(' + show(f.b) + ')' : '(' + show(f.a) + ' U ' + show(f.b) + ')';
      case 'R': return f.a === FF ? 'G(' + show(f.b) + ')' : '(' + show(f.a) + ' R ' + show(f.b) + ')';
    }
  }

  // ---------- progression: FP(psi, v) = (prog, acc) ----------
  // sat(psi, v.w) = (w empty) ? acc(psi,v) : sat(prog(psi,v), w)
  function mkProg(varBit) {
    const pm = new Map(), am = new Map();
    function prog(f, v) {
      const key = f.id * 1024 + v; let r = pm.get(key); if (r) return r;
      switch (f.op) {
        case 'tt': case 'ff': r = f; break;
        case 'ap': r = (v & varBit[f.name]) ? TT : FF; break;
        case 'not': r = not(prog(f.a, v)); break;
        case 'and': r = and(prog(f.a, v), prog(f.b, v)); break;
        case 'or': r = or(prog(f.a, v), prog(f.b, v)); break;
        case 'X': case 'XS': r = f.a; break;
        case 'U': r = or(prog(f.b, v), and(prog(f.a, v), f)); break;
        case 'R': r = and(prog(f.b, v), or(prog(f.a, v), f)); break;
      }
      pm.set(key, r); return r;
    }
    function acc(f, v) {
      const key = f.id * 1024 + v; let r = am.get(key); if (r !== undefined) return r;
      switch (f.op) {
        case 'tt': r = true; break; case 'ff': r = false; break;
        case 'ap': r = !!(v & varBit[f.name]); break;
        case 'not': r = !acc(f.a, v); break;
        case 'and': r = acc(f.a, v) && acc(f.b, v); break;
        case 'or': r = acc(f.a, v) || acc(f.b, v); break;
        case 'X': r = true; break; case 'XS': r = false; break;
        case 'U': case 'R': r = acc(f.b, v); break;
      }
      am.set(key, r); return r;
    }
    return { prog, acc };
  }

  // [psi]: propositional equivalence over maximal temporal/atomic subformulas
  function mkCanon() {
    const byKey = new Map(); // key -> rep formula
    const keyOf = new Map(); // formula id -> key
    function atoms(f, out) {
      if (f.op === 'tt' || f.op === 'ff') return;
      if (f.op === 'not') return atoms(f.a, out);
      if (f.op === 'and' || f.op === 'or') { atoms(f.a, out); atoms(f.b, out); return; }
      out.add(f);
    }
    function ev(f, asg) {
      switch (f.op) {
        case 'tt': return true; case 'ff': return false;
        case 'not': return !ev(f.a, asg);
        case 'and': return ev(f.a, asg) && ev(f.b, asg);
        case 'or': return ev(f.a, asg) || ev(f.b, asg);
        default: return asg.get(f.id);
      }
    }
    function canon(f) {
      let k = keyOf.get(f.id);
      if (k === undefined) {
        const s = new Set(); atoms(f, s);
        let at = [...s].sort((x, y) => x.id - y.id);
        if (at.length > 14) k = 'raw:' + f.id; // fallback: finer, still sound
        else {
          const tab = (list) => {
            const bits = []; const asg = new Map();
            for (let m = 0; m < (1 << list.length); m++) {
              list.forEach((x, j) => asg.set(x.id, !!(m >> j & 1)));
              bits.push(ev(f, asg) ? 1 : 0);
            }
            return bits;
          };
          let t = tab(at);
          const rel = at.filter((_, j) => {
            for (let m = 0; m < t.length; m++) if (t[m] !== t[m ^ (1 << j)]) return true;
            return false;
          });
          if (rel.length !== at.length) { at = rel; t = tab(at); }
          k = at.map(x => x.id).join(',') + ':' + t.join('');
        }
        keyOf.set(f.id, k);
      }
      if (!byKey.has(k)) byKey.set(k, f);
      return k;
    }
    return { canon, rep: (k) => byKey.get(k) };
  }

  // ---------- instance plumbing ----------
  function subsets(mask) { const r = []; let s = mask; while (true) { r.push(s); if (s === 0) break; s = (s - 1) & mask; } return r.reverse(); }
  function setup(inst) {
    const names = [...inst.IF, ...inst.IK, ...inst.OF, ...inst.OK];
    const varBit = {}; names.forEach((n, j) => varBit[n] = 1 << j);
    const mask = (l) => l.reduce((m, n) => m | varBit[n], 0);
    const M = { IF: mask(inst.IF), IK: mask(inst.IK), OF: mask(inst.OF), OK: mask(inst.OK) };
    M.all = M.IF | M.IK | M.OF | M.OK;
    const { prog, acc } = mkProg(varBit);
    const C = mkCanon();
    const fpCache = new Map();
    function FP(k, v) {
      const key = k + '|' + v; let r = fpCache.get(key); if (r) return r;
      const f = C.rep(k); r = { psi: C.canon(prog(f, v)), b: acc(f, v) };
      fpCache.set(key, r); return r;
    }
    if (inst.bindTout) inst.Tout = inst.bindTout(FP, C.canon(inst.phi));
    const consIn = (q, v) => (v & M.IK) === inst.Tin.lam(q, v & M.IF);
    const consOut = (q, v) => (v & M.OK) === inst.Tout.lam(q, v & (M.IF | M.IK | M.OF));
    const letterStr = (v) => names.map(n => (v & varBit[n]) ? n : '!' + n).join('');
    return { names, varBit, M, FP, init: C.canon(inst.phi), show: (k) => show(C.rep(k)), consIn, consOut, letterStr,
             letters: subsets(M.all) };
  }

  // ---------- Method 3.1: full product, solved ----------
  function fullProduct(inst, E) {
    const { M, FP, init } = E;
    const key = (p, a, b) => p + '#' + a + '#' + b;
    const st = new Map(); const order = [];
    const s0 = { psi: init, qi: inst.Tin.init, qo: inst.Tout.init };
    st.set(key(s0.psi, s0.qi, s0.qo), s0); order.push(s0);
    for (let x = 0; x < order.length; x++) {
      const s = order[x]; s.moves = [];
      for (const i of subsets(M.IF)) {
        const k = inst.Tin.lam(s.qi, i); const opts = [];
        for (const o of subsets(M.OF)) {
          const ko = inst.Tout.lam(s.qo, i | k | o); const v = i | k | o | ko;
          const { psi, b } = FP(s.psi, v);
          const qi = inst.Tin.delta(s.qi, v), qo = inst.Tout.delta(s.qo, v);
          const kk = key(psi, qi, qo); let t = st.get(kk);
          if (!t) { t = { psi, qi, qo }; st.set(kk, t); order.push(t); }
          opts.push({ o, v, b, t });
        }
        s.moves.push(opts);
      }
    }
    // reachability fixpoint
    const win = new Set(); let changed = true;
    while (changed) {
      changed = false;
      for (const s of order) if (!win.has(s) && s.moves.every(opts => opts.some(m => m.b || win.has(m.t)))) { win.add(s); changed = true; }
    }
    // reaching sets per [psi]
    const reach = new Map();
    for (const s of order) { if (!reach.has(s.psi)) reach.set(s.psi, []); reach.get(s.psi).push([s.qi, s.qo]); }
    return { realizable: win.has(order[0]), states: order.length, reach, order };
  }

  // ---------- merged game over [psi], given enabled letters ----------
  // env: Ifree, then Iknown; sys: Ofree; env: Oknown. (first-rep pins IK/OK, so ownership is moot there.)
  function mergedGame(E, enabled) {
    const { M, FP, init } = E;
    const st = new Map(); const order = [init]; st.set(init, {});
    for (let x = 0; x < order.length; x++) {
      const p = order[x]; const node = st.get(p); node.byI = new Map(); // I=i|k -> Map(o -> [{v,b,psi}])
      for (const v of enabled(p)) {
        const I = v & (M.IF | M.IK), o = v & M.OF; const { psi, b } = FP(p, v);
        if (!node.byI.has(I)) node.byI.set(I, new Map());
        const om = node.byI.get(I); if (!om.has(o)) om.set(o, []); om.get(o).push({ v, b, psi });
        if (!st.has(psi)) { st.set(psi, {}); order.push(psi); }
      }
    }
    const rank = new Map(); const sigma = new Map(); let r = 0; let changed = true;
    while (changed) {
      changed = false; r++; const newly = [];
      for (const p of order) {
        if (rank.has(p)) continue; const node = st.get(p); const choice = new Map(); let ok = true;
        // every Ifree value must have some Iknown option (true for total transducers)
        for (const i of subsets(M.IF)) {
          const Is = [...node.byI.keys()].filter(I => (I & M.IF) === i);
          if (Is.length === 0) { ok = false; break; }
          for (const I of Is) {
            let found = null;
            for (const [o, outs] of node.byI.get(I)) if (outs.every(m => m.b || rank.has(m.psi))) { found = o; break; }
            if (found === null) { ok = false; break; }
            choice.set(I, found);
          }
          if (!ok) break;
        }
        if (ok) newly.push([p, choice]);
      }
      for (const [p, choice] of newly) { rank.set(p, r); sigma.set(p, choice); changed = true; }
    }
    return { realizable: rank.has(init), states: order.length, sigma, st, order };
  }

  // ---------- the three rules ----------
  function firstRep(inst, E, descending, cls) {
    const { M, FP, init } = E;
    const rep = new Map([[init, [inst.Tin.init, inst.Tout.init]]]);
    const stack = [init]; let pops = 0, conflicts = 0;
    const L = descending ? [...E.letters].reverse() : E.letters;
    while (stack.length) {
      const p = stack.pop(); pops++; const [qi, qo] = rep.get(p);
      for (const v of L) {
        if (!(E.consIn(qi, v) && E.consOut(qo, v))) continue;
        const { psi } = FP(p, v);
        if (cls && rep.has(psi)) { const a = rep.get(psi), b = [inst.Tin.delta(qi, v), inst.Tout.delta(qo, v)];
          if (cls.get(a[0] + ',' + a[1]) !== cls.get(b[0] + ',' + b[1])) conflicts++; }
        if (!rep.has(psi)) { rep.set(psi, [inst.Tin.delta(qi, v), inst.Tout.delta(qo, v)]); stack.push(psi); }
      }
    }
    const enabled = (p) => { const [qi, qo] = rep.get(p); return E.letters.filter(v => E.consIn(qi, v) && E.consOut(qo, v)); };
    const g = mergedGame(E, enabled);
    return { ...g, build: pops, rep, conflicts };
  }
  function unionExact(inst, E, full) {
    const enabled = (p) => E.letters.filter(v => full.reach.get(p).some(([qi, qo]) => E.consIn(qi, v) && E.consOut(qo, v)));
    const g = mergedGame(E, enabled);
    return { ...g, build: full.states + g.states };
  }
  function reachableT(T, cons, letters) {
    const seen = new Set([T.init]); const q = [T.init];
    while (q.length) { const s = q.pop(); for (const v of letters) if (cons(s, v)) { const t = T.delta(s, v); if (!seen.has(t)) { seen.add(t); q.push(t); } } }
    return [...seen];
  }
  function unionReach(inst, E) {
    const Rin = reachableT(inst.Tin, E.consIn, E.letters), Rout = reachableT(inst.Tout, E.consOut, E.letters);
    const en = E.letters.filter(v => Rin.some(q => E.consIn(q, v)) && Rout.some(q => E.consOut(q, v)));
    const g = mergedGame(E, () => en);
    return { ...g, build: g.states + Rin.length + Rout.length, Rin, Rout };
  }

  // ---------- gate: lift sigma to T_C (states [psi], step by FP), check vs real T_in/T_out ----------
  function gate(inst, E, sigma) {
    const { M, FP, init } = E;
    const key = (p, a, b) => p + '#' + a + '#' + b;
    const st = new Map(); const order = [];
    const s0 = { psi: init, qi: inst.Tin.init, qo: inst.Tout.init };
    st.set(key(init, s0.qi, s0.qo), s0); order.push(s0);
    for (let x = 0; x < order.length; x++) {
      const s = order[x]; s.moves = []; s.dead = false;
      const ch = sigma.get(s.psi);
      for (const i of subsets(M.IF)) {
        const k = inst.Tin.lam(s.qi, i); const I = i | k;
        const o = ch ? ch.get(I) : undefined;
        if (o === undefined) { s.dead = true; s.deadAt = I; break; } // dead end = controller loss (#394)
        const ko = inst.Tout.lam(s.qo, I | o); const v = I | o | ko;
        const { psi, b } = FP(s.psi, v);
        const qi = inst.Tin.delta(s.qi, v), qo = inst.Tout.delta(s.qo, v);
        if (b) { s.moves.push({ v, b }); continue; } // system may stop here
        const kk = key(psi, qi, qo); let t = st.get(kk);
        if (!t) { t = { psi, qi, qo }; st.set(kk, t); order.push(t); }
        s.moves.push({ v, b, t });
      }
    }
    const ok = new Set(); let changed = true;
    while (changed) { changed = false; for (const s of order) if (!ok.has(s) && !s.dead && s.moves.every(m => m.b || ok.has(m.t))) { ok.add(s); changed = true; } }
    const bad = order.find(s => !ok.has(s));
    return { pass: ok.has(order[0]), states: order.length, order };
  }

  // ---------- exactness: every two pairs reaching a [psi] are knowledge-equivalent ----------
  function exactness(inst, E, full) {
    const pairs = new Map(); for (const s of full.order) pairs.set(s.qi + ',' + s.qo, [s.qi, s.qo]);
    let cls = new Map([...pairs.keys()].map(k => [k, 0])); let n = 1;
    while (true) {
      const sig = new Map(); const nc = new Map();
      for (const [k, [qi, qo]] of pairs) {
        const parts = [cls.get(k)];
        for (const v of E.letters) if (E.consIn(qi, v) && E.consOut(qo, v)) parts.push(v + ':' + cls.get(inst.Tin.delta(qi, v) + ',' + inst.Tout.delta(qo, v)));
        const s = parts.join(' '); if (!sig.has(s)) sig.set(s, sig.size); nc.set(k, sig.get(s));
      }
      cls = nc; if (sig.size === n) break; n = sig.size;
    }
    let lossyPsi = 0;
    for (const [, ps] of full.reach) if (new Set(ps.map(([a, b]) => cls.get(a + ',' + b))).size > 1) lossyPsi++;
    return { exact: lossyPsi === 0, lossyPsi, classes: n, cls };
  }

  // ---------- run everything on one instance ----------
  function runAll(inst) {
    const E = setup(inst);
    const full = fullProduct(inst, E);
    const ex = exactness(inst, E, full);
    const rules = {};
    for (const [name, desc] of [['firstRepA', false], ['firstRepB', true]]) {
      const g = firstRep(inst, E, desc, ex.cls);
      const gt = g.realizable ? gate(inst, E, g.sigma) : null;
      rules[name] = { merged: g.realizable, build: g.build, gatePass: gt ? gt.pass : null, gateStates: gt ? gt.states : 0,
                      output: g.realizable && gt.pass ? 'verified' : 'unknown', conflicts: g.conflicts, g, gt };
    }
    for (const [name, fn] of [['unionExact', () => unionExact(inst, E, full)], ['unionReach', () => unionReach(inst, E)]]) {
      const g = fn(); const gt = g.realizable ? gate(inst, E, g.sigma) : null;
      rules[name] = { merged: g.realizable, build: g.build, gatePass: gt ? gt.pass : null, gateStates: gt ? gt.states : 0,
                      output: g.realizable ? 'realizable' : 'unrealizable', g, gt };
    }
    { const g = mergedGame(E, () => E.letters); rules.noKnowledge = { merged: g.realizable, build: g.states, gatePass: g.realizable, gateStates: 0, output: '', g }; }
    const minStates = new Set(full.order.map(t => t.psi + '#' + ex.cls.get(t.qi + ',' + t.qo))).size;
    return { name: inst.name, family: inst.family, E, minStates, full: { realizable: full.realizable, states: full.states, reach: full.reach }, exact: ex, rules };
  }

  // ---------- instances ----------
  const bit = (b, m) => b ? m : 0;
  // Witness: k@2 = a@0, else !k. States: 0 (t0), 1/2 (t1, a0=0/1), 3/4 (t2, a0=0/1), 5 sink.
  // fixed=true: phi = X[!](X[!]tt & (o <-> X[!]k)), so !o cannot end the trace at step 1.
  function witness(variant, fixed) {
    const IKm = 2; // bits: a=1, k=2, o=4
    const Tin = {
      init: 0,
      delta: (q, v) => q === 0 ? ((v & 1) ? 2 : 1) : q === 1 ? 3 : q === 2 ? 4 : 5,
      lam: (q, i) => q === 3 ? 0 : q === 4 ? (variant ? bit(i & 1, IKm) : IKm) : 0,
    };
    // variant: on the a0=1 branch k@2 copies the fresh a@2 instead of a@0.
    const body = iff(ap('o'), XS(ap('k')));
    return { name: (fixed ? 'witness-fixed' : 'witness-as-#421') + (variant ? ' (fresh copy)' : ''), family: 'witness', IF: ['a'], IK: ['k'], OF: ['o'], OK: [],
             phi: XS(fixed ? and(XS(TT), body) : body), Tin, Tout: trivialT() };
  }
  function trivialT() { return { init: 0, delta: () => 0, lam: () => 0 }; }
  // Hidden counter: c = #a mod n (hidden); k <-> (c == 0) at each step; o_t must predict k_{t+1}, for m steps.
  function hiddenCounter(n, m) {
    let phi = TT;
    for (let j = 0; j < m; j++) phi = and(iff(ap('o'), XS(ap('k'))), j === 0 ? XS(TT) : XS(phi));
    // phi_m = (o<->X[!]k) & X[!](phi_{m-1}), phi_0 = X[!]tt  (so the trace needs m+1 letters)
    const Tin = { init: 0, delta: (q, v) => (q + (v & 1)) % n, lam: (q) => q === 0 ? 2 : 0 };
    return { name: `counter n=${n} m=${m}`, family: 'hidden-counter', IF: ['a'], IK: ['k'], OF: ['o'], OK: [], phi, Tin, Tout: trivialT() };
  }
  // Generated: IF={a}, IK={k}, OF={o}, OK={p}; random small T_in/T_out; random formula.
  function rng(seed) { return () => { seed |= 0; seed = seed + 0x6D2B79F5 | 0; let t = Math.imul(seed ^ seed >>> 15, 1 | seed); t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t; return ((t ^ t >>> 14) >>> 0) / 4294967296; }; }
  function generated(count, seed) {
    const rnd = rng(seed); const pick = (a) => a[Math.floor(rnd() * a.length)]; const int = (n) => Math.floor(rnd() * n);
    const atomsF = ['a', 'k', 'o', 'p'];
    function form(d) {
      if (d === 0 || rnd() < 0.25) { const x = ap(pick(atomsF)); return rnd() < 0.3 ? not(x) : x; }
      switch (pick(['and', 'or', 'iff', 'X', 'XS', 'XS', 'F', 'G', 'U', 'imp'])) {
        case 'and': return and(form(d - 1), form(d - 1)); case 'or': return or(form(d - 1), form(d - 1));
        case 'iff': return iff(form(d - 1), form(d - 1)); case 'imp': return imp(form(d - 1), form(d - 1));
        case 'X': return X(form(d - 1)); case 'XS': return XS(form(d - 1));
        case 'F': return F(form(d - 1)); case 'G': return G(form(d - 1)); case 'U': return U(form(d - 1), form(d - 1));
      }
    }
    const out = [];
    for (let c = 0; c < count; c++) {
      const nIn = 1 + int(3), nOut = 1 + int(2);
      const dIn = [...Array(nIn)].map(() => [...Array(16)].map(() => int(nIn)));
      const lIn = [...Array(nIn)].map(() => [0, 1].map(() => int(2) ? 2 : 0));
      const dOut = [...Array(nOut)].map(() => [...Array(16)].map(() => int(nOut)));
      const lOut = [...Array(nOut)].map(() => [...Array(8)].map(() => int(2) ? 8 : 0));
      const phi = XS(form(3)); // at least two letters, so the merge has something to merge
      out.push({ name: `gen-${c}`, family: 'generated', IF: ['a'], IK: ['k'], OF: ['o'], OK: ['p'], phi,
        Tin: { init: 0, delta: (q, v) => dIn[q][v], lam: (q, i) => lIn[q][i] },
        Tout: { init: 0, delta: (q, v) => dOut[q][v], lam: (q, x) => lOut[q][x] } });
    }
    return out;
  }

  // Dependency-like T_out (TACAS'24 / outdep): its state is the formula state [psi] itself, lambda_out a function of it.
  // A dependency-extracted T_out runs on a DFA of phi, whose state is a function of [psi] when that DFA is minimal.
  function psiDetermined(count, seed) {
    const base = generated(count, seed);
    const h = (str) => { let x = seed | 0; for (let j = 0; j < str.length; j++) x = Math.imul(x ^ str.charCodeAt(j), 0x5bd1e995) ^ (x >>> 13); return x >>> 0; };
    return base.map((inst, c) => ({ ...inst, name: `dep-${c}`, family: 'psi-determined T_out',
      Tin: { init: 0, delta: () => 0, lam: (q, i) => (h('in' + c + ':' + i) & 1) ? 2 : 0 }, // memoryless T_in
      bindTout: (FP, init) => ({ init, delta: (q, v) => FP(q, v).psi, lam: (q, x) => (h(c + q + ':' + x) & 1) ? 8 : 0 }) }));
  }
  return { runAll, witness, hiddenCounter, generated, psiDetermined };
})();
if (typeof module !== 'undefined') module.exports = OtfaggProto;

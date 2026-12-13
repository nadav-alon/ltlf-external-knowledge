# What should §4.1.1 (mirror → DFA → reverse NFA) cite?

Desk research for #415 (map #412). No build.
Target text: `summary-paper/sections/04-algorithms.tex`, §"From $\LTLf$ to a Small NFA" (steps 1–3) and Method 1 §Complexity ("$N$ has $2^{O(|\varphi|)}$ states"), plus Method 2 §Complexity ("$A$ has $2^{2^{O(|\varphi|)}}$ states").
Sources are tagged **[fetched]** (PDF read this session, quote located), **[secondary]** (seen only as cited by a fetched source), **[snippet]** (search-result summary only) or **[memory]** (recalled, not re-checked).
BibTeX below was checked against doi.org/Crossref metadata (each DOI resolved this session) and the PDFs' own title pages.

## Answer

- **The whole three-step pipeline is Zhu, Pu & Vardi, TAMC 2019** (§4, "LTLf to PLTLf" / "PLTLf to DFA").
  They (1) reverse an LTLf formula into a PLTLf formula $\varphi^R$ by sending X, U to Y, S; (2) feed $\varphi^R$ to MONA through a first-order encoding; (3) note that "the reverse of [the DFA of $\varphi^R$] is an NFA" for $\varphi$.
  Their Theorem 3 is our step 1: $L(\varphi^R) = L^R(\varphi)$.
  They attribute the size gain to [Chandra et al. 1981] and [De Giacomo & Vardi 2013]: "the DFA corresponding to the reverse language of an LTLf formula φ of length n has only 2^n states. The reverse of this latter DFA is an NFA for φ." **[fetched]** <https://arxiv.org/abs/1901.06108>
- **The single-exponential bound** is Chandra, Kozen & Stockmeyer, *Alternation*, J. ACM 1981, §5.1, the remark after Theorem 5.3: "the reverse of any $L(P)$ … can be accepted deterministically with only $2^k$ states" for a $k$-state alternating finite automaton $P$. **[fetched]**
  The forward direction is Theorem 5.2 (at most $2^{2^k}$ states) with the matching lower bound in Theorem 5.3 (a $k$-state AFA whose minimal DFA has $2^{2^k}$ states). **[fetched]**
  Combined with LTLf → AFA in linear size [De Giacomo & Vardi 2013, already `DeGiacomoVardi2013`] **[secondary]**, this gives the bound on $D$, hence on $N$.
- **The clean citable statement of that combination** is De Giacomo, Di Stasio, Fuggitti & Rubin, IJCAI 2020 (survey track).
  Lemma 1: the *swap* $\varphi^{sw}$ (their name for our mirror) has size $|\varphi|$ and $L^R(\varphi) = L(\varphi^{sw})$, in both directions LTLf ↔ PLTLf.
  Theorem 1 [CKS81] re-proves the AFA → reverse-DFA construction ($2^{O(|A|)}$ states, sets of AFA states, initial state $F$).
  Theorem 2: every PLTLf formula has an equivalent DFA of size $2^{O(|\varphi|)}$; Algorithm 2 is swap (lin) → AFA (lin) → reverse DFA (1exp). **[fetched]**
  It also states the contrast the paper needs: "the DFA for the language itself (not its reverse) can be double-exponentially larger than the AFA." **[fetched]**
- **Double-exponential lower bound for the forward DFA (Method 2):** Kupferman & Vardi, *Model Checking of Safety Properties*, FMSD 2001. The language $L_n = \{0,1,\#\}^* \cdot \# \cdot w \cdot \# \cdot \{0,1,\#\}^* \cdot \& \cdot w$ ($w \in \{0,1\}^n$) has an LTL formula of length quadratic in $n$, yet its smallest DFA has at least $2^{2^n}$ states, i.e. $2^{2^{\Omega(\sqrt{|\varphi|})}}$. They credit the family to [KV98] and the DFA bound to [CKS81]. **[fetched, journal version from the authors' page]**
  Both Zhu et al. papers cite exactly this for "LTLf → DFA is doubly exponential". **[fetched]**
  The exponent is $\sqrt{|\varphi|}$, not $|\varphi|$: fine for the paper's worst-case *upper* bound $2^{2^{O(|\varphi|)}}$, but do not write "tight" without the square root.
  The same $L_n$ makes a good one-line illustration: its reverse is recognized by remembering one $n$-bit word, so the reverse DFA is $2^{O(n)}$.
- **MONA (step 2):** Henriksen et al., *Mona: Monadic Second-Order Logic in Practice*, TACAS 1995; it is the reference both Zhu et al. 2021 and the tools community use. **[fetched: Crossref metadata; the paper itself not read]**
  The repo runs `mona` v1.4, whose manual (Klarlund & Møller, BRICS, January 2001) says "MONA translates WS1S and WS2S formulas into minimum" DFAs. **[fetched]**
  Minimality matters: it is why $|D|$ is at most the CKS bound even though MONA does not run the CKS construction.
- **Not the origin, but closest prior use:** Zhu, Tabajara, Pu & Vardi, *On the Power of Automata Minimization in Reactive Synthesis*, GandALF 2021 (EPTCS 346).
  §3.1–3.2 is the same pipeline used as the first round of Brzozowski's double-reversal minimization: MONA builds the minimal DFA for $\varphi^R$ "using the technique introduced in [58]" (= Zhu, Pu & Vardi 2019), then "Reversal into a Co-DFA" yields an NFA with a unique accepting state, which is exactly our $N$. **[fetched]**
  Caution worth carrying into §Results: they found that "despite the minimal DFA for the reverse language having an exponentially smaller theoretical upper bound … in practice it is often a similar size or even larger." **[fetched]**
  Brzozowski 1962 (double reversal) is relevant only if the paper minimizes $N$'s determinization; Method 1 does not, so skip it.

## Recommendation: what goes where

| Place in `04-algorithms.tex` | Cite | Why |
|---|---|---|
| §4.1.1 lead-in ("We build the NFA for $\varphi$ in three steps") | `ZhuPuVardi2019` | First to give mirror → MONA DFA → reverse = NFA for $\varphi$; Theorem 3 is step 1's equivalence. |
| §4.1.1 step 1 (mirror, $w \models \varphi \iff \rev{w}$ satisfies $\mirror{\varphi}$ at its last position) | `DeGiacomoDiStasioFuggittiRubin2020` (Lemma 1), optionally with `ZhuPuVardi2019` | Lemma 1 is the general statement (LTLf/LDLf, both directions); call it "the swap of \cite{…}" once, so readers map the names. |
| §4.1.1 step 2 (to DFA via MONA) | `Henriksen1995` | The tool. Add `KlarlundMoller2001` only if the implementation section names the version. |
| Method 1 §Complexity ("$N$ has $2^{O(|\varphi|)}$ states") | `ChandraKozenStockmeyer1981` + `DeGiacomoVardi2013`, or `DeGiacomoDiStasioFuggittiRubin2020` (Theorem 2) alone | Proof sketch: LTLf → AFA linear [DV13]; the AFA's reverse language has a DFA of $2^{k}$ states [CKS81, §5.1]; MONA's $D$ is the *minimal* DFA for that language, so it is no larger; reversal adds one state. This is also the missing proof of `thm:nfa-mirror-size`. |
| Method 2 §Complexity ("$A$ has $2^{2^{O(|\varphi|)}}$ states") | `DeGiacomoVardi2013` (upper), `KupfermanVardi2001` (lower, $2^{2^{\Omega(\sqrt n)}}$) | Justifies "worst case" and the contrast with Method 1. |

If only three new entries are allowed: **`ZhuPuVardi2019`, `DeGiacomoDiStasioFuggittiRubin2020`, `ChandraKozenStockmeyer1981`**.
That set covers the construction, the mirror lemma and the bound; `Henriksen1995` is the fourth once MONA is named in the text (today §4.1.1 does not name it; only the label `alg:nfa:mona` and §06-implementation would).

Two semantic checks before citing, both outside this ticket:

- ZPV19's PLTLf grammar has only Y (strong yesterday) and S, and its Theorem 3 covers X and U only.
  If $\varphi$ uses weak next, the mirror must send it to weak yesterday (¬Y¬); De Giacomo et al. 2020's swap is defined with negation and covers that case through duality.
- Both papers evaluate PLTLf at the last position of a *non-empty* trace, matching the glossary's *Formula mirror* entry.

## Verified BibTeX

Keys follow `refs.bib`'s `AuthorYear` style. Fields come from doi.org (Crossref) and were cross-checked against each PDF's title page; `bibliographystyle{plain}` ignores `doi`, which is kept for the record.

```bibtex
@inproceedings{ZhuPuVardi2019,
  author    = {Zhu, Shufang and Pu, Geguang and Vardi, Moshe Y.},
  title     = {First-Order vs.\ Second-Order Encodings for {LTL}$_f$-to-Automata Translation},
  booktitle = {Theory and Applications of Models of Computation ({TAMC})},
  series    = {LNCS},
  volume    = {11436},
  pages     = {684--705},
  publisher = {Springer},
  year      = {2019},
  doi       = {10.1007/978-3-030-14812-6_43}
}

@inproceedings{DeGiacomoDiStasioFuggittiRubin2020,
  author    = {De Giacomo, Giuseppe and Di Stasio, Antonio and Fuggitti, Francesco and Rubin, Sasha},
  title     = {Pure-Past Linear Temporal and Dynamic Logic on Finite Traces},
  booktitle = {IJCAI},
  pages     = {4959--4965},
  year      = {2020},
  note      = {Survey track},
  doi       = {10.24963/ijcai.2020/690}
}

@article{ChandraKozenStockmeyer1981,
  author    = {Chandra, Ashok K. and Kozen, Dexter C. and Stockmeyer, Larry J.},
  title     = {Alternation},
  journal   = {Journal of the {ACM}},
  volume    = {28},
  number    = {1},
  pages     = {114--133},
  year      = {1981},
  doi       = {10.1145/322234.322243}
}

@inproceedings{Henriksen1995,
  author    = {Henriksen, Jesper G. and Jensen, Jakob and J{\o}rgensen, Michael and Klarlund, Nils and Paige, Robert and Rauhe, Theis and Sandholm, Anders},
  title     = {{Mona}: Monadic Second-Order Logic in Practice},
  booktitle = {Tools and Algorithms for the Construction and Analysis of Systems ({TACAS})},
  series    = {LNCS},
  volume    = {1019},
  pages     = {89--110},
  publisher = {Springer},
  year      = {1995},
  doi       = {10.1007/3-540-60630-0_5}
}

@article{KupfermanVardi2001,
  author    = {Kupferman, Orna and Vardi, Moshe Y.},
  title     = {Model Checking of Safety Properties},
  journal   = {Formal Methods in System Design},
  volume    = {19},
  number    = {3},
  pages     = {291--314},
  year      = {2001},
  doi       = {10.1023/A:1011254632723}
}

@inproceedings{ZhuTabajaraPuVardi2021,
  author    = {Zhu, Shufang and Tabajara, Lucas M. and Pu, Geguang and Vardi, Moshe Y.},
  title     = {On the Power of Automata Minimization in Reactive Synthesis},
  booktitle = {GandALF},
  series    = {EPTCS},
  volume    = {346},
  pages     = {117--134},
  year      = {2021},
  doi       = {10.4204/EPTCS.346.8}
}

@manual{KlarlundMoller2001,
  author       = {Klarlund, Nils and M{\o}ller, Anders},
  title        = {{MONA} Version 1.4 User Manual},
  organization = {BRICS, Department of Computer Science, University of Aarhus},
  year         = {2001},
  month        = jan,
  note         = {BRICS Notes Series},
  url          = {https://www.brics.dk/mona/mona14.pdf}
}
```

Not fully checked:

- LNCS volume numbers 11436 (TAMC 2019) and 1019 (TACAS 1995): Crossref did not return them. 11436 is **[snippet]** (search-result summary of the Springer listing); 1019 is **[memory]**. Neither book page was opened.
- The BRICS Notes Series number of the MONA manual: the PDF does not print it, so it is left out.
- `DeGiacomoVardi2013`'s linear LTLf → AFA claim is cited through CKS-citing papers (ZPV19 ref. 6, GandALF ref. 27), not re-read here.

## Sources

- Zhu, Pu, Vardi, TAMC 2019, arXiv 1901.06108: <https://arxiv.org/abs/1901.06108> — §4 lines "We proceed as follows: (1) Reverse a given LTLf formula φ to Past LTLf formula φR; (2) Use MONA to construct the DFA of φR, the reverse of which is an NFA…"; Theorem 3; §4.2 PLTLf → FOL.
- De Giacomo, Di Stasio, Fuggitti, Rubin, IJCAI 2020: <https://www.ijcai.org/proceedings/2020/0690.pdf>; BibTeX <https://www.ijcai.org/proceedings/2020/bibtex/690> — §4 Theorem 1, §5 Lemma 1, Theorem 2, Algorithm 2.
- Chandra, Kozen, Stockmeyer, J. ACM 1981: <https://people.cs.umass.edu/~immerman/cs601/alternation.pdf> — §5.1, Theorems 5.2, 5.3 and the reverse-language remark after 5.3.
- Kupferman, Vardi, FMSD 2001 (authors' copy of the journal version): <https://www.cs.huji.ac.il/~ornak/publications/cav99.pdf> — $L_n$ and Theorem 3.3 discussion.
- Zhu, Tabajara, Pu, Vardi, GandALF 2021: <https://arxiv.org/abs/2008.06790> — abstract, §1, §2.1 Theorem 1, §3.1–3.2.
- MONA: publications page <https://www.brics.dk/mona/publications.html>; manual <https://www.brics.dk/mona/mona14.pdf>.
- DOI metadata: `https://doi.org/<doi>` with `Accept: application/x-bibtex`, for the six DOIs above.

# Which LTLf notation does Shufang Zhu use, and what should summary-paper adopt?

Research for #414 (part of map #412; source note #407: "Better LTLf notation — check which one Shufang uses").
Every claim below was read from the paper's PDF this session **[fetched]**; quotes are from `pdftotext` output, so symbols that did not survive extraction are described, not quoted.

## Answer

**Zhu has no single notation: each paper follows the notation of the group she wrote it with.
Her current line — the Spot/`ltlfsynt` papers with Duret-Lutz (2025, 2026) and the KR 2025 PPLTL+ paper — writes `X` for weak next and `X!` / `X[!]` for strong next, which is what summary-paper already does.**
So keep the operator letters, and fix what is missing:

1. A formal syntax and satisfaction relation (`π, i ⊨ φ`, `π ⊨ φ` iff `π, 0 ⊨ φ`, `L(φ)`), in the CIAA 2025 / KR 2026 style.
2. Nonempty traces made explicit: `π ∈ (2^𝒱)^+`, positions `0 ≤ i < |π|`.
3. Past operators split into weak `Y` and strong `Y[!]` (KR 2025), so the mirror in §4.1 maps `X ↦ Y` and `X[!] ↦ Y[!]`; today §2 pairs one `Y` with `X` and leaves strong next without a counterpart.
4. Turn order stated as a formula (Mealy `ρ(π(..i))` vs Moore `ρ(π(..i−1))`), as CIAA 2025 does.
5. Operators typeset upright sans-serif through macros (`\X`, `\Xs`, …), so a later change is one line.

## Zhu's papers, three notations

### A. Pu/Vardi line (East China Normal / Rice): `X` strong, `X_w` weak

- **Zhu, Tabajara, Li, Pu, Vardi, IJCAI 2017, "Symbolic LTLf Synthesis"** ([PDF](https://www.ijcai.org/proceedings/2017/0189.pdf)) §2.1:
  grammar `φ ::= ⊤ | ⊥ | a | ¬φ | φ1 ∧ φ2 | Xφ | φ1 U φ2`; "X (Next) … We also introduce their dual operators, namely X_w (Weak Next) and R (Release), defined as X_w φ ≡ ¬X¬φ"; `F φ ≡ ⊤ U φ`, `G φ ≡ ⊥ R φ`.
  Traces `ρ = ρ[0], ρ[1], …`, length `|ρ|`, finite traces `ρ ∈ (2^P)^*` (nonempty not stated).
  Semantics `ρ, i ⊨ φ` for `0 ≤ i < |ρ|`; "`ρ, i ⊨ Xφ` iff `i + 1 < |ρ|` and `ρ, i+1 ⊨ φ`"; "`ρ ⊨ φ` iff `ρ, 0 ⊨ φ`".
  Synthesis (Def. 1) uses input/output sets `𝒳, 𝒴` and `g : (2^𝒳)^* → 2^𝒴` with trace `(X0 ∪ g()), (X1 ∪ g(X0)), …` — **the agent moves first (Moore)**; the transducer output is `ω : Q → 2^𝒴`.
- **Zhu, De Giacomo, Pu, Vardi, AAAI 2020, "LTLf Synthesis with Fairness and Stability Assumptions"** ([arXiv 1912.07804](https://arxiv.org/abs/1912.07804)): same notation as 2017 (`X`, `X_w`, `ρ[m]`, `|ρ|`), now "interpreted over finite, nonempty traces".
  Turn order flipped: `g : (2^𝒳)^+ → 2^𝒴`, `ρ_k = (X0 ∪ g(X0)), …` — "we consider the environment as the first-player (as in planning)" (Mealy).
- **Li, Xiao, Zhu, Li, Pu, ECAI 2025, "A Compositional Framework for On-the-Fly LTLf Synthesis"** ([arXiv 2508.04116](https://arxiv.org/abs/2508.04116)) mixes lines: `∘` strong next, `•` weak next, `G`/`F`, traces `ρ[i] ∈ (2^P)^+`, suffix semantics `ρ ⊨ φ` (no position index); agent first again (`g(ε)`).

### B. De Giacomo line (Sapienza): `∘` strong, `•` weak, `□`/`◇`

- **De Giacomo, Di Stasio, Tabajara, Vardi, Zhu, IJCAI 2021, "Finite-Trace and Generalized-Reactivity Specifications in Temporal Synthesis"** ([PDF](https://openaccess.city.ac.uk/id/eprint/34243/1/ijcai_21.pdf)): circle next (strong), "weak next operator • as abbreviation of •φ ≡ ¬∘¬φ", `□`/`◇`, `π_i`, `last(π)`, "`π, i ⊨ ∘φ` iff `i < last(π)` and …", `π ⊨ φ` iff `π, 0 ⊨ φ`. Agent moves first (they pad STRIX specs to compare).
- **Aminof, De Giacomo, Di Stasio, Francon, Rubin, Zhu, Information and Computation 2025, "LTLf synthesis under environment specifications for reachability and safety properties"** ([arXiv 2308.15184](https://arxiv.org/abs/2308.15184)) §2: strings "indexed starting at 0", `π_i`, `|π|`, prefix `π_{<k}` (length `k`), "Non-empty strings will also be called traces" (`(2^Prop)^+`); `∘` strong with "`i < |π|−1`", `•` weak; agent strategy `σ_ag : (2^𝒳)^* → 2^𝒴`, "In this work (in contrast to the usual setting of reactive synthesis), the agent moves first."

### C. Spot / Duret-Lutz line (EPITA, Liverpool), 2025–2026: `X` weak, `X!`/`X[!]` strong

- **Duret-Lutz, Zhu, Piterman, De Giacomo, Vardi, CIAA 2025, "Engineering an LTLf Synthesis Tool"** — the `ltlfsynt` paper, i.e. the baseline of summary-paper §2.5 ([arXiv 2507.02491](https://arxiv.org/abs/2507.02491)) §2:
  - words as functions `σ : {0,…,n−1} → Σ`; `Σ^n`, `Σ^⋆`, `Σ^+`; `|σ|`; "`σ(..i)` denotes the prefix of σ of length i + 1";
  - letters are assignments `𝔹^P` (`P → {⊥, ⊤}`), combined with `w1 ⊔ w2`, lifted pointwise to words;
  - "We use classical LTLf semantics over nonempty finite words"; grammar `φ ::= tt | ff | p | ¬φ | φ ⊙ φ | Xφ | X!φ | φ U φ | φ R φ | Gφ | Fφ`, "X (weak next), X! (strong next)";
  - `σ, i ⊨ Xφ ⟺ (i+1 = n) ∨ (σ, i+1 ⊨ φ)`, `σ, i ⊨ X!φ ⟺ (i+1 < n) ∧ (σ, i+1 ⊨ φ)`, `F`/`G`/`U`/`R` over `j ∈ [i, n)`; `L(φ) = {σ ∈ (𝔹^P)^+ | σ, 0 ⊨ φ}`;
  - controller `ρ : I^* → O` with "Mealy semantics: σ_ρ(i) = ρ(σ(..i))" and "Moore semantics: σ_ρ(i) = ρ(σ(..i − 1))"; Mealy-/Moore-realizable defined both ways.
- **Alon, Chakraborty, Duret-Lutz, Fried, Tabajara, Vardi, Zhu, KR 2026, "On-the-fly LTLf Synthesis under Partial Observability"** ([arXiv 2604.26688](https://arxiv.org/abs/2604.26688)) §2: the same definitions verbatim (`X` weak, `X!` strong, `σ(..i)`, `σ(i..)`, `⊔`, `L(φ)`), plus the terminating-transducer reading of realizability (Def. 3, citing Bansal et al. ATVA 2023 and TLSF v1.2).
- **Hausmann, Zhu, Parretti, Weinhuber, De Giacomo, Piterman, KR 2025, "Emerson-Lei and Manna-Pnueli Games for LTLf+ and PPLTL+ Synthesis"** ([arXiv 2508.14725](https://arxiv.org/abs/2508.14725)): "Note that in this paper we use X for weak next and X[!] for strong next."
  Its appendix defines PPLTL with **`Y[!]` (strong yesterday) and `S`**: "`τ, i ⊨ Y[!]φ` iff `i > 0` and `τ, i−1 ⊨ φ`"; "`Y = ¬Y[!]¬` denotes 'weak yesterday'"; `O φ = true S φ`, `H φ = ¬O¬φ`; `first = Y false`; a PPLTL formula is evaluated at the last position, `[φ] = {τ ∈ (2^AP)^* | τ, |τ|−1 ⊨ φ}`.
  This is the only Zhu paper found with past operators, and its letters are exactly summary-paper's `Y/O/H/S`.

Spot itself ([tl.pdf](https://spot.lre.epita.fr/tl.pdf) §2.4) accepts `X[!]` as strong next ("The two operators make sense only to build LTLf formulas"), and its LaTeX style [`spotltl.sty`](https://gitlab.lre.epita.fr/spot/spot/-/raw/next/doc/tl/spotltl.sty) renders `\X` as `\mathsf{X}` and `\StrongX` as `\mathsf{X^{[!]}}`.

## De Giacomo & Vardi, for comparison

- **IJCAI 2013, "Linear Temporal Logic and Linear Dynamic Logic on Finite Traces"** ([PDF](https://www.ijcai.org/Proceedings/13/Papers/132.pdf)) §2: grammar with `∘` (next) and `U` only; `Last ≡ ¬∘true`; `◇`, `□`; **no weak next defined**.
  Traces `π`, `length(π)`, positions `π(i)` with `0 ≤ i ≤ last`, `last = length(π) − 1`, segment `π(i, j)`; "`π, i ⊨ ∘φ` iff `i < last` and `π, i+1 ⊨ φ`"; `π ⊨ φ` iff `π, 0 ⊨ φ`. Nonemptiness implicit (position 0 must exist).
- **IJCAI 2015, "Synthesis for LTL and LDL on Finite Traces"** ([PDF](https://www.ijcai.org/Proceedings/15/Papers/223.pdf)) §2: adds weak next `•φ ≡ ¬∘¬φ`; traces "finite, nonempty"; **1-indexed**: `π(i)` with `1 ≤ i ≤ length(π)`, `π ⊨ φ` iff `π, 1 ⊨ φ`.
  Yet its synthesis section is 0-indexed (`π = (X0, Y0) … (Xn, Yn)`), with `f : (2^𝒳)^* → 2^𝒴` and `Y_i = f(π_𝒳|_i)` where `π_𝒳|_i = X0 … Xi` — **environment first (Mealy)**, input sets `𝒳` (environment) / `𝒴` (agent).
- **De Giacomo, Di Stasio, Fuggitti, Rubin, IJCAI 2020 survey, "Pure-Past Linear Temporal and Dynamic Logic on Finite Traces"** ([PDF](https://www.ijcai.org/proceedings/2020/0690.pdf)): the PPLTL reference KR 2025 cites. Writes `⊖` ("before", strong: "`τ, i ⊨ ⊖φ` iff `i ≥ 1` and …"), `S`, once, historically `⊟`; past formulas hold on `τ` iff they hold at `length(τ) − 1`; and the single-exponential DFA for the reverse language, which is the source of summary-paper's Method 1 construction.

## Comparison

| | DGV 2013 | DGV 2015 | Zhu 2017 / AAAI'20 | Zhu w/ De Giacomo 2021–25 | Zhu w/ Duret-Lutz 2025–26 | summary-paper now |
|---|---|---|---|---|---|---|
| strong next | `∘` | `∘` | `X` | `∘` | `X!` (`X[!]` KR'25) | `X[!]` |
| weak next | — (`Last`) | `•` | `X_w` | `•` | `X` | `X` |
| eventually / always | `◇` `□` | `◇` `□` | `F` `G` | `◇` `□` | `F` `G` | `F` `G` |
| trace / letter | `π(i)` | `π(i)` | `ρ[i]` | `π_i` | `σ(i)` | `π[i]` |
| prefix | `π(i,j)` | `π(i,j)` | — | `π_{<k}` | `σ(..i)` | `π[0..i]` |
| indexing | 0 | **1** | 0 | 0 | 0 | 0 |
| nonempty | implicit | stated | AAAI'20 stated | stated `(2^P)^+` | stated `(𝔹^P)^+` | "length ≥ 1" |
| formal ⊨ | yes | yes | yes | yes | yes | **no** |
| past ops | — | — | — | (PPLTL `⊖ S`) | `Y[!] Y S O H` (KR'25) | `Y O H S` |
| turn order | — | env first | agent first / env first | agent first | both, chosen explicitly | env first (Mealy), prose only |
| I/O sets | — | `𝒳` env, `𝒴` agent | `𝒳`, `𝒴` | `𝒳`, `𝒴` | `I`, `O` | `ℐ`, `𝒪` |

## Recommendation for summary-paper

Adopt line C — the notation of `ltlfsynt`'s own paper (CIAA 2025), of KR 2025, and of KR 2026 — because:

- it is Zhu's current notation, in the papers closest to this one (Spot, `ltlfsynt`, MTDFAs, Mealy/Moore);
- summary-paper already uses it for the operators (`X` weak, `X[!]` strong, `F`, `G`, `U`), and its benchmark formulas (`X[!]^n`) are written in Spot's input syntax, so the paper and the tool read alike;
- `ℐ`/`𝒪` for inputs/outputs (as in CIAA 2025) avoids line A/B's `𝒳`/`𝒴`, which clash with the `X` operator and with `\Ydep` in `macros.tex`.

Keep:

- `X[!]` over `X!` (KR 2025, Spot syntax; `X!` would also do, but `X[!]^n` in §7 reads better than `X!^n`).
- 0-indexing, `π[i]`, `π[0..i]` and letters as sets `v ⊆ 𝒱` with `v|_U = v ∩ U`: §3's consistency definition already uses them, and they match Zhu 2017's bracket style. (Switching to `σ(i)`, `σ(..i)`, `𝔹^P`, `⊔` would match CIAA/KR 2026 exactly but touches every section; not worth it unless the paper is merged with that line's work.)

Add:

1. Grammar and satisfaction relation in §2.1, CIAA 2025 style, over `π ∈ (2^𝒱)^+`, `n = |π|`, `0 ≤ i < n`; `π ⊨ φ` iff `π, 0 ⊨ φ`; `L(φ) = {π ∈ (2^𝒱)^+ | π ⊨ φ}`.
   §4.1 step 1 already uses `w ⊨ φ` and "satisfies at its last position", and §3 uses `X[!]⊤` being "false at the last position": both need this definition to be checkable.
2. Past operators with both strengths, KR 2025 style: `Y[!]` strong (false at position 0), `Y` weak (true at position 0), `S`, `O`, `H`; a past formula holds on `π` iff `π, n−1 ⊨ φ`.
   The mirror then maps `X ↦ Y`, `X[!] ↦ Y[!]`, `U ↦ S`, `F ↦ O`, `G ↦ H` (`R` to its past dual if `R` is kept).
   Why the strength must match: at the last position of `w`, `X ψ` is true and `X[!] ψ` false; that position is position 0 of `rev(w)`, where weak `Y` is true and `Y[!]` false. Pairing `X[!]` with the weak `Y` breaks `w ⊨ φ ⟺ rev(w) ⊨ mirror(φ)` on the running example `X[!]⊤`. Cite DDFR 2020 for the reverse-DFA construction.
3. Turn order as a definition, CIAA 2025 style: controller `ρ : (2^ℐ)^* → 2^𝒪`; Mealy `π[i]|_𝒪 = ρ(π[0..i]|_ℐ)`, Moore `π[i]|_𝒪 = ρ(π[0..i−1]|_ℐ)`; state that Zhu 2017 and DGDDFRZ 2025 use the agent-first (Moore) game and DGV 2015 the environment-first (Mealy) one, and that this paper is Mealy like `ltlfsynt`'s default.
4. Cite `DuretLutzZPDV2025` next to `ltlfsynt` in §2.5, and `ZhuTLPV2017` in §2.4 (symbolic synthesis, the BDD representation).

Do not copy CIAA 2025's constant clauses (`σ, i ⊨ tt ⟺ i < n`, `σ, i ⊨ ff ⟺ i = n`): with `i < n` already assumed they are just "always" and "never"; write `⊤`/`⊥` as plain constants.

### LaTeX macros sketch (for `summary-paper/macros.tex`)

```latex
% LTLf operators, upright like Spot's spotltl.sty; one place to change them.
\newcommand{\X}{\mathsf{X}}                        % weak next
\newcommand{\Xs}{\mathsf{X}[!]}                    % strong next (Spot syntax X[!])
\newcommand{\F}{\mathsf{F}}
\newcommand{\G}{\mathsf{G}}
\newcommand{\U}{\mathbin{\mathsf{U}}}
\newcommand{\R}{\mathbin{\mathsf{R}}}
\newcommand{\Y}{\mathsf{Y}}                        % weak yesterday (true at position 0)
\newcommand{\Ys}{\mathsf{Y}[!]}                    % strong yesterday (false at position 0)
\newcommand{\Once}{\mathsf{O}}
\newcommand{\Hist}{\mathsf{H}}
\newcommand{\Since}{\mathbin{\mathsf{S}}}
\newcommand{\Lang}[1]{\mathcal{L}(#1)}
\newcommand{\Traces}{(2^{\mathcal{V}})^{+}}        % nonempty finite traces
% Name check: \G, \F, \U, \R, \X, \Y are free in LaTeX/amsmath but \H and \O are not
% (accents), hence \Hist and \Once. \Ydep (\mathcal{Y}) is unaffected.
```

Semantics block for §2.1 (sketch):

```latex
Let $\pi \in \Traces$ with $n = |\pi|$, and $0 \le i < n$.
\begin{align*}
\pi, i &\models p          && \text{iff } p \in \pi[i] \\
\pi, i &\models \X \varphi  && \text{iff } i + 1 = n \text{ or } \pi, i+1 \models \varphi \\
\pi, i &\models \Xs \varphi && \text{iff } i + 1 < n \text{ and } \pi, i+1 \models \varphi \\
\pi, i &\models \varphi \U \psi && \text{iff } \exists j \in [i, n).\ \pi, j \models \psi
                                   \text{ and } \forall k \in [i, j).\ \pi, k \models \varphi \\
\pi, i &\models \Y \varphi  && \text{iff } i = 0 \text{ or } \pi, i-1 \models \varphi \\
\pi, i &\models \Ys \varphi && \text{iff } i > 0 \text{ and } \pi, i-1 \models \varphi \\
\pi, i &\models \varphi \Since \psi && \text{iff } \exists j \in [0, i].\ \pi, j \models \psi
                                   \text{ and } \forall k \in (j, i].\ \pi, k \models \varphi
\end{align*}
$\F\varphi \equiv \top \U \varphi$, $\G\varphi \equiv \neg\F\neg\varphi$,
$\Once\varphi \equiv \top \Since \varphi$, $\Hist\varphi \equiv \neg\Once\neg\varphi$.
A future formula holds on $\pi$, $\pi \models \varphi$, iff $\pi, 0 \models \varphi$;
a past formula iff $\pi, n-1 \models \varphi$. $\Lang{\varphi} = \{\pi \in \Traces \mid \pi \models \varphi\}$.
```

### BibTeX (keys follow `refs.bib`'s style; replace the two existing stubs)

Metadata from Crossref (DOIs, pages) and the proceedings PDFs **[fetched]**.

```bibtex
@inproceedings{DeGiacomoVardi2013,
  author    = {De Giacomo, Giuseppe and Vardi, Moshe Y.},
  title     = {Linear Temporal Logic and Linear Dynamic Logic on Finite Traces},
  booktitle = {Proceedings of the 23rd International Joint Conference on Artificial Intelligence ({IJCAI})},
  pages     = {854--860},
  publisher = {{IJCAI/AAAI}},
  year      = {2013},
  url       = {https://www.ijcai.org/Proceedings/13/Papers/132.pdf}
}

@inproceedings{DeGiacomoVardi2015,
  author    = {De Giacomo, Giuseppe and Vardi, Moshe Y.},
  title     = {Synthesis for {LTL} and {LDL} on Finite Traces},
  booktitle = {Proceedings of the 24th International Joint Conference on Artificial Intelligence ({IJCAI})},
  pages     = {1558--1564},
  publisher = {{AAAI} Press},
  year      = {2015},
  url       = {https://www.ijcai.org/Abstract/15/223}
}

@inproceedings{ZhuTLPV2017,
  author    = {Zhu, Shufang and Tabajara, Lucas M. and Li, Jianwen and Pu, Geguang and Vardi, Moshe Y.},
  title     = {Symbolic {LTL}$_f$ Synthesis},
  booktitle = {Proceedings of the 26th International Joint Conference on Artificial Intelligence ({IJCAI})},
  pages     = {1362--1369},
  year      = {2017},
  doi       = {10.24963/ijcai.2017/189}
}

@inproceedings{ZhuDPV2020,
  author    = {Zhu, Shufang and De Giacomo, Giuseppe and Pu, Geguang and Vardi, Moshe Y.},
  title     = {{LTL}$_f$ Synthesis with Fairness and Stability Assumptions},
  booktitle = {Proceedings of the 34th {AAAI} Conference on Artificial Intelligence},
  volume    = {34},
  number    = {03},
  pages     = {3088--3095},
  year      = {2020},
  doi       = {10.1609/aaai.v34i03.5704}
}

@inproceedings{DeGiacomoDTVZ2021,
  author    = {De Giacomo, Giuseppe and Di Stasio, Antonio and Tabajara, Lucas M. and Vardi, Moshe Y. and Zhu, Shufang},
  title     = {Finite-Trace and Generalized-Reactivity Specifications in Temporal Synthesis},
  booktitle = {Proceedings of the 30th International Joint Conference on Artificial Intelligence ({IJCAI})},
  pages     = {1852--1858},
  year      = {2021},
  doi       = {10.24963/ijcai.2021/255}
}

@article{AminofDDFRZ2025,
  author    = {Aminof, Benjamin and De Giacomo, Giuseppe and Di Stasio, Antonio and Francon, Hugo and Rubin, Sasha and Zhu, Shufang},
  title     = {{LTL}$_f$ Synthesis Under Environment Specifications for Reachability and Safety Properties},
  journal   = {Information and Computation},
  volume    = {303},
  pages     = {105255},
  year      = {2025},
  doi       = {10.1016/j.ic.2024.105255}
}

@inproceedings{DeGiacomoDFR2020,
  author    = {De Giacomo, Giuseppe and Di Stasio, Antonio and Fuggitti, Francesco and Rubin, Sasha},
  title     = {Pure-Past Linear Temporal and Dynamic Logic on Finite Traces},
  booktitle = {Proceedings of the 29th International Joint Conference on Artificial Intelligence ({IJCAI})},
  pages     = {4959--4965},
  year      = {2020},
  doi       = {10.24963/ijcai.2020/690}
}

@inproceedings{DuretLutzZPDV2025,
  author    = {Duret-Lutz, Alexandre and Zhu, Shufang and Piterman, Nir and De Giacomo, Giuseppe and Vardi, Moshe Y.},
  title     = {Engineering an {LTL}$_f$ Synthesis Tool},
  booktitle = {Implementation and Application of Automata ({CIAA})},
  series    = {Lecture Notes in Computer Science},
  pages     = {129--147},
  publisher = {Springer},
  year      = {2025},
  doi       = {10.1007/978-3-032-02602-6_10}
}

@inproceedings{HausmannZPWDP2025,
  author    = {Hausmann, Daniel and Zhu, Shufang and Parretti, Gianmarco and Weinhuber, Christoph and De Giacomo, Giuseppe and Piterman, Nir},
  title     = {{Emerson-Lei} and {Manna-Pnueli} Games for {LTL}$_f$+ and {PPLTL}+ Synthesis},
  booktitle = {Proceedings of the 22nd International Conference on Principles of Knowledge Representation and Reasoning ({KR})},
  pages     = {810--820},
  year      = {2025},
  doi       = {10.24963/kr.2025/78}
}

@inproceedings{AlonCDFTVZ2026,
  author    = {Alon, Nadav and Chakraborty, Supratik and Duret-Lutz, Alexandre and Fried, Dror and Tabajara, Lucas M. and Vardi, Moshe Y. and Zhu, Shufang},
  title     = {On-the-fly {LTL}$_f$ Synthesis under Partial Observability},
  booktitle = {Proceedings of the 23rd International Conference on Principles of Knowledge Representation and Reasoning ({KR})},
  year      = {2026},
  note      = {To appear; arXiv:2604.26688}
}
```

Not verified: the CIAA 2025 LNCS volume number (Crossref omits it), and the KR 2026 edition number: the arXiv comment says "26th", but Crossref gives KR 2025 as the 22nd, so the entry assumes 23rd; check against the final proceedings before submission.

## Not looked at

- Zhu's IJCAI 2022 papers (maximally permissive strategies; AND-OR graph search), KR 2020 two-stage, KR 2021 mandatory stop, ECAI 2023 best-effort, SN CS 2025 unified symbolic synthesis, AIxIA 2026 PPLTL realizability. Given lines A–C, they would add rows to B or C, not a fourth notation; unchecked.
- "Misconceptions in Finite-Trace and Infinite-Trace LTL" (Greenman et al., FM 2024, Zhu a co-author; doi 10.1007/978-3-031-71162-6_30) — likely relevant to how readers misread weak/strong next; not read.

Publication list used to find Zhu's papers: [University of Liverpool research outputs](https://www.liverpool.ac.uk/people/shufang-zhu/research-outputs) **[fetched]**.

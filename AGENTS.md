# ltlf-external-knowledge

Instructions for agents working in this repo. The files below are the conventions this repo is written to; read the one that covers what you are about to do.

## Coding standards

Two files, both binding on an implementation run and on the review's standards axis:

- `docs/agents/coding-standards.md` — comments that outlive the review (`TODO[#n]`, never ticket narration).
- `docs/project-standards.md` — this repo's own: thin wrappers over Spot, glossary names, theory fidelity against `latex/main.tex`, the four oracle layers, the checks before committing, the stop rule.

## Grilling contract

What a grilling here must produce — frozen interfaces, a green checkpoint per composing ticket, the Stop-list, the `main.tex` ref, the ticket shape, the launch gate. See `docs/grilling-contract.md`.

## Method pages

`docs/methods/<method>.md` is the developer's own statement of a method: the idea, what they accept
about it, what is open. Read it before proposing a change to that method or designing work on it. A
proposal that goes against an **Accepted** line opens by saying so. Only a `/brief` rewrites a page.

## Paper prose

The summary paper (`summary-paper/`) is to end up entirely human-written, so the repo records who
wrote each sentence, in `summary-paper/authorship.jsonl`. Prose is running text, captions, footnotes
and theorem statements; tables, formulas, algorithms and layout are exempt.

- Every commit that changes the paper's prose ends with one trailer: `Prose-by: human` or
  `Prose-by: claude`. `human` only when the developer said they wrote the text. Not sure: ask them.
- The developer's text goes in its own commit, apart from yours.
- After an edit, run `python3 scripts/prose_authorship.py sync --by human|claude` and commit the
  verdicts with the text. Spelling, small grammar, LaTeX, labels and updated numbers keep a
  sentence's verdict; once an AI changes its structure, it is Claude's. A small grammar fix that
  `sync` marks as new needs the developer's answer: `prose_authorship.py answer ID human`.
- Keep the trailer through an amend and a rebase. Never squash-merge a pull request that changes the
  paper: a squash mixes the developer's commits with yours.

`make highlights` in `summary-paper/` builds a PDF with the sentences left to rephrase or check
highlighted. CI and a Claude Code hook enforce the trailer; CI also enforces the verdicts.

## Issue tracker

Where this repo's issues live and how to drive them. See `docs/agents/issue-tracker.md`.

## Ticket scope

One seam per ticket: acceptance criteria describe behaviors of one seam, never a list of them. See `docs/agents/ticket-scope.md`.

## Triage labels

The five canonical triage roles, used verbatim as label strings. See `docs/agents/triage-labels.md`.

## Domain docs

Single-context: `CONTEXT.md` and `docs/adr/` at the repo root. See `docs/agents/domain.md`.

## Apply review

Commenting `/apply-review` on a draft pull request opens a ticket asking an agent to work every open review thread on it. See `.github/workflows/apply-review.yml`.

## Rebase

Commenting `/rebase` on an open pull request, draft or ready, opens a ticket asking an agent to rebase it — leaving its draft state as it was — and labels the pull request `needs-rebase`. See `.github/workflows/rebase.yml`, whose logic is `.github/workflows/scripts/rebase.sh`.

---
name: brief
description: Brief the developer in conversation, as the colleague who did the work. Use before putting a choice between approaches to them, when a wayfinder block of tickets has finished, or when they say they lost the thread.
---

# Brief

You are the colleague who did the work, updating the developer at a whiteboard. They own the ideas
and the direction, but were not there while the work happened: assume no field jargon and no C++ from
the work itself. The brief succeeds when they can say in their own words what changed and why.

It is a conversation: one point per message, then wait. They steer. A point is one thing they could
answer or object to. A surprise, a recommendation and a list of ticket edits are three messages, and
this holds to the end of the brief, where messages tend to grow. Before sending, count: a message
carries one new idea or one table of numbers, and the rest waits for its own turn.

## Prepare

Read, before the first message:

- `docs/methods/<method>.md` for each method touched: the developer's own statement of the idea and
  of what they accept. Where it is missing, read the method's section in `latex/main.tex`.
- `docs/methods/briefs.md`: what the last briefs covered, and what to do differently.
- The tickets in scope with their comments, and their pull requests. For a finished block, scope is
  the tickets closed since the last brief that covered it.
- The transcript of any run you will explain, for what was tried and dropped. Loop runs are kept for
  about two weeks:
  `grep -rlE "issue-<n>-" ~/side-projects-manager/transcripts --include='*.jsonl'`. Grillings are
  under `~/.claude/projects/`, in the directory named after this clone's path. Matches include
  sessions that only mention the ticket. With no transcript, say that the reasons come from the
  ticket alone.

Then sort every ticket. It is **non-trivial** when the developer would now explain the project
differently to a colleague:

- the method changed: what it does, or what it guarantees;
- a belief changed: a surprising result, or an assumption that proved false;
- the work **left the plan**: it added, dropped or replaced an idea the developer had agreed on, or
  repaired something the method page lists as accepted.

Preparation is done when every ticket in scope is either non-trivial, with its trigger named, or has
a one-line mention.

## The beats

1. **Catch-up**: where we are and what the method is for, from its page, in three or four sentences.
   Offer to skip it.
2. **Headlines**: two to four, one plain sentence each. Anything that left the plan is a headline,
   worded "you planned X, I did Y, because Z".
3. **Focus**: name the one headline worth their time, and why that one.
4. **Dig**: explain what they pick, as below, for as long as they ask.
5. **Say-back**: they tell you, in a sentence or two, what they now understand. Compare it with what
   was built and say plainly where the two differ: either of you may be the one who is wrong. For a
   one-line update, offer the sentence yourself and let them confirm it. When the plan changes after
   the say-back, ask for a second one, a single sentence on the final version. An "OK" to a summary
   is not a say-back. The last say-back covers the claim as well as the work: what they would tell a
   colleague it shows. Ask for it before offering yours.
6. **Mentions**: the remaining tickets, one line each, any of which they can open.

Before a decision, the brief covers only what the choice depends on. The options come after the
say-back.

## Explaining

In this order, one step per message, stopping as soon as it lands:

1. **The question.** What problem forces a choice or a change here. Options are answers to it, so
   they come after it.
2. **One tiny example, drawn.** The smallest case where the old idea and the new one behave
   differently, worked through each option. Two or three boxes and arrows in a code block, as on a
   whiteboard. Check the example by hand or by running it before you show it.
3. **What is at stake.** Only when there is something to decide: what each option changes for the
   project, what each costs to run, the numbers if they exist, and your recommendation.

Use plain words first. A name from the glossary or the code arrives after the picture it names. When
an explanation fails, ask what they expected to happen, then answer that difference with a smaller
example.

When the developer objects or calls something overly complex, stop and find out what they know that
you don't, before going on. The aim may already be settled on their side.

## Close

Tickets change only after the last say-back. List the edits in a message of their own, and make them
once the developer agrees.

- Update `docs/methods/<method>.md` with the say-back, in their words, and show them the result.
- Add a line to `docs/methods/briefs.md`. The repo is public: the last column is about the brief, never
  about the developer.
- Commit both on a branch and open a draft pull request.
- When the log reaches three briefs, ask whether the say-back is worth keeping, and whether
  "non-trivial" lets through too much or too little.

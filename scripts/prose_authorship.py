#!/usr/bin/env python3
"""Who wrote each sentence of the summary paper, and the checks that keep the record true.

The record is summary-paper/authorship.jsonl: one verdict per sentence, in document order.
The rule it serves is in AGENTS.md, "Paper prose".

  sync --by human|claude   bring the verdicts in step with the paper after an edit
  answer ID human|claude   record what the developer said about a sentence
  list [--unconfirmed]     print sentences with their ids
  count                    sentences per section: Claude's, unconfirmed, human
  highlight DIR            write a copy of the paper's sources with the sentences highlighted
  check [--base REV]       fail on a missing trailer, a stale verdict or an unbacked human one
  hook                     Claude Code PreToolUse hook: block a prose commit with no trailer
"""

import argparse
import collections
import datetime
import hashlib
import json
import pathlib
import re
import shlex
import shutil
import subprocess
import sys

PAPER = "summary-paper"
VERDICTS = f"{PAPER}/authorship.jsonl"
AUTHORS = ("human", "claude")
SOURCES = ("history", "transcript", "style", "trailer", "developer")

RULE = """\
Every commit that changes the prose of summary-paper/ ends with one trailer:
  Prose-by: human    the developer said they wrote this text
  Prose-by: claude   anything else, including an AI rewrite of the developer's text
Text by both goes in two commits. If you do not know who wrote it, ask the developer; never
guess `human`. After editing, run `python3 scripts/prose_authorship.py sync --by human|claude`
and commit summary-paper/authorship.jsonl with the text. See "Paper prose" in AGENTS.md."""


# ---------------------------------------------------------------- sentences

# Environments whose text is part of the sentence around them.
DISPLAY = r"(?:align|equation|gather|multline|displaymath)\*?"
# Environments with no prose at all, and floats, where only the captions are prose.
EXEMPT = ("algorithm", "algorithmic", "tabular", "tikzpicture")
FLOATS = ("figure", "table", "subfigure")
# Commands dropped together with their arguments; the second group also ends the block.
DROPPED = ("guide", "cl", "na", "label", "todo", "setlength", "vspace", "hspace")
BREAKING = ("section", "subsection", "subsubsection", "paragraph", "input", "bibliography",
            "bibliographystyle")

Sentence = collections.namedtuple("Sentence", "file text start end")

BREAK = "\0"  # stands in masked source for a block boundary
BLANK = "\1"  # stands in masked source for text that is not prose


def _group_end(src, i, open_="{", close="}"):
    """Index just past the group that opens at src[i]."""
    depth = 0
    j = i
    while j < len(src):
        if src[j] == "\\":
            j += 2
            continue
        if src[j] == open_:
            depth += 1
        elif src[j] == close:
            depth -= 1
            if depth == 0:
                return j + 1
        j += 1
    raise ValueError(f"unbalanced {open_!r} near {src[i:i + 60]!r}")


def _args_end(src, i):
    """Index just past the [..] and {..} arguments that follow position i."""
    while i < len(src) and src[i] in "[{":
        i = _group_end(src, i, src[i], "]" if src[i] == "[" else "}")
    return i


def _mask(src):
    """(masked source, inner spans that are blocks of their own). Offsets are kept."""
    out = list(src)
    inner = []

    def fill(a, b, ch):
        for k in range(a, b):
            out[k] = ch

    for m in re.finditer(r"(?<!\\)((?:\\\\)*)%[^\n]*", src):
        fill(m.start() + len(m.group(1)), m.end(), BLANK)
    text = "".join(out)

    def own_block(command, a, b):
        for m in re.finditer(r"\\%s\s*(?:\[[^\]]*\])?(?=\{)" % command, text[a:b]):
            end = _group_end(text, a + m.end())
            inner.append((a + m.end() + 1, end - 1))
            yield a + m.start(), end

    for env in EXEMPT + FLOATS:
        for m in re.finditer(r"\\begin\{%s\*?\}" % env, text):
            end = re.compile(r"\\end\{%s\*?\}" % env).search(text, m.end())
            if end is None:
                raise ValueError(f"\\begin{{{env}}} without an \\end")
            if env in FLOATS:
                list(own_block("caption", m.start(), end.end()))
            fill(m.start(), end.end(), BREAK)
    for a, b in list(own_block("footnote", 0, len(text))):
        fill(a, b, BLANK)
    for command in DROPPED + BREAKING:
        for m in re.finditer(r"\\%s\*?(?=[\[{])" % command, text):
            fill(m.start(), _args_end(text, m.end()),
                 BREAK if command in BREAKING else BLANK)
    for m in re.finditer(r"\\(?:begin|end)\{(?!%s\})[^}]*\}|\\item\b" % DISPLAY, text):
        fill(m.start(), _args_end(text, m.end()), BREAK)
    # A float inside a masked region must not surface its captions twice.
    return "".join(out), sorted(set(inner))


# A display formula, whole.
DISPLAY_RE = re.compile(r"\\\[.*?\\\]|\\begin\{(%s)\}.*?\\end\{\1\}" % DISPLAY, re.S)
INLINE_RE = re.compile(r"(?<!\\)\$[^$]*(?<!\\)\$", re.S)


def _split(masked, a, b):
    """Spans of the sentences of masked[a:b]."""
    for block in re.finditer(r"(?:(?!\0|\n[ \t]*\n)[\s\S])+", masked[a:b]):
        start = a + block.start()
        stop = a + block.end()
        depth = 0
        i = start
        while i < stop:
            formula = (DISPLAY_RE if masked[i] == "\\" else INLINE_RE).match(masked, i, stop)
            if formula:
                i = formula.end()
                closes = formula.re is DISPLAY_RE and re.search(
                    r"\.\s*(?:\\\]|\\end\{[^}]*\})$", formula.group())
                if closes and depth == 0:
                    yield start, i
                    start = i
                continue
            ch = masked[i]
            if ch == "\\":
                i += 2
                continue
            depth += (ch == "{") - (ch == "}")
            i += 1
            if ch not in ".?!":
                continue
            end = i
            inside = depth
            while end < stop and masked[end] in "})'":
                inside -= masked[end] == "}"
                end += 1
            following = re.compile(r"[\s\1]+(?=[^\sa-z\1])").match(masked, end, stop)
            if inside == 0 and following:
                yield start, end
                start = i = end
                depth = 0
        yield start, stop


def _clean(piece):
    piece = DISPLAY_RE.sub(" [formula] ", piece).replace(BLANK, " ")
    return " ".join(piece.split())


def sentences_of(name, src):
    """The sentences of one .tex file, in order, with their offsets in src."""
    masked, inner = _mask(src)
    regions = [(0, len(src))]
    if name == "main.tex":
        abstract = re.search(r"\\begin\{abstract\}(.*?)\\end\{abstract\}", masked + "", re.S) \
            or re.search(r"\\begin\{abstract\}(.*?)\\end\{abstract\}", src, re.S)
        regions = [abstract.span(1)] if abstract else []
        inner = [s for s in inner if regions and regions[0][0] <= s[0] < regions[0][1]]
    # The inside of a caption or footnote was masked with its float; mask it on its own.
    pieces = [(masked, a, b) for a, b in regions]
    for a, b in inner:
        own, _ = _mask(src[a:b])
        pieces.append((" " * a + own, a, b))
    found = []
    for text, a, b in pieces:
        for start, end in _split(text, a, b):
            while start < end and (text[start].isspace() or text[start] == BLANK):
                start += 1
            while end > start and (text[end - 1].isspace() or text[end - 1] == BLANK):
                end -= 1
            clean = _clean(text[start:end])
            if words(clean):
                found.append(Sentence(name, clean, start, end))
    return sorted(found, key=lambda s: s.start)


def is_prose_file(path):
    return path == "main.tex" or bool(re.fullmatch(r"(?:sections|figures)/[^/]+\.tex", path))


def paper_sentences(files):
    order = sorted(files, key=lambda f: (f != "main.tex", not f.startswith("sections/"), f))
    return [s for f in order if is_prose_file(f) for s in sentences_of(f, files[f])]


# --------------------------------------------------------------- comparison

REFERENCE = re.compile(r"~?\\(?:cite|[cC]ref|ref|eqref|label|url)(?:\[[^\]]*\])*\{[^}]*\}")


def words(text):
    """The words of a sentence with LaTeX, references, formulas' content and numbers erased."""
    text = text.replace("[formula]", " ").replace(r"$\LTLf$", "LTLf")
    text = INLINE_RE.sub(" MATH ", text)
    text = REFERENCE.sub(" ", text)
    text = re.sub(r"\\[A-Za-z]+\*?|\\.", " ", text)
    text = re.sub(r"\d+(?:[.,]\d+)*", " NUM ", text)
    return [w.lower() for w in re.findall(r"[^\W\d_]+", text)]


def _distance(a, b):
    row = list(range(len(b) + 1))
    for i, x in enumerate(a, 1):
        prev, row[0] = row[0], i
        for j, y in enumerate(b, 1):
            prev, row[j] = row[j], min(row[j] + 1, row[j - 1] + 1, prev + (x != y))
    return row[-1]


def mechanical(old, new):
    """Whether new is old with only spelling, articles, LaTeX, labels or numbers changed.

    Deliberately strict: a grammar fix it does not recognise needs the developer's answer.
    """
    a, b = words(old), words(new)
    if a == b:
        return bool(a)
    if min(len(a), len(b)) < 4:
        return False
    a, b = ([w for w in ws if w not in ("a", "an", "the")] for ws in (a, b))
    if len(a) != len(b):
        return False
    changed = [(x, y) for x, y in zip(a, b) if x != y]
    return len(changed) <= max(1, len(a) // 8) and all(
        min(len(x), len(y)) >= 4 and _distance(x, y) <= 2 for x, y in changed)


# ------------------------------------------------------------ files and git

def git(root, *args, check=True):
    return subprocess.run(["git", "-C", str(root), *args], check=check, text=True,
                          capture_output=True).stdout


def files_at(root, rev):
    """The paper's prose files at a revision; ":0" is the index, None the working tree."""
    if rev is None:
        base = pathlib.Path(root) / PAPER
        return {str(p.relative_to(base)): p.read_text() for p in base.rglob("*.tex")
                if is_prose_file(str(p.relative_to(base)))}
    if rev == ":0":
        names = git(root, "ls-files", "--full-name", f":/{PAPER}").splitlines()
        prefix = ":0:"
    else:
        names = git(root, "ls-tree", "-r", "--name-only", "--full-tree", rev, f"{PAPER}/").splitlines()
        prefix = f"{rev}:"
    names = [n[len(PAPER) + 1:] for n in names]
    return {n: git(root, "show", f"{prefix}{PAPER}/{n}") for n in names if is_prose_file(n)}


def prose_at(root, rev):
    return collections.Counter(s.text for s in paper_sentences(files_at(root, rev)))


def parse_verdicts(text):
    return [json.loads(line) for line in text.splitlines() if line.strip()]


def read_verdicts(root):
    path = pathlib.Path(root) / VERDICTS
    return parse_verdicts(path.read_text()) if path.exists() else []


def write_verdicts(root, records):
    keys = ("file", "text", "author", "confirmed", "source", "why")
    lines = [json.dumps({k: r[k] for k in keys}, ensure_ascii=False) for r in records]
    (pathlib.Path(root) / VERDICTS).write_text("\n".join(lines) + "\n")


def sentence_id(text):
    return hashlib.sha1(text.encode()).hexdigest()[:8]


def by_key(records):
    table = collections.defaultdict(list)
    for r in records:
        table[r["file"], r["text"]].append(r)
    return table


def status(record):
    return record["author"] if record["confirmed"] else "unconfirmed"


# ----------------------------------------------------------------- commands

def sync(root, by):
    """Match verdicts to the paper. A mechanical change keeps its verdict; the rest is `by`'s."""
    records = read_verdicts(root)
    exact = by_key(records)
    current = paper_sentences(files_at(root, None))
    result = [exact[s.file, s.text].pop(0) if exact[s.file, s.text] else None for s in current]
    left = [r for rs in exact.values() for r in rs]
    changes = []
    for i, s in enumerate(current):
        if result[i]:
            continue
        old = next((r for r in left if r["text"] == s.text), None) \
            or next((r for r in left if mechanical(r["text"], s.text)), None)
        if old:
            left.remove(old)
            result[i] = dict(old, file=s.file, text=s.text)
        else:
            result[i] = dict(file=s.file, text=s.text, author=by, confirmed=True,
                             source="trailer", why=f"changed in a Prose-by: {by} commit")
        changes.append((status(result[i]), "kept" if old else "new", s.text))
    write_verdicts(root, result)
    return changes, left


def answer(root, ids, author, note):
    records = read_verdicts(root)
    today = datetime.date.today().isoformat()
    for wanted in ids:
        hits = [r for r in records if sentence_id(r["text"]) == wanted]
        if not hits:
            raise SystemExit(f"no sentence with id {wanted}")
        for r in hits:
            r.update(author=author, confirmed=True, source="developer",
                     why=f"developer's answer, {today}; {note or r['why']}")
    write_verdicts(root, records)


def section_name(file, src):
    if file == "main.tex":
        return "Abstract"
    m = re.search(r"\\section\{([^}]*)\}", src)
    return m.group(1) if m else file


def count(root):
    files = files_at(root, None)
    table = collections.OrderedDict()
    for r in read_verdicts(root):
        name = section_name(r["file"], files.get(r["file"], ""))
        table.setdefault(name, collections.Counter())[status(r)] += 1
    return table


def count_lines(table):
    total = sum(table.values(), collections.Counter())
    width = max(map(len, [*table, "Total"]))
    yield f"{'':{width}}  claude  unconfirmed  human"
    for name, c in [*table.items(), ("Total", total)]:
        yield f"{name:{width}}  {c['claude']:6}  {c['unconfirmed']:11}  {c['human']:5}"


# The colours of prose-highlight.lua, by the number it knows them by.
MARKS = {"claude": 1, "unconfirmed": 2}


def highlight(root, target):
    source = pathlib.Path(root) / PAPER
    target = pathlib.Path(target)
    shutil.copytree(source, target, dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns(target.name, "*.pdf", "*.aux", "*.jsonl"))
    shutil.copy(pathlib.Path(__file__).with_name("prose-highlight.lua"), target)
    verdicts = by_key(read_verdicts(root))
    for name, src in files_at(root, None).items():
        inserts = []
        for s in sentences_of(name, src):
            found = verdicts[s.file, s.text]
            kind = status(found[0]) if found else "unconfirmed"
            if kind != "human":
                inserts += [(s.start, r"\leavevmode{\prose{%d}" % MARKS[kind]), (s.end, "}")]
        for at, text in sorted(inserts, key=lambda x: x[0], reverse=True):
            src = src[:at] + text + src[at:]
        if name == "main.tex":
            setup = (r"\newattribute\prosemark" "\n"
                     r"\protected\def\prose#1{\setattribute\prosemark{#1}}" "\n"
                     r"\directlua{dofile('prose-highlight.lua')}" "\n"
                     # A page can break inside a marked sentence; its header and footer are not in it.
                     r"\output\expandafter{\expandafter\unsetattribute\expandafter\prosemark\the\output}"
                     "\n")
            legend = (r"\begin{center}\small{\prose{1}Claude's: rephrase}\quad"
                      r"{\prose{2}Unconfirmed: check}\quad Human: plain\end{center}")
            src = src.replace(r"\begin{document}", setup + r"\begin{document}", 1)
            src = src.replace(r"\maketitle", r"\maketitle" + "\n" + legend, 1)
        (target / name).write_text(src)


# -------------------------------------------------------------------- check

def trailers(root, rev):
    out = git(root, "log", "-1", "--format=%(trailers:key=Prose-by,valueonly)", rev)
    return {line.strip() for line in out.splitlines() if line.strip()}


def introduced(root, rev):
    """(sentences a commit adds, whether it changes prose). A clean merge does neither."""
    parents = git(root, "rev-list", "--parents", "-n1", rev).split()[1:]
    new = prose_at(root, rev)
    if not parents:
        return set(new), bool(new)
    olds = [prose_at(root, p) for p in parents]
    added = set(new).intersection(*(set(new - old) for old in olds))
    return added, bool(added) if len(parents) > 1 else new != olds[0]


def check(root, base):
    """(errors, new human sentences). With no base, only the verdict file is checked."""
    errors = []
    records = read_verdicts(root)
    for r in records:
        if r["author"] not in AUTHORS or r["source"] not in SOURCES \
                or not isinstance(r["confirmed"], bool) or not r["why"]:
            errors.append(f"malformed verdict {sentence_id(r['text'])}: {r['text']}")
    paper = collections.Counter((s.file, s.text) for s in paper_sentences(files_at(root, None)))
    known = collections.Counter((r["file"], r["text"]) for r in records)
    errors += [f"no verdict for a sentence in {f}: {t}" for f, t in (paper - known).elements()]
    errors += [f"verdict for a sentence no longer in {f}: {t}"
               for f, t in (known - paper).elements()]
    if base is None:
        return errors, []

    backed = set()
    for rev in git(root, "rev-list", "--reverse", f"{base}..HEAD", "--", ).split():
        # Commits that leave the paper alone are skipped without parsing it.
        if not git(root, "diff-tree", "-r", "-m", "--root", "--no-commit-id", "--name-only",
                   rev, "--", f"{PAPER}/").strip():
            continue
        added, changed = introduced(root, rev)
        if not changed:
            continue
        by = trailers(root, rev)
        if len(by) != 1 or not by <= set(AUTHORS):
            subject = git(root, "log", "-1", "--format=%h %s", rev).strip()
            errors.append(f"commit changes paper prose without one valid Prose-by trailer: {subject}")
        elif by == {"human"}:
            backed |= added

    before = parse_verdicts(git(root, "show", f"{base}:{VERDICTS}", check=False))
    settled = {r["text"]: r["author"] for r in before if r["source"] == "developer"}
    human_before = {r["text"] for r in before if status(r) == "human"}
    backed |= human_before
    new_human = []
    for r in records:
        if r["source"] != "developer" and settled.get(r["text"], r["author"]) != r["author"]:
            errors.append(f"verdict overrides the developer's recorded answer: {r['text']}")
        if status(r) != "human" or r["text"] in human_before:
            continue
        new_human.append(r)
        if r["source"] != "developer" and r["text"] not in backed \
                and not any(mechanical(old, r["text"]) for old in backed):
            errors.append("human verdict with neither a Prose-by: human commit nor the "
                          f"developer's answer: {r['text']}")
    return errors, new_human


# --------------------------------------------------------------------- hook

def hook_blocks(command, cwd):
    """Whether a shell command commits paper prose with no Prose-by trailer.

    Best effort on the command's text; CI is the check that cannot be missed.
    """
    commit = re.search(r"\bgit\b((?:\s+-[cC]\s+\S+)*)\s+commit\b([\s\S]*)", command)
    if not commit:
        return False
    where = pathlib.Path(cwd)
    moves = re.findall(r"(?:^|[;&|\n]\s*)cd\s+(\"[^\"]+\"|'[^']+'|[^\s;&|]+)",
                       command[:commit.start()])
    moves += re.findall(r"-C\s+(\S+)", commit.group(1))
    for move in moves:
        where = where / pathlib.Path(move.strip("\"'")).expanduser()
    try:
        root = git(where, "rev-parse", "--show-toplevel").strip()
    except (subprocess.CalledProcessError, OSError):
        return False
    if not (pathlib.Path(root) / VERDICTS).exists():
        return False

    if re.search(r"Prose-by:\s*(human|claude)\b", command):
        return False
    options = commit.group(2)
    amend = "--amend" in options
    message = re.search(r"(?:\s-F\s*|\s--file[= ])(\"[^\"]+\"|'[^']+'|[^\s;&|]+)", options)
    if message:
        path = where / shlex.split(message.group(1))[0]
        if path.is_file() and re.search(r"^Prose-by:\s*(human|claude)\s*$", path.read_text(), re.M):
            return False
    if amend and not re.search(r"\s(-\w*m|-F|--message|--file)", options) \
            and trailers(root, "HEAD"):
        return False

    parent = "HEAD^" if amend else "HEAD"
    if subprocess.run(["git", "-C", root, "rev-parse", "-q", "--verify", parent],
                      capture_output=True).returncode:
        return False
    before = prose_at(root, parent)
    if prose_at(root, ":0") != before:
        return True
    # What is not staged yet may be by the time the commit runs.
    stages = re.search(r"\bgit\b[^;&|\n]*\s(add|stage|rm|mv)\b", command[:commit.start()]) \
        or re.search(r"\s(-[b-zA-Z]*a\w*|--all)\b", options) or PAPER in options
    return bool(stages) and prose_at(root, None) != before


def hook():
    event = json.load(sys.stdin)
    command = event.get("tool_input", {}).get("command", "")
    try:
        blocked = hook_blocks(command, event.get("cwd") or ".")
    except (ValueError, subprocess.CalledProcessError) as error:
        # A paper that does not parse is CI's to report; the hook must not stop other work.
        print(f"prose_authorship hook skipped: {error}", file=sys.stderr)
        return 1
    if blocked:
        print(f"Blocked: this commit changes paper prose and has no Prose-by trailer.\n{RULE}",
              file=sys.stderr)
        return 2
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="cmd", required=True)
    sub.add_parser("sync").add_argument("--by", choices=AUTHORS, required=True)
    p = sub.add_parser("answer")
    p.add_argument("id", nargs="+")
    p.add_argument("author", choices=AUTHORS)
    p.add_argument("--note")
    sub.add_parser("list").add_argument("--unconfirmed", action="store_true")
    sub.add_parser("count")
    sub.add_parser("highlight").add_argument("dir")
    p = sub.add_parser("check")
    p.add_argument("--base")
    p.add_argument("--report", help="write the new human sentences here as Markdown")
    sub.add_parser("hook")
    args = parser.parse_args()
    if args.cmd == "hook":
        return hook()

    root = git(".", "rev-parse", "--show-toplevel").strip()
    if args.cmd == "sync":
        changes, gone = sync(root, args.by)
        for kind, how, text in changes:
            print(f"{how:4} {kind:11} {text}")
        for r in gone:
            print(f"gone {status(r):11} {r['text']}")
    elif args.cmd == "answer":
        answer(root, args.id, args.author, args.note)
    elif args.cmd == "list":
        for r in read_verdicts(root):
            if not (args.unconfirmed and r["confirmed"]):
                print(f"{sentence_id(r['text'])} {r['author']:6} {status(r):11} {r['file']}\n"
                      f"    {r['text']}\n    why: {r['source']}: {r['why']}")
    elif args.cmd == "count":
        print("\n".join(count_lines(count(root))))
    elif args.cmd == "highlight":
        highlight(root, args.dir)
    elif args.cmd == "check":
        errors, new_human = check(root, args.base)
        if args.report:
            lines = [f"- `{r['file']}` ({r['source']}): {r['text']}" for r in new_human]
            pathlib.Path(args.report).write_text("\n".join(lines) + ("\n" if lines else ""))
        if errors:
            print("\n".join(f"error: {e}" for e in errors) + f"\n\n{RULE}", file=sys.stderr)
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())

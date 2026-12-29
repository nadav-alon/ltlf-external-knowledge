#!/usr/bin/env python3
"""Unit tests for prose_authorship.py, on tiny papers in temporary git repos. Run by ctest."""
import os
import pathlib
import subprocess
import tempfile
import unittest

import prose_authorship as pa

INTRO = "sections/01-introduction.tex"


def texts(src, name=INTRO):
    return [s.text for s in pa.sentences_of(name, src)]


class Extraction(unittest.TestCase):
    def test_sentences_split_at_full_stops_but_not_at_abbreviations_or_decimals(self):
        self.assertEqual(texts("Akshay et al.~\\cite{A} did. It is\n$1.5\\times$ vs.\\ 2.0 faster. $T$ wins."),
                         ["Akshay et al.~\\cite{A} did.", "It is $1.5\\times$ vs.\\ 2.0 faster.", "$T$ wins."])

    def test_a_full_stop_inside_a_closing_group_ends_the_sentence(self):
        self.assertEqual(texts("\\textbf{It works.} We checked. (Twice.) Done."),
                         ["\\textbf{It works.}", "We checked.", "(Twice.)", "Done."])

    def test_a_display_formula_stays_inside_its_sentence(self):
        self.assertEqual(texts("We set\n\\[ a. B = c, \\]\nwhere $a$ is one. Next."),
                         ["We set [formula] where $a$ is one.", "Next."])

    def test_a_display_formula_that_ends_in_a_full_stop_ends_the_sentence(self):
        self.assertEqual(texts("We set \\[ a = b. \\] Then we stop."),
                         ["We set [formula]", "Then we stop."])

    def test_tables_algorithms_headings_guides_and_comments_are_not_prose(self):
        src = ("\\section{Title Words}\n\\guide{Write \\emph{this}. Now.}\n% A comment. Here.\n"
               "\\begin{algorithm}\\caption{An algorithm}\\end{algorithm}\n"
               "\\begin{table}[H]\\begin{tabular}{l}cell words\\end{tabular}"
               "\\caption{A caption. Two.}\\label{t}\\end{table}\nReal text.")
        self.assertEqual(texts(src), ["A caption.", "Two.", "Real text."])

    def test_items_theorems_and_footnotes_are_prose(self):
        src = ("\\begin{theorem}[Name]\\label{x}\nIt holds.\n\\end{theorem}\n"
               "\\begin{itemize}\\item[a] one thing\\item another\\end{itemize}\n"
               "Text\\footnote{A note.} goes on.")
        self.assertEqual(sorted(texts(src)),
                         sorted(["It holds.", "one thing", "another", "A note.", "Text goes on."]))

    def test_only_the_abstract_of_the_main_file_is_read(self):
        src = "\\title{T}\\begin{document}\\begin{abstract}\nWe do.\n\\end{abstract}\nx y\\end{document}"
        self.assertEqual(texts(src, "main.tex"), ["We do."])

    def test_offsets_point_at_the_sentence_in_the_source(self):
        src = "First one. % note\n\\begin{figure}\\caption{The caption.}\\end{figure} Last one."
        self.assertEqual([src[s.start:s.end] for s in pa.sentences_of(INTRO, src)],
                         ["First one.", "The caption.", "Last one."])


class Mechanical(unittest.TestCase):
    def test_numbers_labels_latex_spelling_and_articles_are_mechanical(self):
        for old, new in [
            ("It is 3.5 times faster.", "It is 12 times faster."),
            ("See the results.", "See the results~\\cite{A}."),
            ("LTLf is a \\emph{small} logic.", "$\\LTLf$ is a small logic."),
            ("This makes the enitre problem smaller.", "This makes the entire problem smaller."),
            ("Every family has trivial output here.", "Every family has a trivial output here."),
        ]:
            self.assertTrue(pa.mechanical(old, new), new)

    def test_a_new_word_or_order_is_not(self):
        old = "The system wins if the trace satisfies the goal."
        for new in ["The system loses if the trace satisfies the goal.",
                    "If the trace satisfies the goal, the system wins.",
                    "The system wins if the trace does not satisfy the goal."]:
            self.assertFalse(pa.mechanical(old, new), new)

    def test_short_sentences_must_match_word_for_word(self):
        self.assertFalse(pa.mechanical("the inputs win", "the outputs win"))


class Repo(unittest.TestCase):
    """A repo whose base commit holds one Claude sentence and one confirmed human one."""

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = pathlib.Path(tmp.name)
        self.git("init", "-q")
        (self.root / "summary-paper/sections").mkdir(parents=True)
        self.write("The machine wrote this first line. The person wrote this second line.")
        pa.sync(self.root, "claude")
        self.answer("The person wrote this second line.", "human")
        self.commit("base")
        self.base = self.git("rev-parse", "HEAD").strip()

    def git(self, *args):
        env = dict(os.environ, GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_SYSTEM=os.devnull,
                   GIT_AUTHOR_NAME="t", GIT_AUTHOR_EMAIL="t@t", GIT_COMMITTER_NAME="t",
                   GIT_COMMITTER_EMAIL="t@t")
        return subprocess.run(["git", "-C", str(self.root), *args], env=env, check=True,
                              text=True, capture_output=True).stdout

    def write(self, text):
        (self.root / "summary-paper" / INTRO).write_text("\\section{Introduction}\n" + text + "\n")

    def commit(self, subject, by=None):
        self.git("add", "summary-paper")
        self.git("commit", "-qm", subject + (f"\n\nProse-by: {by}" if by else ""))

    def answer(self, text, author):
        pa.answer(self.root, [pa.sentence_id(text)], author, None)

    def errors(self):
        return pa.check(self.root, self.base)[0]

    def verdict(self, text):
        return next(pa.status(r) for r in pa.read_verdicts(self.root) if r["text"] == text)


class Check(Repo):
    def test_an_untouched_paper_passes(self):
        self.assertEqual(pa.check(self.root, self.base), ([], []))

    def test_a_prose_commit_without_a_trailer_fails(self):
        self.write("A new line stands here.")
        pa.sync(self.root, "claude")
        self.commit("edit")
        self.assertRegex("\n".join(self.errors()), "without one valid Prose-by trailer: .* edit")

    def test_an_unknown_or_double_trailer_fails(self):
        for by in ("robot", "human\nProse-by: claude"):
            self.write(f"A line about {by.split()[0]} stands here.")
            pa.sync(self.root, "claude")
            self.commit("edit", by)
        self.assertEqual(sum("trailer:" in e for e in self.errors()), 2)

    def test_a_table_or_layout_change_needs_no_trailer(self):
        self.write("\\begin{tabular}{l}new cell\\end{tabular}\n\nThe machine wrote this first line.\n"
                   "The person wrote this second line.")
        self.commit("table")
        self.assertEqual(self.errors(), [])

    def test_a_changed_sentence_without_a_new_verdict_fails(self):
        self.write("The machine wrote this first line. Something else entirely.")
        self.commit("edit", "claude")
        self.assertEqual([e.split(" in ")[0] for e in self.errors()],
                         ["no verdict for a sentence", "verdict for a sentence no longer"])

    def test_a_human_commit_backs_a_human_verdict_and_lists_it(self):
        self.write("The person wrote this second line. They added one more.")
        pa.sync(self.root, "human")
        self.commit("edit", "human")
        errors, new = pa.check(self.root, self.base)
        self.assertEqual((errors, [r["text"] for r in new]), ([], ["They added one more."]))

    def test_a_human_verdict_on_a_claude_commit_fails(self):
        self.write("The person wrote this second line. A machine added one more.")
        pa.sync(self.root, "human")
        self.commit("edit", "claude")
        self.assertRegex("\n".join(self.errors()), "human verdict with neither")

    def test_the_developers_answer_backs_a_human_verdict(self):
        self.answer("The machine wrote this first line.", "human")
        self.commit("answer")
        self.assertEqual(self.errors(), [])

    def test_a_mechanical_fix_by_claude_keeps_a_human_sentence(self):
        self.write("The machine wrote this first line. The person wrote this \\emph{second} line.")
        pa.sync(self.root, "claude")
        self.commit("latex", "claude")
        self.assertEqual(self.errors(), [])
        self.assertEqual(self.verdict("The person wrote this \\emph{second} line."), "human")

    def test_the_developers_answer_cannot_be_overridden(self):
        records = pa.read_verdicts(self.root)
        records[1].update(author="claude", source="style")
        pa.write_verdicts(self.root, records)
        self.commit("flip")
        self.assertRegex("\n".join(self.errors()), "overrides the developer's")

    def test_a_clean_merge_needs_no_trailer_but_text_written_in_a_merge_does(self):
        main = self.git("branch", "--show-current").strip()
        self.git("checkout", "-qb", "side")
        self.write("The person wrote this second line.")
        pa.sync(self.root, "claude")
        self.commit("edit", "claude")
        self.git("checkout", "-q", main)
        (self.root / "other").write_text("x")
        self.git("add", "other")
        self.git("commit", "-qm", "other")
        self.git("merge", "-q", "--no-ff", "-m", "merge", "side")
        self.assertEqual(self.errors(), [])
        self.write("The person wrote this second line. The merge slipped this in.")
        pa.sync(self.root, "claude")
        self.git("add", "summary-paper")
        self.git("commit", "-q", "--amend", "-m", "merge")
        self.assertRegex("\n".join(self.errors()), "trailer: .* merge")


class Sync(Repo):
    def test_a_restructured_human_sentence_becomes_claudes(self):
        new = "This second line was written by the person."
        self.write("The machine wrote this first line. " + new)
        pa.sync(self.root, "claude")
        self.assertEqual(self.verdict(new), "claude")

    def test_a_moved_sentence_keeps_its_verdict(self):
        self.write("The machine wrote this first line.")
        (self.root / "summary-paper/sections/02-next.tex").write_text("The person wrote this second line.")
        pa.sync(self.root, "claude")
        self.assertEqual(self.verdict("The person wrote this second line."), "human")


class Reading(Repo):
    def test_counts_are_per_section(self):
        self.assertEqual(dict(pa.count(self.root)["Introduction"]), {"claude": 1, "human": 1})

    def test_only_sentences_that_are_not_human_are_coloured(self):
        pa.highlight(self.root, self.root / "out")
        out = (self.root / "out" / INTRO).read_text()
        self.assertIn(r"{\color{proseclaude}The machine wrote this first line.}", out)
        self.assertIn("\n", out)
        self.assertNotIn(r"}The person", out)


class Hook(Repo):
    def blocks(self, command):
        return pa.hook_blocks(command, str(self.root))

    def edit(self, stage=True):
        self.write("A new line stands here.")
        if stage:
            self.git("add", "summary-paper")

    def test_a_prose_commit_without_a_trailer_is_blocked(self):
        self.edit()
        self.assertTrue(self.blocks("git commit -m 'edit'"))
        self.assertTrue(pa.hook_blocks(f"cd {self.root} && git commit -m edit", "/"))
        self.assertTrue(pa.hook_blocks(f"git -C {self.root} commit -m edit", "/"))

    def test_a_trailer_in_the_command_or_the_message_file_lets_it_through(self):
        self.edit()
        self.assertFalse(self.blocks("git commit -m 'edit\n\nProse-by: claude'"))
        (self.root / "msg").write_text("edit\n\nProse-by: human\n")
        self.assertFalse(self.blocks("git commit -F msg"))

    def test_a_commit_that_stages_the_paper_itself_is_blocked(self):
        self.edit(stage=False)
        self.assertTrue(self.blocks("git add -u && git commit -m edit"))
        self.assertTrue(self.blocks("git commit -am edit"))

    def test_other_commands_and_other_commits_pass(self):
        self.assertFalse(self.blocks("git commit -m 'code only'"))
        self.edit(stage=False)
        self.assertFalse(self.blocks("git commit -m 'code only'"))
        self.assertFalse(self.blocks("git log && git status"))

    def test_an_amend_that_keeps_a_trailer_passes_and_one_that_drops_it_is_blocked(self):
        self.edit()
        self.commit("edit", "claude")
        self.assertFalse(self.blocks("git commit --amend --no-edit"))
        self.assertTrue(self.blocks("git commit --amend -m reworded"))


class CommittedVerdicts(unittest.TestCase):
    def test_every_sentence_of_the_paper_has_exactly_one_verdict(self):
        root = pathlib.Path(__file__).resolve().parent.parent
        self.assertEqual(pa.check(root, None)[0], [])


if __name__ == "__main__":
    unittest.main()

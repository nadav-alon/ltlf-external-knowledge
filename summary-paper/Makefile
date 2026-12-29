# Build the summary paper: `make` for the PDF, `make highlights` for a PDF with the sentences
# still to rephrase or check highlighted (../scripts/prose_authorship.py), `make clean` to drop
# what both leave behind.
main.pdf: main.tex macros.tex refs.bib $(wildcard sections/*.tex) $(wildcard figures/*.tex)
	latexmk -pdf -interaction=nonstopmode -halt-on-error main.tex

highlights:
	rm -rf highlights
	python3 ../scripts/prose_authorship.py highlight highlights
	cd highlights && latexmk -lualatex -interaction=nonstopmode -halt-on-error main.tex
	cp highlights/main.pdf highlights.pdf
	python3 ../scripts/prose_authorship.py count

clean:
	latexmk -C
	rm -rf highlights highlights.pdf

.PHONY: clean highlights

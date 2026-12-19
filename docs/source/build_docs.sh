#!/usr/bin/env bash
# MiniSched - CCP, Operating Systems, Lahore Garrison University
# Group: Abubakar Imran (067), Arham (079), Hassan (066)   Instructor: Sir Haroon
# Builds the submission PDFs from the Markdown sources.
# Needs: pandoc, xelatex (texlive), poppler-utils (pdfunite).
set -e
cd "$(dirname "$0")/.."          # docs/
S=source
build() {   # $1 source md, $2 output pdf, $3 = "title" to put the LGU title page first
    pandoc "$S/$1" -o "/tmp/ms_$2" --pdf-engine=xelatex -H "$S/style.tex" \
        --lua-filter "$S/style.lua" --resource-path=.:.. -V colorlinks=true
    if [ "$3" = title ]; then pdfunite "$S/Title_Page.pdf" "/tmp/ms_$2" "$2"; else cp "/tmp/ms_$2" "$2"; fi
    echo "built docs/$2 ($(pdfinfo "$2" | awk '/Pages/{print $2}') pages)"
}
# README.pdf is generated from the project README.md
{ printf -- "---\ngeometry: margin=2cm\nfontsize: 10pt\n---\n\n\\docbanner{README}{MiniSched: build, run and test guide}{20 December 2026}\n\n"; sed "1,/^Group:/d" ../README.md; } > "$S/readme.md"
build report.md       Analysis_Report.pdf        title
build design.md       Design_Document.pdf        title
build contribution.md Contribution_Statement.pdf title
build readme.md       README.pdf

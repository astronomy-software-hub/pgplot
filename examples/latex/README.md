# LaTeX example

`demo.tex` is a small article-class document that embeds a drawing made
with the PGPLOT `/latex` driver.  The driver emits a self-contained
LaTeX `picture` environment (`\setlength{\unitlength}{0.25pt}` plus
`\put`/`\line`/`\multiput` primitives), which any LaTeX2e document can
`\input` directly.

## Generate the figure and compile

From this directory:

```bash
../../build/examples/example_contour pgplot.tex/latex
pdflatex demo.tex
```

The first command draws the contour example to the `/latex` device; the
driver writes its default file name `pgplot.tex` in the current
directory.  `demo.tex` then embeds it in a `figure`:

```latex
\begin{figure}[htbp]
  \centering
  \input{pgplot.tex}
  \caption{...}
\end{figure}
```

Any example (or your own program) can produce the figure instead, e.g.

```bash
../../build/examples/example_line_plot pgplot.tex/latex
```

## Layout notes

The picture is 1728x1728 units at 0.25pt per unit, i.e. 432pt (6in)
square.  With `margin=1in` that fits the text width of both A4 and
letter paper, so the document includes it unscaled.  If you use a
narrower layout, scale it with `graphicx`:

```latex
\usepackage{graphicx}
...
\resizebox{\textwidth}{!}{\input{pgplot.tex}}
```

Compilation works with `pdflatex`, `lualatex`, `xelatex`, or `latex`
(DVI).  `pgplot.tex`, `demo.pdf`, `demo.aux`, `demo.log` and other
build products are git-ignored.

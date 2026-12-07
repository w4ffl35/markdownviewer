# markdownviewer

[![C11](https://img.shields.io/badge/language-C11-blue)](src/main.c)
[![Zero dependencies](https://img.shields.io/badge/dependencies-zero-brightgreen)](Makefile)
[![Release](https://img.shields.io/github/v/release/w4ffl35/markdownviewer?sort=semver)](https://github.com/w4ffl35/markdownviewer/releases)
[![License: BSD-3-Clause](https://img.shields.io/badge/license-BSD--3--Clause-blue)](LICENSE)

BSD-3-Clause, Copyright (c) 2026 Capsize LLC. See [LICENSE](LICENSE).

Pretty terminal markdown viewer: `md <file>` prints a formatted view
in the terminal (with pager), including tables, syntax highlighting, and a
directory browser. No browser needed and no third-party packages. C single
binary, apt-installable.

## Install

```sh
sudo apt install markdownviewer   # when in repo / PPA
```

From source (Debian/Ubuntu):

```sh
sudo apt install -y gcc make
make && sudo make install PREFIX=/usr
```

Or symlink for development:

```sh
make && ln -sf "$PWD/md" ~/.local/bin/md
```

Requires only `cc` with no runtime dependencies.

## Use

```sh
md README.md                 # pretty view with pager
md .                         # browse directory: arrow keys, Enter opens, q quits
md --plain README.md         # plain text (pipes, agents, pandoc)
cat file.md | md             # stdin works too
```

In the directory browser, opening a document and quitting its pager
returns to the same menu position.

HTML export is not a flag; pipe to `pandoc` (Unix style):

```sh
md --plain README.md | pandoc -s -f markdown -t html -o README.html
```

## Build

```sh
make                                # builds ./md
./md --plain --width 40 README.md   # smoke check
```

# compose-lookup

This utility provides a GUI lookup tool for your XCompose sequences.
It reads ~/.XCompose, following include directives, and provides a
search UI for finding the sequence that would produce a given character.
Search by Unicode name or keyword. Each result shows its key sequences
as keycaps, with one sequence per line.

## Build from source

Clone the repo and run `make` and `make install`.

## Install on Fedora

`dnf copr enable ghjm/compose-lookup && dnf install compose-lookup`


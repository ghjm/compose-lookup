# compose-lookup

This utility provides a GUI lookup tool for your XCompose sequences.
It reads ~/.XCompose, following include directives, and provides a
search UI for finding the sequence that would produce a given character.
Characters can be searced for by Unicode name and keywords.

## Build from source

Clone the repo and run `make` and `make install`.

## Install on Fedora

`dnf copr enable ghjm/compose-lookup && dnf install compose-lookup`


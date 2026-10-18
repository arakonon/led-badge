#!/bin/zsh
# Doppelklick im Finder startet Badge Studio und öffnet den Browser.
cd "$(dirname "$0")"
exec ./.venv/bin/python app/gui.py

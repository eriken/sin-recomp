#!/usr/bin/env python3
"""Release notes for v<version>: what docs/progress-log.md gained since the previous
release tag (new "## Block ..." sections' lines; lines added under a section that was
already there), without headings. With --title, the release's title instead: "SiN Recomp
<date>", the newest of those blocks' dates. Install instructions are in README.md. Nothing new
since the previous tag is an error: every release says what changed. The first release
(no earlier tag) gets a short summary instead of the whole log.

    python3 work/tools/release_notes.py 0.2.0 > notes.md
    python3 work/tools/release_notes.py 0.1.16 --at v0.1.16 > notes.md   # an existing release's notes
    python3 work/tools/release_notes.py 0.2.0 --title                     # SiN Recomp <date>
"""
import datetime
import re
import subprocess
import sys

FIRST = """SiN Recomp: SiN (Ritual, 1998) running natively on Apple-silicon Macs. Ritual's original gameplay code runs unmodified on a new engine, with its own renderer, sound, HUD, menus, save games, in-world terminals and movies, and a launcher that imports the game from your own SiN Gold (GOG or Steam). The app doesn't carry Ritual's code: it builds it on your Mac with Apple's Command Line Tools, which the launcher offers to install. The app is signed and notarized by Apple. The full history is in docs/progress-log.md.
"""


def git(*args):
    return subprocess.run(['git', *args], capture_output=True, text=True, check=False).stdout


def version_key(tag):
    return [int(p) for p in re.findall(r'\d+', tag)]


def main():
    args = sys.argv[1:]
    at = None
    title = '--title' in args
    if title:
        args.remove('--title')
    if '--at' in args:
        i = args.index('--at')
        at = args[i + 1]
        del args[i:i + 2]
    version = args[0] if args else open('VERSION').read().strip()
    tags = [t for t in git('tag', '--list', 'v*').split() if t != 'v' + version]
    earlier = sorted((t for t in tags if version_key(t) < version_key('v' + version)), key=version_key)
    if earlier:
        previous = earlier[-1]
        # "## ..." sections whose heading the log didn't have at the previous
        # tag, whole; for sections it had, the lines added since (bullets and
        # their continuations), under the section's heading.
        def sections(text):
            out, current = [], None
            for line in text.splitlines():
                if line.startswith('## '):
                    current = [line]
                    out.append(current)
                elif current is not None:
                    current.append(line)
            return out
        old = {sec[0].strip(): sec for sec in sections(git('show', f'{previous}:docs/progress-log.md'))}
        now = git('show', f'{at}:docs/progress-log.md') if at else open('docs/progress-log.md').read()
        new = []
        for sec in sections(now):
            before = old.get(sec[0].strip())
            if before is None:
                new.append(sec)
                continue
            seen = {line.rstrip() for line in before}
            added = [line for line in sec[1:] if line.strip() and line.rstrip() not in seen]
            if added:
                new.append([sec[0]] + added)
        # The release is titled by date ("SiN Recomp 2026-11-16": the newest
        # block's date); the notes are the added lines alone, without headings.
        dates = [m.group(1) for sec in new for m in [re.match(r'## Block \S+ \((.+)\)\s*$', sec[0])] if m]
        date = dates[-1] if dates else datetime.date.today().isoformat()
        body = '\n'.join(line for sec in new for line in sec[1:] if line.strip()).strip()
        if not body:   # a release says what changed: add it to docs/progress-log.md first
            sys.exit(f'release_notes: docs/progress-log.md has nothing new since {previous}')
        notes = f'{body}\n'
    else:
        notes, date = FIRST, datetime.date.today().isoformat()
    print(f'SiN Recomp {date}' if title else notes, end='\n' if title else '')


if __name__ == '__main__':
    main()

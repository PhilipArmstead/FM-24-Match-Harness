# Football Manager 24 Match/Training Harness

This tool allows for the simulation of matches and player development from
outside Football Manager 24, via an injeted DLL (meaning the game must be
running).

## Knowledge Base

As part of the reverse-engineering of this tool specifically and other aspects
of the game generally, documents have been written to the knowledge-base
directory, detailing findings and containing write-ups for laypeople.

### Updating

Whenever new information about the game is learned, update the documents in the
knowledge base (or create a new document in there if the information pertains to
an as-yet undocumented domain). The knowledge base is the master copy.

Then, if the finding is finished rather than ongoing research, update the
matching article in the GitHub wiki, cloned next to this repository at
..\FM-24-Match-Harness.wiki (or add a page, and link it from Home.md and
_Sidebar.md). The wiki covers findings about the game, not how this tool works,
and has no handovers or unfinished research. It is public, so ask me before
pushing. The old forum post/thread *.bbcode files are no longer updated.

## Analysis

IDA Pro is the static side: it decompiles fm.exe so the game's logic can be read
without running it. Through its MCP server, the database is queried directly,
for example to decompile a function, follow cross-references or dump a table.

The IDA Pro MCP server is probably running--ask me if it's not--and can
headlessly open
"C:\Program Files (x86)\Steam\steamapps\common\Football Manager 2024\fm.exe.i64"

You are encouraged to contribute IDA Pro's database for the fm.exe process by
updating the names/types of struct members, naming functions, typing variables
etc.

Cheat Engine is the live side: it's attached to the running game--and if it
isn't then you can ask me to start and attach it--and through its MCP server,
the game's memory can be read and run small scripts to scan, log or patch it can
be run.

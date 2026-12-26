# What Eos reports when a show changes, and what it doesn't

Tested on 2026-12-26 with Nomad 3.3.11.29 and EosSyncLib 0c4453b: about 80 edits in scratch lists, each followed by a
comparison of EosSyncLib's copy with a fresh read. Other Eos versions may differ.

Most edits are reported well: labels, times, notes, links, blocks, scenes, recording, undo, macros, and quick series of
edits. These are not:

| Edit | Eos reports | What goes out of date | Whose gap |
|---|---|---|---|
| Change, shift, add or delete an event, or give it another cue | The event | Timecode (field 25) of the cues it fires, or used to fire | Eos |
| `Cue ... Timecode +` | The events | The same field | Eos |
| First event in a new list; copy or move events into a new list | Only the event list | Its events are missing | Eos |
| Move or delete a cue | That cue | Times and marks of the cues after it | Eos |
| Copy or move a cue that has parts | The cue, once | Its parts are missing. Eos sends them all, but EosSyncLib is finished after part 0 and ignores the rest | EosSyncLib |

EosSyncLib stays wrong until something else touches the same cue, and says that it is synchronized.

## What to read again

| Notice | Read again |
|---|---|
| `notify/cue/<list>` | All cues of that list, not only the ones named |
| `notify/event/<list>` or `notify/eventlist` | All events of that list, and all cues of every cue list that uses it (cue list field 11) |
| `notify/cuelist` | The cue list rows. It comes with every cue edit |
| `event/show/loaded`, `event/show/cleared`, a new connection | Everything |

`ChangeTracker` does this. `LiveShow` uses it to make EosSyncLib read whole lists again. Several cue lists can use one event
list, and numbers don't have to match, so the tracker learns the links from the cue list rows it sees.

Not tested: loading another show, groups, submasters, patch, snapshots, and external timecode.

# How fast Eos answers

Measured on the same Nomad, on the same Mac:

| Cue requests waiting | Replies a second | Each takes | Ping, same connection | Ping, another connection |
|---|---|---|---|---|
| 1 | 41 | 25 ms | 21 ms | 13 ms |
| 5 | 116 | 43 ms | 42 ms | 19 ms |
| 10 | 116 | 86 ms | 81 ms | 16 ms |
| 100 | 116 | 862 ms | 647 ms | 13 ms |

- Each connection gets replies at a steady pace. Past about 5 waiting requests, more only makes the line longer.
- A ping waits in its own connection's line, so it shows both a long line and a slow console. One on a separate
  connection doesn't show the line.
- The first ping after connecting waits behind everything Eos sends to a new connection, so it says nothing about speed.

`Session` therefore pings every 150 ms while requests go out, and otherwise every `pingMs`. `Reader` keeps the ping under
three times its usual time, but always between 100 and 500 ms: fewer requests when it is slower, more when it is
quicker, and none while a ping is badly late.

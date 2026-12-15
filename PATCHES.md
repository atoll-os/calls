# Atoll's patches to GNOME Calls

`atoll-51` is upstream's [calls](https://gitlab.gnome.org/GNOME/calls) tag `v51.1` (the version in
Debian sid) plus the commits below, rebased onto every upstream tag. Atoll builds it as the Debian
package `gnome-calls` (`atoll/calls` in [atoll-os/atoll](https://github.com/atoll-os/atoll)). Every
commit is written to go upstream; offering one there is done by hand, not by an agent.

| Commit | From | State |
| --- | --- | --- |

Planned, taken as ideas from VibeOS's dialer (its code only up to the MIT-licensed `6f1972ca`):
call recording with a voicemail button in the history, blocked numbers, tones while dialling,
and giving up on a ring step that hangs.

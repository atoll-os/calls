# Atoll's patches to GNOME Calls

`atoll-51` is upstream's [calls](https://gitlab.gnome.org/GNOME/calls) tag `v51.1` (the version in
Debian sid) plus the commits below, rebased onto every upstream tag. Atoll builds it as the Debian
package `gnome-calls` (`atoll/calls` in [atoll-os/atoll](https://github.com/atoll-os/atoll)). Every
commit is written to go upstream; offering one there is done by hand, not by an agent.

| Commit | From | State |
| --- | --- | --- |
| subprojects: use Atoll's libcall-ui | Atoll | the speaker button moves a call between earpiece and loudspeaker on the OnePlus 6T; not yet tested on a phone |
| call-window: Give the window an app ID of its own | Atoll | the lock screen of Atoll's GNOME Shell shows this window, and only this one |
| emergency-calls-manager: Dial every number that is listed | Atoll | the emergency button of the lock screen; not yet tested on a phone |
| emergency-calls-manager: Always list 112 | Atoll | the lock screen offers what can be dialed, also with a SIM that lists odd numbers; not yet tested on a phone |
| application: Dial numbers with invisible characters | Atoll | a contact whose number was copied with invisible text direction marks was shown and dialed without its "+"; not yet tested on a phone |
| application: Say when a number cannot be dialed | Atoll | before, nothing happened |
| in-app-notification: Show messages as plain text | Atoll | a message can hold a contact's name or the text of a `tel:` link from a web page |
| call: Let a provider hold a call | Atoll | the interface, and the dummy provider |
| mm: Hold calls, and answer a second one | Atoll | a second call rings instead of being hung up; not tested with a modem |
| call-window: Make it fit a phone | Atoll | hang up is visible at every size of the window (`tests/test-call-window.c`); needs libcall-ui's call display; not yet tested on a phone |
| main-window: Lead back to the call | Atoll | |
| ringer: Ring when the first of two calls is over | Atoll | during a call a second one only vibrates, and rings when the first one is over; tried with feedbackd, not on a phone |
| call-window: Stay on the lock screen | Atoll | closing it there left a black screen; tried with Atoll's GNOME Shell without a phone |
| subprojects: Whole words on the answer buttons | Atoll | |
| po: German for the new call window | Atoll | |
| record-store: Delete calls of this session too | Atoll | a deleted call was back at the next start |
| history: One row for the calls of a number | Atoll | list view, days as headers, menu by long press |
| history: Show only the missed calls | Atoll | needs libadwaita 1.7 |
| history: Undo the deletion of calls | Atoll | |
| history: Show the calls behind a row | Atoll | |
| new-call-box: Put the dial pad where the thumb is | Atoll | needs libcall-ui's dial pad |
| new-call-box: Suggest contacts while typing | Atoll | by number, or by the letters on the keys |
| history: Act on the call that was chosen | Atoll | a list row can change under an open menu |
| history: Swipe to call back or delete | Atoll | only with [Priel](https://github.com/atoll-os/priel) (meson option `priel`), which upstream does not have |
| po: German for the history and the dial pad | Atoll | |
| history: Swipe for a message, not a call | Atoll | a jerk of 30 px is a swipe for Priel, and nobody can take a call back ([priel#27](https://github.com/atoll-os/priel/issues/27)) |
| history: Show the top from the first frame | Atoll | the list view hid the title of the first day until the second frame |
| tests: Wait for the ringer, not for a time | Atoll | belongs to "Ring when the first of two calls is over" |
| tests: End the ringer test's timeout | Atoll | belongs to "Ring when the first of two calls is over" |
| subprojects: Numbers from left to right | Atoll | the call display and the dial pad, in libcall-ui |
| Keep phone numbers from left to right | Atoll | in a right-to-left language the "+" was at the end; `tests/test-number-direction.c` also checks that a number that is dialed or copied has no invisible marks |
| Never call for a swipe over a button | Atoll | GTK takes a finger that moved for a tap as long as it is lifted above the same button |
| call-details: Message, copy, add contact | Atoll | "Add contact" needs Contacts' action `new-contact-data`, which Purism's had and [ours](https://github.com/atoll-os/gnome-contacts) has again |
| contacts-provider: Announce late numbers | Atoll | |
| contacts: Letters, favorites, thumb search | Atoll | the letter rules come from our Contacts; the titles stay only with Priel |
| main-window: Count the missed calls | Atoll | new key `missed-calls-seen` in the schema |
| tests: The page with the contacts | Atoll | |
| po: German for the contacts | Atoll | |
| contacts: Keep the right letter at the top | Atoll | GTK 4.24 leaves the start of a shown header as it was when a contact comes in above it; only with Priel |
| tests: Mock the contacts under LTO too | Atoll | belongs to "tests: The page with the contacts"; Debian builds with `-flto` |

## libcall-ui

The speaker button lives in libcall-ui, which Calls pulls as a meson wrap. The wrap points to
[atoll-os/libcall-ui](https://github.com/atoll-os/libcall-ui) (its `PATCHES.md` lists the commits): a
WirePlumber audio handler that switches the card between the Voice Call profiles of the earpiece and
the loudspeaker, used where WirePlumber newer than 0.5.10 routes calls and libcall-ui is built with
`libwireplumber-0.5-dev`; callaudiod otherwise. Atoll's `build.sh` installs that package and checks
that `gnome-calls` links it. After the loudspeaker it puts the old output back, unless
a headset connected during the call or the user chose another one.

The call display is in libcall-ui too: the toggles, the slider of an incoming call, the dial pad and the
button that hangs up. `CALLS_TEST_SHOTS=DIR build/tests/call-window` writes pictures of all its states.

## Main window

`tests/test-history.c` has the history, the dial pad and the deletion from the database. None of it is
tested on a phone yet. The pages are not swiped (no `PrielViewPager`): the rows of the history take that
gesture, and the tabs are at the bottom already. In landscape the dial pad has to be scrolled, as before.

`tests/test-contacts-page.c` has the contacts, in the whole main window with invented people (`tests/mock-individual.c`
stands in for Folks). Their page is a list view: favorites, then a title for each letter. The title is a
button that opens the letters (`calls-letter-dialog.c`), and with `PrielPinnedHeader` it stays at the top.
The jump measures where the title is, because `priel_pinned_header_scroll_to ()` is not public; Contacts has
the same code. The rows have no swipe: nothing is there to delete, and a swipe never calls. For the same
reason every button and row that calls goes through `calls_widget_only_tap ()`. Xvfb has no touch, so the test
only checks that it is in place.

What the call window cannot do: place a second call while there is one (`calls-mm-origin.c`, the first one
would have to be on hold before), and join calls.

Planned, taken as ideas from VibeOS's dialer (its code only up to the MIT-licensed `6f1972ca`):
call recording with a voicemail button in the history, blocked numbers, tones while dialling,
and giving up on a ring step that hangs.

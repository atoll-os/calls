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
| contacts: Keep the right letter at the top | Atoll | GTK 4.24 leaves the start of a shown header as it was when a contact comes in above it. Priel 0.0.8 does that itself, so this is gone again |
| tests: Mock the contacts under LTO too | Atoll | belongs to "tests: The page with the contacts"; Debian builds with `-flto` |
| emergency-call-types: No list, no numbers | Atoll | |
| manager: Decline the calls of blocked numbers | Atoll | see "Blocked numbers" |
| Block a number, and see which ones are blocked | Atoll | `app.preferences` as in upstream's draft [!690](https://gitlab.gnome.org/GNOME/calls/-/merge_requests/690) |
| po: German for blocked numbers | Atoll | |
| contacts-row: Load photos in a thread, keep small | Atoll | the history and the dial pad's suggestions still load a photo in full size (`calls_best_match_get_avatar ()`) |
| subprojects: The dial pad does not call for a swipe | Atoll | in libcall-ui |
| main-window: The menu is a sheet when narrow | Atoll | only with Priel; the order and the words are those of all of Atoll's apps |
| po: German for the main menu | Atoll | |
| history: Undo all deletions with one toast | Atoll | as in Contacts and Clocks |
| record-store: Keep calls from before the history is read | Atoll | they were lost, or in the history twice |
| main-window: Buttons for a finger | Atoll | replaced by "Priel's class for a finger" |
| history: One word in the toast at large text | Atoll | "Undo" was cut off |
| contacts: The sheet with letters is Priel's | Atoll | needs Priel 0.0.9; without Priel the letters are only titles |
| main-window: Priel's class for a finger | Atoll | `.priel-touch`, only with Priel |
| main-window: Buttons for a finger after a turn | Atoll | only with Priel; belongs to "Priel's class for a finger" |
| Say in the title what the details are of | Atoll | |
| contacts: Rows as in the app Contacts | Atoll | |
| tests: Touch the rows with a finger | Atoll | |
| Translate the close button of a dialog | Atoll | goes when libadwaita looks the word up in its own translations |
| tests: Do not depend on focus, grabs and load | Atoll | belongs to "tests: The page with the contacts" and "call-window: Make it fit a phone" |
| main-window: Let the USSD dialog fit large text | Atoll | |
| in-app-notification: Show the whole message | Atoll | |
| Short words next to Undo on a phone | Atoll | belongs to the blocked numbers |
| sip: Move Delete below the account | Atoll | |
| Name the switch and the button that had none | Atoll | |
| po: German words that fit a phone with large text | Atoll | "Tastenfeld" for the tab; "Ziffernblock" was cut |
| tests: Name the authors as elsewhere | Atoll | |
| tests: Look at the whole app with large text | Atoll | |
| tests: Close a popover while it opens | Atoll | belongs to "tests: Do not depend on focus, grabs and load" |
| new-call-box: Show all keys on a phone's side | Atoll | needs libcall-ui's wide dial pad |
| call-window: Ask what becomes of the first call | Atoll | hold or hang up, for a call that comes in during another one; not tested with a modem |
| mm: Leave call waiting as it is | Atoll | with a switch in the preferences; upstream turns it off at every start |
| po: German for call waiting | Atoll | |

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
gesture, and the tabs are at the bottom already. On its side the number and
the suggestions are beside the keys, in the call the button to hang up is (`tests/test-large-text.c` checks that no
key has to be scrolled to, down to 780x328 with text at 150 %, with a banner or a second call above).

`tests/test-words.c` has the word on the close button of a dialog; it needs the locale `de_DE.UTF-8` or `en_US.UTF-8`.
`tests/test-contacts-page.c` has the contacts, in the whole main window with invented people (`tests/mock-individual.c`
stands in for Folks). Their page is a list view: favorites, then a title for each letter. With
Priel the title stays at the top (`PrielPinnedHeader`) and is a button that opens the letters
(`PrielSectionSheet`). `calls_list_stay_at_top ()` is still needed with Priel 0.0.9: a new favorite came in
120 px above the edge without it. The rows have no swipe: nothing is there to delete, and a swipe never calls. For the same
reason every button and row that calls goes through `calls_widget_only_tap ()`. Xvfb has no touch, so there the
test only checks that it is in place. `CALLS_TEST_INJECT=…/priel/bench/inject` adds two tests with real touches, in a
headless mutter of 360x780: nine swipes over a contact and nine over a call, short and long, also from the button that
calls. None may call, and a tap must.

The keyboard on the screen opened with this page although nobody tapped the search, because the entry gets every key
that is typed (`key-capture-widget`). Atoll's GTK `4.24.1+ds-1+atoll3` tells the compositor to leave the keyboard away
until the entry itself is tapped, so nothing is changed here.

## Blocked numbers

`calls-blocklist.c` decides, and `CallsManager` asks it before it tells anyone of a call. Upstream has a draft
from 2023 for the same place ([!588](https://gitlab.gnome.org/GNOME/calls/-/merge_requests/588): plugins that
decide, without a list and without a user interface); if it comes, `calls_blocklist_decide ()` can become one of
them.

- Numbers are compared as a whole, with a country code where that is certain (libphonenumber). A number without
  a country code is one of the network's country for a call, and of the SIM's country in the list.
- Emergency numbers can't be blocked: the ones of 3GPP TS 22.101, of the SIM, and of the countries of the SIM and
  the network. For two hours after an emergency call nobody is declined, as on Android.
- While something is blocked, a call without a number waits up to a second for it.
- The caller hears that the call was declined, or gets the mailbox: the network decides that.
- The history database is version 3 (column `blocked`). `tests/test-blocklist.c` opens one of version 2. An older
  Calls reads the new database too, tried with the one of `+atoll6`; it shows blocked calls as missed.
- libgom 0.5.6 begins an update with the step to the version that a database has already
  (`gom_repository_migrate_cb ()`), so `calls-record-store.c` has its own steps. Upstream (libgom, file by hand).

`tests/test-large-text.c` goes through the whole app in German, at 360x780 and 780x360, with text at 100 % and
150 %. A new page or dialog belongs in there. `CALLS_TEST_SHOTS=DIR` writes a picture of every look.

## Known issues

- Upstream (gtk, file by hand): GDK 4.24 warns "gdk_frame_timings_throttling_hint: runtime check failed" when a frame
  clock is started while its frame is being prepared (`gdk_frame_clock_start ()` asks then), on X without a compositor
  and a busy machine. The tests ignore exactly that one (`tests/frame-warnings.h`).
- `tests/test-history.c` ended once with a segmentation fault in `delete_new_call`, in a build without Priel (2026-12-24, before
  "Keep calls from before the history is read"). The cause is not proven. That commit removes two candidates: a store
  that was closed still heard of new calls (a crash that can be repeated), and a call was written before the tables
  were there. It has not come back since.
- `/Calls/History/top` in the same file fails now and then on a busy machine (1 of 9 runs before and 2 of 17 after that
  commit): the first frame then shows the list 64 px further down.
- `tests/test-application.c` now and then finds the database's write-ahead log after the last test, on a busy machine
  (before and after "contacts: The sheet with letters is Priel's", 1 of 29 and 1 of 20 runs). Not looked into.

## Not there

**Mailbox.** A long press on 1 could call it, but ModemManager 1.24 names no mailbox number, neither on D-Bus nor
in libmm-glib. It would need a number that the user or a list keeps.

**A second call.** Built, and tested with the dummy provider and a stand-in for ModemManager
(`plugins/provider/tests/test-mm.c`), not with a modem or a network:

- While a call is active, one that comes in on the same line has "Hold and answer", "Hang up and answer" and
  "Decline" instead of the slider. The other call is above, with its state, and "Switch" once it is on hold.
  When a third call comes in there is no "Hold and answer", since a network holds only one.
- Call waiting is left as the network has it. The preferences show it and change it. Calls turned it off at every
  start since 2023 (`205f6915`, "As Calls cannot deal with call waiting we should disable it entirely"), also
  because the BM818 modem of the Librem 5 lost its audio when a waiting call ended
  ([OS-issues#311](https://source.puri.sm/Librem5/OS-issues/-/issues/311)). The network keeps that: who had an
  earlier version finds it off, and turns it on once.

Only real calls show whether the network offers call waiting and hold, whether the modem of the OnePlus 6T reports
both calls (also with VoLTE), and whether there is audio after switching and after a waiting call ended.

Missing:

- A second call that goes out. `dial ()` in `calls-mm-origin.c` does nothing while there is a call: it has to hold
  the first one, wait until ModemManager says it is held, dial, and take the first one back when that fails. The
  call window needs a button that leads to the dial pad and the contacts.
- Joining both calls: ModemManager has `JoinMultiparty`, and the calls have `Multiparty`. The window would have to
  show both names, one time, and "Hang up" for both.
- A SIP call next to a cellular one, and a call that comes in while another one is still dialing, have the slider as
  before.

Planned, taken as ideas from VibeOS's dialer (its code only up to the MIT-licensed `6f1972ca`):
call recording with a voicemail button in the history, tones while dialling,
and giving up on a ring step that hangs.

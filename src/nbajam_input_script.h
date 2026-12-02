// Scripted input: controllers driven by text commands instead of a person, for
// testing menus and matches without window focus.
//
// Commands come from a file run at boot (--input_script=<file>), and/or, with
// --input_inbox=true, from input_inbox.txt next to the exe, which is read and
// deleted whenever it appears (tools/input.ps1 writes it). One command a line:
//
//   player 1..4            later commands drive this controller (default 1)
//   press A [B ...] [ms]   hold the buttons until the game has read them (and at
//                          least ms, default 100), then let go
//   hold A [B ...]         hold until released
//   release [A ...]        let go of these buttons, or of everything
//   stick left|right X Y   -1..1 each; stays until changed (0 0 centres)
//   trigger left|right V   0..1; stays until changed
//   unplug                 pull this player's pad out; any later command for
//                          the player plugs it back in
//   wait ms
//   waitscreen NAME [s]    wait (at most s seconds, default 60) for a front-end
//                          screen, e.g. mainmenu or gamesetup/sideselect (see
//                          the "screen:" log lines), then 0.5 s more for it to
//                          take input. If it doesn't come, the rest of the
//                          file or batch is skipped
//   until NAME <command>   run the command every 0.3 s until screen NAME shows
//                          (at most 60 s), e.g. until mainmenu press start
//   repeat N <command>     e.g. repeat 3 press down
//   log <text>             writes the text to the log
//   # comment
//
// Buttons: A B X Y START BACK LB RB LS RS UP DOWN LEFT RIGHT GUIDE.
//
// A scripted controller appears only once a command drives it, so the game sees
// its usual pads until then, and idles for 0.5 s before its first input (the
// game ignores a button that is already down when a pad appears). Presses also
// send button events (XamInputGetKeystrokeEx), as a real pad does. Player 1's
// script mixes with the keyboard and the first pad; players 2-4 are extra
// controllers. With the inbox on, input_status.txt next to the exe reads
// "<pid> <batches done> idle|busy <batches queued>" (the boot script counts as a
// batch); the pid lets tools/input.ps1 ignore the file a previous run left
// behind, and the queued count tells it which batch is its own.

#pragma once

namespace rex {
class Runtime;
}

namespace nbajam {

// From OnPostSetup: adds the scripted controllers to the input system and starts
// the boot script and inbox, if asked for. Does nothing otherwise.
void StartInputScript(rex::Runtime* runtime);

}  // namespace nbajam

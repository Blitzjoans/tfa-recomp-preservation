// The game's restart (F1's Restart now, the PC settings' Restart to apply) starts the game again as a new process and the first
// one exits. Where a launcher keeps the game's place by the process it started - Steam's Game Mode, which then counts the game
// as closed and goes back to its library while the new process runs behind it - that looks like a restart that did not happen.
// So the first process stays until the new one ends, with nothing left to do but wait: main() calls wait() as its last step
// (before std::_Exit, which skips atexit handlers). While it waits every other thread of the process is suspended (a waiting
// process must not keep a core busy next to the new game) and it ends itself when the new game ends. With no such process - the
// usual exit - wait() returns at once.
//
// That was one process kept for each restart: after six of them seven were there, each with what the graphics driver keeps for a
// process (Proton's keeps the pictures' memory, a Steam Deck's 16 GB being the game's and the screen's too) and, in Steam's list
// of the game's windows, a window each (a report from a Deck). So under such a launcher the program starts itself once at the
// very start - keep(), before the log, the settings or a window - and that first process, a few MB with nothing loaded, is the
// one the launcher follows: it waits for the game, then for the game that one started again, to the last. A game it keeps
// just exits at a restart, everything of it gone. wait() as described above stays for a game without a keeper.
// TF_RESTART_KEEPER is the keeper's process id (its own mark; 0: no keeper, the first way).
#pragma once

namespace restart_wait
{
    // main()'s first step: in the keeper it does not return until the last game has ended (true, `code` its exit code).
    bool keep(int &code);
    void wait();
}

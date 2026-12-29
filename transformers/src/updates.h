#pragma once
// Updates (TODO 104): the version this build was made from, a check for a newer one on the home
// repository's branch, and updating from the F1 menu's About page with the game resumed where it was.
//
// The version: tf_version.h (transformers/version.cmake, written at every build): the commit, and
// whether this is an installed copy (a clone set up with setup.ps1 or tfa-setup.exe, or the port\ of
// a repository that holds the game's folder: kind "install") or a development checkout ("dev": no
// update check there).
//
// The check runs git in that copy, hidden, never asking for anything (GIT_TERMINAL_PROMPT=0,
// GCM_INTERACTIVE=never: the game's repository is public and needs no sign-in; a copy of another
// one uses the sign-in it was cloned with): `git fetch origin <branch>`, then the commits on
// origin/<branch> the build is not made from. It follows the copy's own origin and branch.
// Where git cannot be started - the game run under Proton / Wine on a Steam Deck or another Linux PC
// (the system's git is a Linux program), or a PC without Git - it asks GitHub over HTTPS instead
// (update_web.h: the same answer, no sign-in, no git). Under Proton "Update now" is not offered: the
// update rebuilds the game, which needs Windows' build tools; About says how to update instead.
// On a thread of its own, never in the frame: 20 s after start, then every 4 hours while "Check for
// updates automatically" (TF_UPDATE_CHECK, on by default) is on, and when "Check now" is pressed.
//
// Updating from the menu: the game saves the moment it is at (a save state,
// port\states\update_resume.ps2state, and a small marker beside it, update_resume.json), starts the
// updater - tfa-setup.exe when it is in the install folder (a window with the steps), else update.ps1
// in a console window - and closes. The updater waits for the game to close, pulls, rebuilds what the
// change needs, keeps Mods\ (and the choices made in it) and settings.ini, and starts the game again.
// At that start the marker is found: the state is loaded once (before the game's first instruction),
// then deleted. A state the new build cannot take (another save-state format, another layout of the
// port's added code: guest_code::layoutKey) is not loaded: the game starts normally - the memory card
// saves are untouched - and says so. A state the runtime refuses at loading stops it; the game is
// then started again normally, once (afterRun).
//
// A program that was downloaded whole (game_module.h: without the game's code) has no copy of the repository to update. Its check asks
// which release is the newest, 3 s after start and then every 4 hours. When there is one the main menu asks, once in a run, whether to
// update (pc_settings_row.cpp), and About has the same button: the game starts again as the setup screen, which downloads that release's
// file for this device, checks it and opens it (setup_place.h). On Windows it is the setup, which puts itself over this program and
// starts the game; on Android the app, which Android's own installer asks about. The game, the saves and the settings stay. Under
// Proton the program cannot replace itself (it ends with the process Steam started): there the notice and About say how it is done.
// The PS2 mode checks too: its "nothing over the network" is of the copies that git updates.
//
// Testing aids: TF_UPDATE_REPO=<an installed copy> (the copy to check and update, instead
// of the one the game's folder is in), TF_UPDATE_HIDDEN=1 (the updater without a window: worker
// tests), TF_UPDATE_TEST=<vblank> (presses "Update now" at that tick), TF_UPDATE_CHECK_AT=<seconds>
// (the first automatic check that many seconds after start, instead of 20), TF_RESUME=0 (a resume
// left by an update is not loaded), TF_UPDATE_WEB=1 (the check over HTTPS even where git is there); for a program that was
// downloaded: TF_RELEASE_LATEST=<tag> (the newest release there is, without asking), TF_RELEASE_FROM=<address> (a release's files are
// at <address>/<tag>/ instead of GitHub's).

#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

class PS2Runtime;

namespace updates
{
    // First thing in main, before settings.ini fills the environment: the environment the game was
    // started with, which the updater gets (and the game it starts again).
    void noteLaunchEnvironment();
    // Before the window loop: TF_UPDATE_CHECK (the About page).
    void addSettings();
    // In main after loadELF (the port's added code is in place then), before run(): a resume left by
    // an update is loaded, when this build can take it.
    void beginResume(PS2Runtime &runtime);
    // In main after run() returned: a resume the runtime could not load ended the run - the game is
    // started again normally (true: this process should just exit).
    bool afterRun(PS2Runtime &runtime);
    // Once a frame on the window thread (mod_menu::draw): the update's steps, the resume's outcome.
    void frame(PS2Runtime &runtime);
    // The About page of the F1 menu (mod_menu.cpp; ImGui). `settings`: the page's settings rows (the
    // automatic check), drawn by the menu under the Updates heading.
    void drawAbout(PS2Runtime &runtime, const std::function<void()> &settings);
    // One line for a report: the version's number, commit, branch, date and kind (support_report.h).
    std::string buildLine();
    // A newer version is there (the menu's notice); and a line for it ("" when there is none).
    bool updateAvailable();
    std::string noticeText();
    // A message for the player after a start (the resume's outcome, an update that failed); "" none.
    std::string startMessage();
    // This edition's number ("0.13", the EDITION file), "" where there is none (and on the Vita, whose package has its own).
    // The F1 menu's header, the setup screen and the log say it.
    std::string edition();
    // The address of a file of the release this program came in (the newest one's, when it was not made for a release), or of `tag`'s.
    std::string releaseFile(const std::string &name, const std::string &tag = {});
    // A program that was downloaded, and a newer release: its number ("" none); whether the main menu asks about it now (true once);
    // and the update itself (the window thread).
    std::string latestName();
    bool askNow();
    void startUpdate(PS2Runtime &runtime);
#if defined(_WIN32)
    // Another program started in `folder` with the environment this one was started with, but for `variables` (an empty value: none).
    bool startProgram(const std::filesystem::path &program, const std::filesystem::path &folder,
                      const std::vector<std::pair<std::wstring, std::wstring>> &variables);
#endif
    // "0.13 (2026-12-28, 1a2b3c4)" with an edition; without: "v0.1.3 (2026-11-01)" (the VERSION file's number, TODO 111), "v0.1.3 development build (...)" in a
    // checkout, "1a2b3c4 (2026-10-31)" for a build from before the file.
    std::string versionText();
}

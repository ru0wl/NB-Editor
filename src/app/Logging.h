#pragma once

namespace nbeditor {

// Sets up the terminal output of the program:
//  - qInfo() lines are short status messages (file opened, saved, slow operations ...),
//  - qDebug() lines (details per mesh and texture) only appear with NB_EDITOR_VERBOSE=1,
//  - a warning that repeats is printed once,
//  - Qt's noisy Wayland text-input warnings are hidden,
//  - on a crash the last log lines and a stack trace are printed and written to
//    ~/.cache/nb-editor/crash.log (Linux).
void installLogging();

bool verboseLogging();

} // namespace nbeditor

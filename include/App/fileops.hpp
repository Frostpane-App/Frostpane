#pragma once
#include <Core/core.hpp>
#include <windows.h>

/// Does what files.trash(), files.paste() and the others asked for. Windows shows its own progress and questions.
/// `owner` gets the message `done` when files have changed.
void runFileAction(HWND owner, UINT done, const fp::Action&);

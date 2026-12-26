// Added by Salman Basheer M S, 2026: native Windows support.
#pragma once
#ifdef _WIN32
#include "common/process_util.h"
#include <functional>

namespace muisc {

// Runs `cmd` (quoted the way shell_quote() writes it) WITHOUT a shell and
// hands stdout to `on_data`. Returns the exit code, or -1 if it could not
// start or was cancelled.
int run_process_win(const std::string& cmd, bool merge_stderr, ProcessControl* ctrl,
                    const std::function<void(const char*, size_t)>& on_data);

} // namespace muisc
#endif

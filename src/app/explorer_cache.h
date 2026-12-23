#pragma once
#include <cstdint>

namespace v233::explorer {

enum class State { Ready, Running, Complete, RefreshManually, Busy, Failed };

struct Result {
    State state = State::Ready;
    std::int32_t error = 0;
    std::uint64_t bytesBefore = 0;
    int viewsRefreshed = 0;
};

// Runs off the UI thread. No folder or file names are accepted from callers.
Result ClearAndRefresh();

}  // namespace v233::explorer

#pragma once

#include <mutex>
#include <utility>

#include "track/beats.h"

/// The beats of the loaded track, as the engine controls keep them.
///
/// The engine reads them while other threads replace them: the reader thread
/// when a track is loaded, the analyzer when it publishes a provisional grid,
/// the GUI thread when the user edits the grid. A plain BeatsPointer is not
/// safe for that: a copy made while it is replaced can use the reference count
/// of beats that are already gone.
///
/// The lock is only held while the pointer is copied or swapped, never while
/// beats are created or freed.
class SharedBeats {
  public:
    SharedBeats() = default;
    SharedBeats(const SharedBeats&) = delete;
    SharedBeats& operator=(const SharedBeats&) = delete;

    /// Keep the result for as long as the beats are used, another call may
    /// return different beats.
    mixxx::BeatsPointer get() const {
        const std::lock_guard<std::mutex> lock(m_mutex);
        return m_pBeats;
    }

    void set(mixxx::BeatsPointer pBeats) {
        const std::lock_guard<std::mutex> lock(m_mutex);
        // The old beats leave with the argument, after the lock is released
        m_pBeats.swap(pBeats);
    }

  private:
    mutable std::mutex m_mutex;
    mixxx::BeatsPointer m_pBeats;
};

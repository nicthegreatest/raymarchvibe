#pragma once

// MIDI input port. RtMidi stays in the .cpp. The main thread drains the queue.
// Built only when ALSA was found (RAYMARCHVIBE_HAS_MIDI).

#include "MidiMap.h"

#include <memory>
#include <string>
#include <vector>

class MidiInput {
public:
    MidiInput();
    ~MidiInput();

    MidiInput(const MidiInput&) = delete;
    MidiInput& operator=(const MidiInput&) = delete;

    // Names the system reports right now. Empty if the inquiry fails.
    std::vector<std::string> PortNames();

    // Opens the port whose name matches exactly, else the one whose name matches once
    // the trailing ALSA client:port number is dropped. OpenName() is the name it found.
    // On failure the port stays closed.
    bool Open(const std::string& name);
    void Close();
    bool IsOpen() const;
    const std::string& OpenName() const;
    std::string LastError() const;

    // True once after the input thread reports a failure. Clears that flag.
    bool TakeError(std::string& error);
    std::vector<MidiEvent> Drain();

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
